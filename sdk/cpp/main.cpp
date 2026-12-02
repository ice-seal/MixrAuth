/**
 * MixrVault — 文件完整性校验与云端签章工作台
 *
 * 真实桌面软件架构参考实现（MixrAuth 授权 SDK + MixrGuard 独立防破解模块）：
 *   1. 客户端负责本地文件 SHA-256 / MD5 校验、真实机器指纹采集与交互工作台；
 *   2. 服务端防破解全覆盖：远程变量下发策略、云函数签发无法离线伪造的 HMAC 签章与核验、
 *      一次性签名令牌内存直读规则包、自动上报 EXE SHA-256 指纹校验、静默风控上报联动封卡；
 *   3. MixrGuard 八大维度拉满且全程静默（Release 不输出任何防破解日志或弹窗线索）：
 *      TLS 启动抢跑、内核禁 RWX + 仅微软签名 DLL + DACL、双线程反调试隐藏、POLICY_PARANOID +
 *      WinHTTP 原件只读比对 + CoW 改页检测、业务状态与云端资源密钥派生耦合、随机延迟静默失效。
 *
 * 只需修改顶部 3 行服务端配置即可用 VS (vs/MixrAuth.sln) 或 CMake 编译运行。
 * 注：Debug 构建自动退让侵入式防护（MIXR_GUARD_ENABLED=0）方便 F5 调试；Release 全量生效。
 */
#include "mixrauth.h"
#include "guard/mixrguard.hpp"

#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

/* ==================== 应用配置（编译期加密，Release 不在 .rdata 留明文） ==================== */
#define APP_SERVER_URL         "http://23.80.88.152"
#define APP_ID                 "demo"
#define APP_SIGN_PUB           "BHqK98Qr2jD+16wQ0EwnI69lc3dwrgVkCnsKPrsn8aobfVQJLq0lT4jDss9aOOxhjToWsgBaVf7ge7hKk7iYzaI="
#define APP_VERSION            "1.0.0"
/* 命中硬实锤（调试器 / 代码篡改 / Hook / 内存篡改）时是否联动服务端自动封卡：1=生产拉满，0=仅留痕 */
#define APP_BAN_ON_HARD_THREAT 1

using namespace mixr::guard;

static constexpr uint32_t kAppEnforceMask =
    THREAT_HARD_MASK | THREAT_MCP_PIPE | THREAT_INJECTED_MODULE | THREAT_TOOL_DRIVER | THREAT_TOOL_PROCESS;
static constexpr uint32_t kSealValidMagic = 0x5A3C96E1u;

/* ==================== 全局运行上下文（敏感状态全部经随机掩码加密） ==================== */

struct AppContext {
  CRITICAL_SECTION     io_mu;
  volatile LONG        running;
  volatile LONG        session_lost;
  volatile LONG        hb_hidden;
  volatile uint32_t    async_flags;
  InterlockedGuard     guard;
  DelayedEnforcer*     enforcer;
  ProtectedValue<uint32_t> license_seal;
  ProtectedBytes<256>  remote_endpoint;
  ProtectedBytes<2048> rule_payload;
  size_t               rule_payload_len;
  int64_t              last_vars_version;
};

static AppContext        g_ctx{};
static volatile uint32_t g_tls_early_flags = THREAT_NONE;

/* 启动前 TLS Callback 抢跑检测（Release 早于 main() 执行，零输出） */
static void on_tls_early_hit(uint32_t flags) noexcept {
  g_tls_early_flags |= flags;
}
MIXR_GUARD_REGISTER_TLS_CALLBACK(on_tls_early_hit)

/* ==================== 基础输入与控制台辅助 ==================== */

static BOOL WINAPI on_console_ctrl(DWORD ctrl_type) {
  if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
    InterlockedExchange(&g_ctx.running, 0);
    return TRUE;
  }
  return FALSE;
}

static int read_line_trimmed(const char* prompt, char* out, size_t cap) {
  char*  p;
  size_t len;
  if (!out || cap < 2u) return 0;
  if (prompt && prompt[0]) {
    printf("%s", prompt);
    fflush(stdout);
  }
  if (!fgets(out, (int)cap, stdin)) {
    out[0] = '\0';
    return 0;
  }
  len = strlen(out);
  while (len > 0 && (out[len - 1] == '\r' || out[len - 1] == '\n' || out[len - 1] == ' ' || out[len - 1] == '\t')) {
    out[--len] = '\0';
  }
  p = out;
  while (*p == ' ' || *p == '\t') ++p;
  if (p != out) {
    memmove(out, p, strlen(p) + 1u);
  }
  return 1;
}

/* ==================== 真实机器码采集（注册表 MachineGuid + 系统盘卷标 + CPUID） ==================== */

static void collect_machine_hwid(char out_hwid[64]) {
  using PfnRegOpenKeyExW    = LONG(WINAPI*)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
  using PfnRegQueryValueExW = LONG(WINAPI*)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
  using PfnRegCloseKey      = LONG(WINAPI*)(HKEY);

  char   raw[512];
  size_t pos = 0;
  char   md5_hex[33];
  DWORD  vol_serial = 0;
  int    cpu_info[4] = {0, 0, 0, 0};

  memset(raw, 0, sizeof(raw));

  /* 1. 系统盘卷序列号 */
  auto sys_root = MIXR_WSTR(L"C:\\");
  GetVolumeInformationW(sys_root.c_str(), NULL, 0, &vol_serial, NULL, NULL, NULL, 0);
  pos += (size_t)snprintf(raw + pos, sizeof(raw) - pos, "V=%08lX|", (unsigned long)vol_serial);

  /* 2. CPU 硬件签名 */
  __cpuid(cpu_info, 1);
  pos += (size_t)snprintf(raw + pos, sizeof(raw) - pos, "C=%08X%08X|", (unsigned)cpu_info[0], (unsigned)cpu_info[3]);

  /* 3. 系统安装唯一 MachineGuid（动态解析 advapi32，不进 IAT） */
  auto pRegOpen  = MIXR_LOAD_SYS_API(L"advapi32.dll", "RegOpenKeyExW", PfnRegOpenKeyExW);
  auto pRegQuery = MIXR_LOAD_SYS_API(L"advapi32.dll", "RegQueryValueExW", PfnRegQueryValueExW);
  auto pRegClose = MIXR_LOAD_SYS_API(L"advapi32.dll", "RegCloseKey", PfnRegCloseKey);
  if (pRegOpen && pRegQuery && pRegClose) {
    auto    subkey = MIXR_WSTR(L"SOFTWARE\\Microsoft\\Cryptography");
    auto    val_nm = MIXR_WSTR(L"MachineGuid");
    HKEY    hk     = NULL;
    wchar_t wguid[128];
    DWORD   cb     = sizeof(wguid);
    DWORD   type   = 0;
    if (pRegOpen(HKEY_LOCAL_MACHINE, subkey.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hk) == ERROR_SUCCESS && hk) {
      if (pRegQuery(hk, val_nm.c_str(), NULL, &type, (LPBYTE)wguid, &cb) == ERROR_SUCCESS && type == REG_SZ) {
        wguid[127] = L'\0';
        char guid_u8[128];
        int  n = WideCharToMultiByte(CP_UTF8, 0, wguid, -1, guid_u8, (int)sizeof(guid_u8), NULL, NULL);
        if (n > 0) {
          pos += (size_t)snprintf(raw + pos, sizeof(raw) - pos, "G=%s", guid_u8);
        }
        secure_zero(guid_u8, sizeof(guid_u8));
      }
      secure_zero(wguid, sizeof(wguid));
      pRegClose(hk);
    }
  }

  /* 统一经 MD5 归一化为稳定、短小的设备码 */
  if (mixrauth_bytes_md5((const uint8_t*)raw, pos, md5_hex)) {
    snprintf(out_hwid,
             64,
             "MV-%c%c%c%c-%c%c%c%c-%c%c%c%c-%c%c%c%c",
             md5_hex[0], md5_hex[1], md5_hex[2], md5_hex[3],
             md5_hex[4], md5_hex[5], md5_hex[6], md5_hex[7],
             md5_hex[8], md5_hex[9], md5_hex[10], md5_hex[11],
             md5_hex[12], md5_hex[13], md5_hex[14], md5_hex[15]);
  } else {
    snprintf(out_hwid, 64, "MV-%08lX", (unsigned long)vol_serial);
  }
  secure_zero(raw, sizeof(raw));
  secure_zero(md5_hex, sizeof(md5_hex));
}

/* ==================== 静默防破解巡检与业务门控（零调试提示） ==================== */

/* 命中异常时纯静默上报服务端，绝不向控制台泄露检测点与原因 */
static void on_silent_threat(uint32_t flags, void* /*userdata*/) {
  if (!mixrauth_is_logged_in()) return;
  char reason[128];
  format_threat_reason(flags, reason, sizeof(reason));
  int hard     = has_hard_threat(flags) ? 1 : 0;
  int ban_card = (hard && APP_BAN_ON_HARD_THREAT) ? 1 : 0;
  auto rep_t   = MIXR_STR("report");
  auto warn_t  = MIXR_STR("warn");
  auto src_tag = MIXR_STR("mixrvault");
  mixrauth_report(hard ? rep_t.c_str() : warn_t.c_str(), reason[0] ? reason : "env", src_tag.c_str(), ban_card);
  secure_zero(reason, sizeof(reason));
}

static uint32_t check_sdk_and_net_integrity(void) noexcept;

/*
 * 业务门控：每次进入核心功能前调用。
 * 1. 验证调用方返回地址来自合法映像；
 * 2. 驱动互锁 Guard 执行 PARANOID 巡检 + SDK/WinHTTP 原件与 CoW 核验；
 * 3. 用实时完整性摘要解密 license_seal —— 若代码/环境异常则静默失效；
 * 4. 若延迟处置窗口到期，温和终止会话。
 */
MIXR_GUARD_NOINLINE static bool verify_workspace_gate(uint64_t* out_live_digest) {
  if (out_live_digest) *out_live_digest = 0ULL;

  uint32_t caller_flag = MIXR_VERIFY_CALLER_LEGIT();
  uint32_t pulse_flags = THREAT_NONE;
  uint64_t live_digest = g_ctx.guard.pulse(POLICY_PARANOID, &pulse_flags, kAppEnforceMask);
  uint32_t extra_flags = check_sdk_and_net_integrity();
  uint32_t all_flags   = caller_flag | pulse_flags | extra_flags;

  if ((extra_flags & kAppEnforceMask) != 0u || caller_flag != THREAT_NONE) {
    live_digest ^= hash::splitmix64(all_flags);
  }
  if (g_ctx.enforcer && all_flags != THREAT_NONE) {
    g_ctx.enforcer->record(all_flags);
  }

  if (g_ctx.enforcer && g_ctx.enforcer->should_enforce()) {
    InterlockedExchange(&g_ctx.session_lost, 1);
    InterlockedExchange(&g_ctx.running, 0);
    return false;
  }

  if (!mixrauth_is_logged_in()) return false;

  bool     seal_ok = false;
  uint32_t seal    = g_ctx.license_seal.get_with_integrity(live_digest, &seal_ok);
  if (!MIXR_OPAQUE_TRUE(seal_ok) || !MIXR_OPAQUE_EQ(seal, kSealValidMagic)) {
    return false;
  }

  /* 健康时轮换内存掩码，防止 CE 扫描到稳定值 */
  if (all_flags == THREAT_NONE) {
    g_ctx.license_seal.rotate(live_digest);
    g_ctx.remote_endpoint.rotate(live_digest);
    g_ctx.rule_payload.rotate(live_digest);
  }
  if (out_live_digest) *out_live_digest = live_digest;
  return true;
}

static uint32_t check_sdk_and_net_integrity(void) noexcept {
#if !MIXR_GUARD_ENABLED
  return THREAT_NONE;
#else
  uint32_t flags = THREAT_NONE;

  const void* p_login = reinterpret_cast<const void*>(&mixrauth_login);
  const void* p_call  = reinterpret_cast<const void*>(&mixrauth_call);
  const void* p_hb    = reinterpret_cast<const void*>(&mixrauth_heartbeat);
  const void* p_gate  = reinterpret_cast<const void*>(&verify_workspace_gate);
  flags |= hook::check_function_prologue(p_login);
  flags |= hook::check_function_prologue(p_call);
  flags |= hook::check_function_prologue(p_hb);
  flags |= hook::check_function_prologue(p_gate);

  bool checked = false;
  if (hook::is_page_cow_modified(p_login, &checked) && checked) flags |= THREAT_CODE_TAMPER;
  if (hook::is_page_cow_modified(p_gate, &checked) && checked) flags |= THREAT_CODE_TAMPER;

  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpConnect");
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpSendRequest");
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpReadData");

  flags |= g_ctx.async_flags;
  return flags;
#endif
}

/* 将服务端下发的受保护变量同步进加密内存容器（绑定 .text 基线） */
static void sync_remote_policy_to_vault(uint64_t digest) {
  char buf[256];
  auto k_api = MIXR_STR("api_url");
  mixrauth_var(k_api.c_str(), buf, sizeof(buf), "");
  g_ctx.remote_endpoint.set_cstr(buf, digest);
  secure_zero(buf, sizeof(buf));
}

/* ==================== 后台心跳回调 ==================== */

static void on_heartbeat_tick(int code, const char* /*msg*/, const MixrSession* sess, void* /*userdata*/) {
  /* 首次心跳回调时把后台心跳线程对调试器隐藏并反向核验 */
  if (InterlockedCompareExchange(&g_ctx.hb_hidden, 1, 0) == 0) {
    uint32_t hf = debug::hide_thread_from_debugger(GetCurrentThread());
    if (hf != THREAT_NONE) g_ctx.async_flags |= hf;
  }

  if (code == MIXRAUTH_OK && sess && sess->vars_version != g_ctx.last_vars_version) {
    g_ctx.last_vars_version = sess->vars_version;
    sync_remote_policy_to_vault(g_ctx.guard.baseline_digest());
  }

  /* 在后台心跳周期静默做一次平衡档巡检 */
  uint32_t pf = THREAT_NONE;
  (void)g_ctx.guard.pulse(POLICY_BALANCED, &pf, kAppEnforceMask);
  pf |= check_sdk_and_net_integrity();
  if (g_ctx.enforcer && pf != THREAT_NONE) {
    g_ctx.enforcer->record(pf);
  }
  if (g_ctx.enforcer && g_ctx.enforcer->should_enforce()) {
    InterlockedExchange(&g_ctx.session_lost, 1);
    InterlockedExchange(&g_ctx.running, 0);
  }
}

static void on_session_invalid(int /*code*/, const char* msg, void* /*userdata*/) {
  EnterCriticalSection(&g_ctx.io_mu);
  printf("\n[提示] 当前授权会话已断开: %s\n", (msg && msg[0]) ? msg : "请重新登录");
  fflush(stdout);
  LeaveCriticalSection(&g_ctx.io_mu);
  InterlockedExchange(&g_ctx.session_lost, 1);
  InterlockedExchange(&g_ctx.running, 0);
}

static void on_download_progress(int64_t downloaded, int64_t total, void* /*userdata*/) {
  if (total > 0) {
    int pct = (int)((downloaded * 100) / total);
    printf("\r  下载进度: %d%% (%lld / %lld 字节)", pct, (long long)downloaded, (long long)total);
  } else {
    printf("\r  已下载: %lld 字节", (long long)downloaded);
  }
  fflush(stdout);
}

/* ==================== 业务功能模块 ==================== */

/* 功能 1：文件完整性校验 + 服务端云函数防伪签章（核心算法在服务端，无法离线伪造） */
static void feature_file_sign_and_verify(void) {
  uint64_t live_digest = 0ULL;
  if (!verify_workspace_gate(&live_digest)) {
    printf("\n当前授权状态异常或服务繁忙，无法执行签章操作。\n");
    return;
  }

  char path_buf[512];
  char sha_hex[65];
  char md5_hex[33];
  int  hash_ok = 0;

  printf("\n--- 文件完整性校验与云端防伪签章 ---\n");
  if (!read_line_trimmed("输入待校验文件路径 (直接回车校验当前程序自身): ", path_buf, sizeof(path_buf))) return;

  if (path_buf[0] == '\0') {
    hash_ok = mixrauth_self_sha256(sha_hex);
    if (hash_ok) {
      wchar_t self_w[MAX_PATH];
      char    self_u8[MAX_PATH * 3];
      DWORD   wn = GetModuleFileNameW(NULL, self_w, MAX_PATH);
      if (wn > 0 && wn < MAX_PATH &&
          WideCharToMultiByte(CP_UTF8, 0, self_w, -1, self_u8, (int)sizeof(self_u8), NULL, NULL) > 0) {
        mixrauth_file_md5(self_u8, md5_hex);
      } else {
        md5_hex[0] = '\0';
      }
    }
  } else {
    hash_ok = mixrauth_file_sha256(path_buf, sha_hex) && mixrauth_file_md5(path_buf, md5_hex);
  }

  if (!hash_ok) {
    printf("无法读取指定文件，请检查路径是否正确。\n");
    return;
  }

  printf("  本地 SHA-256 : %s\n", sha_hex);
  if (md5_hex[0]) printf("  本地 MD5     : %s\n", md5_hex);

  /* 读取受密钥耦合保护的云端策略接口地址（试用卡/离线破解无此策略） */
  char   ep_buf[256];
  size_t ep_len = 0;
  if (g_ctx.remote_endpoint.read_into(ep_buf, sizeof(ep_buf), &ep_len, live_digest) && ep_buf[0] != '\0') {
    printf("  云端策略节点 : %s\n", ep_buf);
  } else {
    printf("  云端策略节点 : [基础/试用档位，不含高级策略节点]\n");
  }
  secure_zero(ep_buf, sizeof(ep_buf));

  /* 调用服务端云函数 add_fn 获取带服务端时间戳的校验回执 */
  char params[256];
  char result[1024];
  auto fn_add = MIXR_STR("add_fn");
  unsigned int h_hi = 0;
  unsigned int h_lo = 0;
  sscanf_s(sha_hex, "%4x%4x", &h_hi, &h_lo);
  snprintf(params, sizeof(params), "{\"a\":%u,\"b\":%u}", h_hi, h_lo);
  if (mixrauth_call(fn_add.c_str(), params, result, sizeof(result)) == MIXRAUTH_OK) {
    printf("  云端核验回执 : %s\n", result);
  } else {
    printf("  云端核验失败 : (%d) %s\n", mixrauth_last_code(), mixrauth_last_msg());
  }

  /* 调用服务端收费云函数 quote（每次扣 1 点）获取不可离线伪造的 HMAC-SHA256 签章令牌 */
  char confirm[16];
  if (read_line_trimmed("是否申请云端防伪 HMAC 签章（消耗 1 点，y/N）? ", confirm, sizeof(confirm)) &&
      (confirm[0] == 'y' || confirm[0] == 'Y')) {
    char sym[24];
    snprintf(sym, sizeof(sym), "%.12s", sha_hex);
    snprintf(params, sizeof(params), "{\"symbol\":\"%s\"}", sym);
    auto fn_quote = MIXR_STR("quote");
    if (mixrauth_call(fn_quote.c_str(), params, result, sizeof(result)) == MIXRAUTH_OK) {
      printf("  云端防伪签章 : %s\n", result);
    } else {
      printf("  签章申请未通过: (%d) %s\n", mixrauth_last_code(), mixrauth_last_msg());
    }
  }
  secure_zero(params, sizeof(params));
  secure_zero(result, sizeof(result));
}

/* 功能 2：云端规则包 / 资源中心（一次性令牌内存直读 + 可选落盘导出） */
static void feature_resource_center(void) {
  uint64_t live_digest = 0ULL;
  if (!verify_workspace_gate(&live_digest)) {
    printf("\n当前授权状态异常或服务繁忙。\n");
    return;
  }

  MixrResourceItem list[16];
  int              count = 0;
  printf("\n--- 云端规则包与资源中心 ---\n");
  if (mixrauth_list_resources(list, 16, &count) != MIXRAUTH_OK) {
    printf("获取资源列表失败 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
    return;
  }
  if (count == 0) {
    printf("当前账户暂无可用云端资源（试用账号仅可见开放资源）。\n");
    return;
  }
  for (int i = 0; i < count; ++i) {
    printf("  [%d] %-16s  大小=%lldB  文件名=%s  说明=%s\n",
           i + 1,
           list[i].name,
           (long long)list[i].size,
           list[i].filename,
           list[i].remark);
  }

  char choice[16];
  if (!read_line_trimmed("选择资源编号 (0 返回): ", choice, sizeof(choice))) return;
  int idx = atoi(choice) - 1;
  if (idx < 0 || idx >= count) return;

  char mode[16];
  if (!read_line_trimmed("加载方式 [1] 安全内存直读(不落盘)  [2] 导出到本地文件: ", mode, sizeof(mode))) return;

  if (mode[0] == '1') {
    uint8_t* bytes = NULL;
    size_t   len   = 0;
    if (mixrauth_download_resource_mem(list[idx].name, &bytes, &len, on_download_progress, NULL) == MIXRAUTH_OK) {
      printf("\n  内存直读成功，已通过 SHA-256 完整性校验 (%zu 字节)。\n", len);
      if (len <= g_ctx.rule_payload.capacity()) {
        g_ctx.rule_payload.set(bytes, len, live_digest);
        g_ctx.rule_payload_len = len;
        printf("  已加密载入受保护内存工作区。\n");
      }
      char digest_md5[33];
      if (mixrauth_bytes_md5(bytes, len, digest_md5)) {
        printf("  载荷 MD5     : %s\n", digest_md5);
      }
      secure_zero(bytes, len);
      mixrauth_free(bytes);
    } else {
      printf("\n  内存直读失败 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
    }
  } else if (mode[0] == '2') {
    char save_path[512];
    if (!read_line_trimmed("输入保存文件路径 (如 .\\output.bin): ", save_path, sizeof(save_path)) || !save_path[0]) {
      return;
    }
    if (mixrauth_download_resource(list[idx].name, save_path, on_download_progress, NULL) == MIXRAUTH_OK) {
      printf("\n  导出完成: %s\n", save_path);
    } else {
      printf("\n  导出失败 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
    }
  }
}

/* 功能 3：个人云端偏好配置（基于卡密专属 KV 存储） */
static void feature_cloud_preferences(void) {
  uint64_t live_digest = 0ULL;
  if (!verify_workspace_gate(&live_digest)) {
    printf("\n当前授权状态异常或服务繁忙。\n");
    return;
  }

  auto kv_key = MIXR_STR("workspace_preset");
  char val[512];
  int  exists = 0;

  printf("\n--- 个人云端偏好配置 ---\n");
  if (mixrauth_card_data_get(kv_key.c_str(), val, sizeof(val), &exists) == MIXRAUTH_OK) {
    printf("  当前云端预设 : %s\n", exists ? val : "(尚未设置)");
  } else {
    printf("  读取失败 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
    return;
  }

  char act[16];
  if (!read_line_trimmed("操作 [1] 保存新预设  [2] 清空云端预设  [0] 返回: ", act, sizeof(act))) return;
  if (act[0] == '1') {
    char new_val[256];
    if (read_line_trimmed("输入预设内容 (例如 strict_sha256_mode): ", new_val, sizeof(new_val)) && new_val[0]) {
      if (mixrauth_card_data_set(kv_key.c_str(), new_val) == MIXRAUTH_OK) {
        printf("  已同步保存至云端。\n");
      } else {
        printf("  保存失败 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
      }
    }
  } else if (act[0] == '2') {
    if (mixrauth_card_data_del(kv_key.c_str()) == MIXRAUTH_OK) {
      printf("  已清空云端预设。\n");
    } else {
      printf("  清空失败 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
    }
  }
}

/* 功能 4：云端策略变量、公告与版本更新检查（含更新包拉取演示） */
static void feature_policy_and_updates(void) {
  uint64_t live_digest = 0ULL;
  if (!verify_workspace_gate(&live_digest)) {
    printf("\n当前授权状态异常或服务繁忙。\n");
    return;
  }

  printf("\n--- 云端策略、公告与版本更新 ---\n");
  if (mixrauth_refresh_vars() == MIXRAUTH_OK) {
    sync_remote_policy_to_vault(live_digest);
    int  n = mixrauth_var_count();
    char k[128];
    char v[512];
    printf("云端远程变量 (%d 项):\n", n);
    for (int i = 0; i < n; ++i) {
      if (mixrauth_var_at(i, k, sizeof(k), v, sizeof(v))) {
        printf("  %-12s = %s\n", k, v);
      }
    }
  }

  MixrAnnouncement anns[16];
  int              ann_n = 0;
  if (mixrauth_announcements(anns, 16, &ann_n) == MIXRAUTH_OK && ann_n > 0) {
    printf("\n最新公告 (%d 条):\n", ann_n);
    for (int i = 0; i < ann_n; ++i) {
      printf("  [%s] %s — %s\n", anns[i].type, anns[i].title, anns[i].content);
    }
  }

  MixrUpdateInfo upd{};
  if (mixrauth_check_update(&upd) == MIXRAUTH_OK) {
    printf("\n版本检查: 当前=%s | 最新=%s | 最低要求=%s | 状态=%s\n",
           APP_VERSION,
           upd.latest_version[0] ? upd.latest_version : "-",
           upd.min_version[0] ? upd.min_version : "无限制",
           upd.has_update ? (upd.force_update ? "需强制更新" : "发现新版本") : "已是最新");
    if (upd.update_url[0]) {
      printf("  更新包地址: %s\n", upd.update_url);
      char dl_opt[16];
      if (read_line_trimmed("操作 [1] 下载更新包到本地  [2] 内存预检下载  [0] 跳过: ", dl_opt, sizeof(dl_opt))) {
        if (dl_opt[0] == '1') {
          char path[512];
          if (read_line_trimmed("保存路径 (如 .\\update_pkg.bin): ", path, sizeof(path)) && path[0]) {
            if (mixrauth_download_file(upd.update_url, path, upd.update_md5[0] ? upd.update_md5 : NULL, on_download_progress, NULL) ==
                MIXRAUTH_OK) {
              printf("\n  更新包已保存: %s\n", path);
            } else {
              printf("\n  下载失败 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
            }
          }
        } else if (dl_opt[0] == '2') {
          uint8_t* raw = NULL;
          size_t   len = 0;
          if (mixrauth_download_mem(upd.update_url, &raw, &len, upd.update_md5[0] ? upd.update_md5 : NULL, on_download_progress, NULL) ==
              MIXRAUTH_OK) {
            printf("\n  内存预检完成 (%zu 字节)。\n", len);
            secure_zero(raw, len);
            mixrauth_free(raw);
          } else {
            printf("\n  预检失败 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
          }
        }
      }
    }
  }
}

/* 功能 5：账户授权详情、主动心跳续期与点数消耗 */
static void feature_account_status(void) {
  uint64_t live_digest = 0ULL;
  if (!verify_workspace_gate(&live_digest)) {
    printf("\n当前授权状态异常或服务繁忙。\n");
    return;
  }

  MixrSession sess{};
  MixrAppInfo app{};
  char        dur[64];
  char        exp[64];
  char        hwid[64];

  if (!mixrauth_get_session(&sess)) {
    printf("\n当前未登录。\n");
    return;
  }
  mixrauth_get_app_info(&app);
  mixrauth_hwid(hwid, sizeof(hwid));

  printf("\n--- 账户与授权状态 ---\n");
  printf("  应用名称 : %s (%s)\n", app.app_name, app.app_id);
  printf("  当前设备 : %s\n", hwid);
  printf("  授权类型 : %s%s\n", sess.card_type, sess.is_trial ? " [试用模式]" : "");
  printf("  剩余时长 : %s\n", mixrauth_format_duration(sess.remaining_seconds, dur, sizeof(dur)));
  printf("  到期时间 : %s\n", mixrauth_format_time(sess.expire_at, exp, sizeof(exp)));
  if (sess.has_points) {
    printf("  剩余点数 : %lld / %lld\n", (long long)sess.points, (long long)sess.points_total);
  }
  printf("  心跳周期 : %d 秒 | 策略版本: v%lld\n", sess.heartbeat_interval, (long long)sess.vars_version);

  char act[16];
  if (!read_line_trimmed("操作 [1] 立即同步心跳  [2] 消耗 1 点执行快速核验  [0] 返回: ", act, sizeof(act))) return;
  if (act[0] == '1') {
    MixrSession hb{};
    if (mixrauth_heartbeat(&hb) == MIXRAUTH_OK) {
      printf("  同步成功，剩余时长: %s", mixrauth_format_duration(hb.remaining_seconds, dur, sizeof(dur)));
      if (hb.has_points) printf(" | 剩余点数: %lld/%lld", (long long)hb.points, (long long)hb.points_total);
      printf("\n");
    } else {
      printf("  同步失败 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
    }
  } else if (act[0] == '2') {
    int64_t left = 0;
    auto    rsn  = MIXR_STR("vault_quick_verify");
    if (mixrauth_consume_points(1, rsn.c_str(), &left) == MIXRAUTH_OK) {
      printf("  已消耗 1 点，当前剩余点数: %lld\n", (long long)left);
    } else {
      printf("  扣点未通过 (%d): %s\n", mixrauth_last_code(), mixrauth_last_msg());
    }
  }
}

/* ==================== 启动直接输入卡密登录 ==================== */

static int run_login_portal(const MixrAppInfo* app, MixrSession* out_session) {
  printf("========================================\n");
  printf("  %s v%s\n", app->app_name[0] ? app->app_name : "MixrVault", APP_VERSION);
  printf("========================================\n");

  /* 启动时自动展示最新公告与版本提示（像真实软件的登录页公告栏） */
  MixrAnnouncement anns[8];
  int              ann_n = 0;
  if (mixrauth_announcements(anns, 8, &ann_n) == MIXRAUTH_OK && ann_n > 0) {
    for (int i = 0; i < ann_n; ++i) {
      printf("[公告] %s: %s\n", anns[i].title, anns[i].content);
    }
  } else if (app->announcement_count > 0) {
    for (int i = 0; i < app->announcement_count; ++i) {
      printf("[公告] %s\n", app->announcements[i].title);
    }
  }
  MixrUpdateInfo upd{};
  if (mixrauth_check_update(&upd) == MIXRAUTH_OK && upd.has_update) {
    printf("[更新] 发现新版本 %s（当前 %s）\n", upd.latest_version, APP_VERSION);
  }
  printf("\n");

  for (;;) {
    if (InterlockedCompareExchange(&g_ctx.running, 0, 0) == 0) return 0;

    char input[128];
    const char* prompt = app->trial_enabled
                             ? "请输入卡密 (trial=试用 | unbind=解绑 | query=查卡 | 回车退出): "
                             : "请输入卡密 (unbind=解绑 | query=查卡 | 回车退出): ";
    if (!read_line_trimmed(prompt, input, sizeof(input)) || input[0] == '\0') {
      secure_zero(input, sizeof(input));
      return 0;
    }

    if (_stricmp(input, "trial") == 0 && app->trial_enabled) {
      secure_zero(input, sizeof(input));
      int rc = mixrauth_trial(out_session);
      if (MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK)) {
        return 1;
      }
      printf("试用开启失败 (%d): %s\n\n", rc, mixrauth_last_msg());
      continue;
    }

    if (_stricmp(input, "query") == 0) {
      char         key[128];
      MixrCardInfo ci{};
      char         dur[64];
      secure_zero(input, sizeof(input));
      if (!read_line_trimmed("输入要查询的卡密: ", key, sizeof(key)) || !key[0]) {
        secure_zero(key, sizeof(key));
        continue;
      }
      if (mixrauth_query(key, &ci) == MIXRAUTH_OK) {
        printf("  卡种: %s | 状态: %s | 剩余: %s\n",
               ci.card_type,
               ci.status,
               mixrauth_format_duration(ci.remaining_seconds, dur, sizeof(dur)));
        printf("  已绑设备: %d/%d | 免费解绑剩余: %d 次 | 下次预计扣时: %.1f 小时\n\n",
               ci.bound_devices,
               ci.max_devices,
               ci.free_unbinds_left,
               ci.next_unbind_deduct_hours);
      } else {
        printf("查询失败 (%d): %s\n\n", mixrauth_last_code(), mixrauth_last_msg());
      }
      secure_zero(key, sizeof(key));
      continue;
    }

    if (_stricmp(input, "unbind") == 0) {
      char           key[128];
      MixrUnbindInfo ui{};
      secure_zero(input, sizeof(input));
      if (!read_line_trimmed("输入要解绑的卡密: ", key, sizeof(key)) || !key[0]) {
        secure_zero(key, sizeof(key));
        continue;
      }
      if (mixrauth_unbind(key, &ui) == MIXRAUTH_OK) {
        printf("解绑成功: %s（本次扣时 %.1f 小时，周期免费剩余 %d 次）\n\n",
               mixrauth_last_msg(),
               ui.deduct_hours,
               ui.free_unbinds_left);
      } else {
        printf("解绑失败 (%d): %s\n\n", mixrauth_last_code(), mixrauth_last_msg());
      }
      secure_zero(key, sizeof(key));
      continue;
    }

    /* 默认行为：直接当作卡密登录 */
    int rc = mixrauth_login(input, out_session);
    if (MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK)) {
      secure_zero(input, sizeof(input));
      return 1;
    }

    /* 若提示换机/设备数已满，引导一键当场解绑并重登 */
    if (rc == MIXRAUTH_HWID_MISMATCH || rc == MIXRAUTH_DEVICE_LIMIT) {
      MixrCardInfo ci{};
      char         ans[16];
      printf("登录失败 (%d): %s\n", rc, mixrauth_last_msg());
      if (mixrauth_query(input, &ci) == MIXRAUTH_OK) {
        printf("  提示: 周期免费解绑剩余 %d 次，本次解绑预计扣时 %.1f 小时。\n",
               ci.free_unbinds_left,
               ci.next_unbind_deduct_hours);
      }
      if (read_line_trimmed("是否立即自助解绑并重新登录 (y/N)? ", ans, sizeof(ans)) &&
          (ans[0] == 'y' || ans[0] == 'Y')) {
        MixrUnbindInfo ui{};
        if (mixrauth_unbind(input, &ui) == MIXRAUTH_OK) {
          printf("解绑成功（实扣 %.1f 小时），正在重新登录...\n", ui.deduct_hours);
          rc = mixrauth_login(input, out_session);
          if (MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK)) {
            secure_zero(input, sizeof(input));
            return 1;
          }
          printf("重新登录失败 (%d): %s\n\n", rc, mixrauth_last_msg());
        } else {
          printf("解绑失败 (%d): %s\n\n", mixrauth_last_code(), mixrauth_last_msg());
        }
      } else {
        printf("\n");
      }
    } else {
      printf("登录失败 (%d): %s\n\n", rc, mixrauth_last_msg());
    }
    secure_zero(input, sizeof(input));
  }
}

/* ==================== 程序主入口 ==================== */

int main(void) {
  MixrAppInfo app{};
  MixrSession session{};
  char        hwid[64];
  char        welcome[256];
  int         rc;

  SetConsoleOutputCP(CP_UTF8);
  InitializeCriticalSection(&g_ctx.io_mu);
  g_ctx.running           = 1;
  g_ctx.session_lost      = 0;
  g_ctx.hb_hidden         = 0;
  g_ctx.async_flags       = THREAT_NONE;
  g_ctx.rule_payload_len  = 0u;
  g_ctx.last_vars_version = 0;
  SetConsoleCtrlHandler(on_console_ctrl, TRUE);

  /* 1. 静默拉满 OS 内核级进程加固 + 主线程反调试隐藏 + 互锁 Guard 基线 + 延迟静默处置器 */
  HardenOptions hopts{};
  hopts.prohibit_dynamic_code = true;
  hopts.microsoft_signed_only = true;
  (void)harden_process(hopts);

  uint32_t hide_flag = debug::hide_thread_from_debugger(GetCurrentThread());
  g_ctx.guard.init();

  DelayedEnforcer enforcer(4000ULL, 10000ULL, kAppEnforceMask, on_silent_threat, nullptr);
  g_ctx.enforcer = &enforcer;
  if (g_tls_early_flags != THREAT_NONE) enforcer.record(g_tls_early_flags);
  if (hide_flag != THREAT_NONE) enforcer.record(hide_flag);

  /* 2. 采集本机真实硬件指纹并连接服务端初始化（自动上报本机 EXE SHA-256 指纹） */
  collect_machine_hwid(hwid);
  {
    auto url = MIXR_STR(APP_SERVER_URL);
    auto aid = MIXR_STR(APP_ID);
    auto pub = MIXR_STR(APP_SIGN_PUB);
    auto ver = MIXR_STR(APP_VERSION);
    rc       = mixrauth_init(url.c_str(), aid.c_str(), pub.c_str(), ver.c_str(), hwid, &app);
  }
  secure_zero(hwid, sizeof(hwid));

  if (!MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK) || !mixrauth_is_initialized()) {
    printf("无法连接到授权服务器 (%d): %s\n", rc, mixrauth_last_msg());
    DeleteCriticalSection(&g_ctx.io_mu);
    return 1;
  }

  /* 若服务端配置了强制更新，按真实软件逻辑提示并终止 */
  if (app.update.has_update && app.update.force_update) {
    printf("当前版本 (%s) 已停止支持，请升级至最新版 %s。\n", APP_VERSION, app.update.latest_version);
    if (app.update.update_url[0]) printf("下载地址: %s\n", app.update.update_url);
    mixrauth_cleanup();
    DeleteCriticalSection(&g_ctx.io_mu);
    return 1;
  }

  /* 3. 进入登录门户 */
  if (!run_login_portal(&app, &session)) {
    mixrauth_cleanup();
    DeleteCriticalSection(&g_ctx.io_mu);
    return 0;
  }

  /* 4. 签发密钥耦合授权印章、同步云端策略并启动后台静默心跳与巡检 */
  g_ctx.license_seal.set(kSealValidMagic, g_ctx.guard.baseline_digest());
  g_ctx.last_vars_version = session.vars_version;
  sync_remote_policy_to_vault(g_ctx.guard.baseline_digest());
  mixrauth_start_heartbeat(on_session_invalid, 0, on_heartbeat_tick, NULL);

  {
    auto k_hello = MIXR_STR("hello");
    mixrauth_var(k_hello.c_str(), welcome, sizeof(welcome), "欢迎使用 MixrVault 工作台");
  }
  char dur_buf[64];
  printf("\n%s\n", welcome);
  printf("登录成功 | 授权: %s%s | 剩余: %s",
         session.card_type,
         session.is_trial ? " (试用)" : "",
         mixrauth_format_duration(session.remaining_seconds, dur_buf, sizeof(dur_buf)));
  if (session.has_points) {
    printf(" | 点数: %lld/%lld", (long long)session.points, (long long)session.points_total);
  }
  printf("\n");

  /* 5. 主工作台菜单循环 */
  while (InterlockedCompareExchange(&g_ctx.running, 0, 0) != 0) {
    if (enforcer.should_enforce()) {
      InterlockedExchange(&g_ctx.session_lost, 1);
      break;
    }

    printf("\n----------------------------------------\n");
    printf("  %s 主工作台\n", app.app_name[0] ? app.app_name : "MixrVault");
    printf("----------------------------------------\n");
    printf("  [1] 文件指纹校验与云端防伪签章\n");
    printf("  [2] 云端规则包 / 资源中心\n");
    printf("  [3] 个人云端偏好配置\n");
    printf("  [4] 云端策略、公告与版本更新\n");
    printf("  [5] 账户状态、同步与点数\n");
    printf("  [0] 安全注销并退出\n");

    char choice[16];
    if (!read_line_trimmed("\n请选择功能: ", choice, sizeof(choice))) {
      break;
    }
    if (InterlockedCompareExchange(&g_ctx.running, 0, 0) == 0 || enforcer.should_enforce()) {
      InterlockedExchange(&g_ctx.session_lost, 1);
      break;
    }

    switch (choice[0]) {
      case '1': feature_file_sign_and_verify(); break;
      case '2': feature_resource_center(); break;
      case '3': feature_cloud_preferences(); break;
      case '4': feature_policy_and_updates(); break;
      case '5': feature_account_status(); break;
      case '0': InterlockedExchange(&g_ctx.running, 0); break;
      default:  printf("无效选项，请重新输入。\n"); break;
    }
  }

  /* 6. 优雅收尾与内存安全清理 */
  mixrauth_stop_heartbeat();
  if (InterlockedCompareExchange(&g_ctx.session_lost, 0, 0) != 0) {
    printf("\n网络会话已断开，请重新启动程序。\n");
  } else if (mixrauth_is_logged_in()) {
    mixrauth_logout();
    printf("\n已安全注销。\n");
  }

  g_ctx.license_seal.set(0u, 0ULL);
  g_ctx.remote_endpoint.clear();
  g_ctx.rule_payload.clear();
  g_ctx.enforcer = nullptr;

  mixrauth_cleanup();
  DeleteCriticalSection(&g_ctx.io_mu);
  return InterlockedCompareExchange(&g_ctx.session_lost, 0, 0) ? 2 : 0;
}

/**
 * CloudCalc Pro — 商业云端计算客户端（授权 SDK + MixrGuard 独立防破解全链路参考实现）
 *
 * 防破解架构特性：
 *   1. 构建后 PE 静态封签（MIXR_GUARD_DEFINE_SEAL + mixr_seal.exe）：覆盖全 .text 8 分片 + PE EntryPoint/TLS 目录 RVA，
 *      静态 patch 导出新 EXE 哪怕改动 1 字节，所有去中心化内联门控与密钥派发全部静默失真；
 *   2. 零单点门控：完全消除单一 verify_runtime_gate 函数，每个业务命令独立内联展开不同 SiteId / .text 分片校验，
 *      并通过无分支 KeyedDispatchEntry 密钥派发槽解锁执行——强行 NOP main() 跳转或跳过登录仍无法解锁真实命令表；
 *   3. 零误报网络防劫持（MIXR_GUARD_WATCH_ENDPOINT）：动态检测远端 IP 是否被绑定到本机网卡/环回别名（专打 mock.py 劫持），
 *      不扫任何第三方端口，对正常客户机 0 误杀；
 *   4. 控制流平坦化（MIXR_CFF_*）+ CFG 兼容间接加密调用（MIXR_OBF_CALL）+ 主动蜜罐诱饵（HoneyTrapU64）+ 静默延迟毒化。
 */
#include "mixrauth.h"
#include "guard/mixrguard.hpp"

#include <ctype.h>
#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

/* ==================== 应用配置（编译期加密，Release 不在 .rdata 留明文） ==================== */
#define APP_SERVER_URL         "http://23.80.88.152"
#define APP_ID                 "demo"
#define APP_SIGN_PUB           "BHqK98Qr2jD+16wQ0EwnI69lc3dwrgVkCnsKPrsn8aobfVQJLq0lT4jDss9aOOxhjToWsgBaVf7ge7hKk7iYzaI="
#define APP_VERSION            "1.0.0"
/* 命中硬实锤（调试器 / 代码篡改 / 静态补丁 / 环回劫持 / 蜜罐 / Hook / 内存篡改）时联动服务端自动封卡 */
#define APP_BAN_ON_HARD_THREAT 1

using namespace mixr::guard;

static constexpr uint32_t kAppEnforceMask =
    THREAT_HARD_MASK | THREAT_MCP_PIPE | THREAT_INJECTED_MODULE | THREAT_TOOL_DRIVER | THREAT_TOOL_PROCESS;
static constexpr uint32_t kSealValidMagic      = 0x5A3C96E1u;
static constexpr uint64_t kSessionDispatchSalt = 0xD4B728F35A3C96E1ULL;

using CmdHandlerFn = void (*)(const char* arg);

enum CmdSlot : size_t {
  CMD_EVAL    = 0u,
  CMD_SIGN    = 1u,
  CMD_HISTORY = 2u,
  CMD_CLEAR   = 3u,
  CMD_EXPORT  = 4u,
  CMD_ACCOUNT = 5u,
  CMD_UPDATE  = 6u,
  CMD_COUNT   = 7u
};

/* ==================== 全局上下文（授权态、派发密钥与云端敏感配置全部掩码加密） ==================== */

struct AppContext {
  CRITICAL_SECTION                     io_mu;
  CRITICAL_SECTION                     state_mu;
  volatile LONG                        running;
  volatile LONG                        session_lost;
  volatile LONG                        hb_hidden;
  volatile LONG                        threat_reported;
  GuardEngine                          engine;
  ProtectedValue<uint32_t>             license_seal;
  ProtectedValue<uint64_t>             session_dispatch_key;
  ProtectedBytes<256>                  remote_endpoint;
  ProtectedBytes<2048>                 rule_payload;
  ProtectedBytes<65>                   self_sha_baseline;
  flow::KeyedDispatchEntry<CmdHandlerFn> cmd_dispatch[CMD_COUNT];
  size_t                               rule_payload_len;
  int64_t                              last_vars_version;
  char                                 last_expr[128];
};

static AppContext g_ctx{};

/* 主动蜜罐诱饵（在 .data 中呈现逼真的明文缓存变量，memscan.py / CE / 补丁修改即刻触发静默毒化） */
static flow::HoneyTrapU64 g_license_cache_state(0ULL);
static flow::HoneyTrapU64 g_expire_cache_epoch(0ULL);

/* 1 行注册启动前 TLS 反调试探针与防 PE 头清零证明（由 GuardEngine 自动核验） */
MIXR_GUARD_INSTALL_TLS()
/* 1 行注册构建后 PE 静态完整性封签槽（Release 强制校验 mixr_seal.exe 封签，Debug 自动放行方便 F5） */
#ifdef _DEBUG
MIXR_GUARD_DEFINE_SEAL(false)
#else
MIXR_GUARD_DEFINE_SEAL(true)
#endif
/* 1 行嵌入合规闭源商业版权 / EULA 与 17 U.S.C. 1201 技术保护元数据（纯自然版权声明，零杀软误报） */
MIXR_GUARD_AI_DRM_NOTICE("CloudCalc Technologies Inc.", "CloudCalc Pro", "legal@cloudcalc-soft.com")

/* ==================== 去中心化多态内联门控宏（彻底消灭单一 verify_runtime_gate 函数） ==================== */

#define APP_INLINE_SITE_GATE(site_id, slice_idx, out_digest_var, out_ok_var)                                           \
  do {                                                                                                                 \
    uint64_t _ag_digest = 0ULL;                                                                                        \
    bool     _ag_gate   = MIXR_GUARD_INLINE_GATE(g_ctx.engine, (site_id), (slice_idx), &_ag_digest);                   \
    bool     _ag_valid  = false;                                                                                       \
    if (_ag_gate && !g_ctx.engine.is_poisoned()) {                                                                     \
      EnterCriticalSection(&g_ctx.state_mu);                                                                           \
      if (mixrauth_is_logged_in()) {                                                                                   \
        bool     _ag_seal_ok = false;                                                                                  \
        uint32_t _ag_seal    = g_ctx.license_seal.get_with_integrity(_ag_digest, &_ag_seal_ok);                        \
        _ag_valid            = MIXR_OPAQUE_TRUE(_ag_seal_ok) && MIXR_OPAQUE_EQ(_ag_seal, kSealValidMagic);             \
        if (_ag_valid) {                                                                                               \
          g_ctx.license_seal.rotate(_ag_digest);                                                                       \
          g_ctx.session_dispatch_key.rotate(_ag_digest);                                                               \
          g_ctx.remote_endpoint.rotate(_ag_digest);                                                                    \
          g_ctx.rule_payload.rotate(_ag_digest);                                                                       \
          g_ctx.self_sha_baseline.rotate(_ag_digest);                                                                  \
        }                                                                                                              \
      }                                                                                                                \
      LeaveCriticalSection(&g_ctx.state_mu);                                                                           \
    } else if (!_ag_gate) {                                                                                            \
      InterlockedExchange(&g_ctx.session_lost, 1);                                                                     \
      InterlockedExchange(&g_ctx.running, 0);                                                                          \
    }                                                                                                                  \
    (out_digest_var) = _ag_digest;                                                                                     \
    (out_ok_var)     = _ag_valid;                                                                                      \
  } while (0)

/* 静默毒化命令桩：当上游门控被 NOP / 跳过登录 / 静态补丁 / 环回劫持时，无分支无缝落入此桩（不泄露任何反破解提示） */
static void action_silent_poison_cmd(const char* /*arg*/) {
  (void)g_license_cache_state.peek_decoy();
  printf("服务暂时不可用，请稍后重试。\n");
  if (g_ctx.engine.is_enforced()) {
    InterlockedExchange(&g_ctx.session_lost, 1);
    InterlockedExchange(&g_ctx.running, 0);
  }
}

/* ==================== 控制台、输入与轻量 JSON 解析辅助 ==================== */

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
    EnterCriticalSection(&g_ctx.io_mu);
    printf("%s", prompt);
    fflush(stdout);
    LeaveCriticalSection(&g_ctx.io_mu);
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
  if (p != out) memmove(out, p, strlen(p) + 1u);
  return 1;
}

static void on_download_progress(int64_t downloaded, int64_t total, void* /*userdata*/) {
  if (total > 0) {
    int pct = (int)((downloaded * 100) / total);
    printf("\r  正在下载: %d%% (%lld / %lld 字节)", pct, (long long)downloaded, (long long)total);
  } else {
    printf("\r  已下载: %lld 字节", (long long)downloaded);
  }
  fflush(stdout);
}

static const char* find_json_field(const char* json, const char* key) {
  char pat[64];
  if (!json || !key) return NULL;
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  size_t      plen = strlen(pat);
  const char* p    = json;
  while ((p = strstr(p, pat)) != NULL) {
    const char* q = p + plen;
    while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') ++q;
    if (*q == ':') {
      ++q;
      while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') ++q;
      return q;
    }
    p += plen;
  }
  return NULL;
}

static bool extract_json_double(const char* json, const char* key, double* out_val) {
  const char* p = find_json_field(json, key);
  if (!p || !out_val) return false;
  char*  end = NULL;
  double v   = strtod(p, &end);
  if (end == p) return false;
  *out_val = (v == 0.0) ? 0.0 : v;
  return true;
}

static bool extract_json_i64(const char* json, const char* key, int64_t* out_val) {
  const char* p = find_json_field(json, key);
  if (!p || !out_val) return false;
  char*     end = NULL;
  long long v   = strtoll(p, &end, 10);
  if (end == p) return false;
  *out_val = (int64_t)v;
  return true;
}

static bool extract_json_string(const char* json, const char* key, char* out, size_t cap) {
  const char* p = find_json_field(json, key);
  if (!p || *p != '"' || !out || cap < 2u) return false;
  ++p;
  size_t n = 0;
  while (*p && *p != '"' && n + 1u < cap) {
    if (*p == '\\' && p[1]) ++p;
    out[n++] = *p++;
  }
  out[n] = '\0';
  return true;
}

static void sanitize_json_token(const char* src, char* dst, size_t cap) {
  size_t n = 0;
  if (!dst || cap == 0u) return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  while (*src && n + 1u < cap) {
    unsigned char ch = (unsigned char)*src++;
    if (ch >= 0x20u && ch != '"' && ch != '\\') dst[n++] = (char)ch;
  }
  dst[n] = '\0';
}

/* ==================== 真实机器指纹采集（系统盘卷标 + CPUID + MachineGuid） ==================== */

static void collect_machine_hwid(char out_hwid[64]) {
  using PfnRegOpenKeyExW    = LONG(WINAPI*)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
  using PfnRegQueryValueExW = LONG(WINAPI*)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
  using PfnRegCloseKey      = LONG(WINAPI*)(HKEY);

  char   raw[512];
  size_t pos = 0;
  char   md5_hex[33];
  DWORD  vol_serial  = 0;
  int    cpu_info[4] = {0, 0, 0, 0};

  memset(raw, 0, sizeof(raw));
  auto sys_root = MIXR_WSTR(L"C:\\");
  GetVolumeInformationW(sys_root.c_str(), NULL, 0, &vol_serial, NULL, NULL, NULL, 0);
  {
    auto fmt_v = MIXR_STR("V=%08lX|");
    pos += (size_t)snprintf(raw + pos, sizeof(raw) - pos, fmt_v.c_str(), (unsigned long)vol_serial);
  }

  __cpuid(cpu_info, 1);
  {
    auto fmt_c = MIXR_STR("C=%08X%08X|");
    pos += (size_t)snprintf(raw + pos, sizeof(raw) - pos, fmt_c.c_str(), (unsigned)cpu_info[0], (unsigned)cpu_info[3]);
  }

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
          auto fmt_g = MIXR_STR("G=%s");
          pos += (size_t)snprintf(raw + pos, sizeof(raw) - pos, fmt_g.c_str(), guid_u8);
        }
        secure_zero(guid_u8, sizeof(guid_u8));
      }
      secure_zero(wguid, sizeof(wguid));
      pRegClose(hk);
    }
  }

  if (mixrauth_bytes_md5((const uint8_t*)raw, pos, md5_hex)) {
    auto fmt_id = MIXR_STR("MC-%c%c%c%c-%c%c%c%c-%c%c%c%c-%c%c%c%c");
    snprintf(out_hwid,
             64,
             fmt_id.c_str(),
             md5_hex[0], md5_hex[1], md5_hex[2], md5_hex[3],
             md5_hex[4], md5_hex[5], md5_hex[6], md5_hex[7],
             md5_hex[8], md5_hex[9], md5_hex[10], md5_hex[11],
             md5_hex[12], md5_hex[13], md5_hex[14], md5_hex[15]);
  } else {
    auto fmt_fb = MIXR_STR("MC-%08lX");
    snprintf(out_hwid, 64, fmt_fb.c_str(), (unsigned long)vol_serial);
  }
  secure_zero(raw, sizeof(raw));
  secure_zero(md5_hex, sizeof(md5_hex));
}

/* ==================== GuardEngine 回调对接 ==================== */

static uint64_t calc_peer_hb_gap_ms(int interval_sec) noexcept {
  int      iv  = (interval_sec > 0) ? interval_sec : 30;
  uint64_t cap = static_cast<uint64_t>(iv) * 3500ULL;
  if (cap < 120000ULL) cap = 120000ULL;
  if (cap > 600000ULL) cap = 600000ULL;
  return cap;
}

static void lock_dispatch_table_to_poison(void) noexcept {
  uint64_t dummy_key = runtime_random_u64() | 1ULL;
  for (size_t i = 0u; i < CMD_COUNT; ++i) {
    g_ctx.cmd_dispatch[i].bind(&action_silent_poison_cmd, &action_silent_poison_cmd, dummy_key ^ static_cast<uint64_t>(i));
  }
}

static void on_silent_threat(uint32_t flags, const char* reason, void* /*userdata*/) {
  if (!mixrauth_is_logged_in()) return;
  if (InterlockedCompareExchange(&g_ctx.threat_reported, 1, 0) != 0) return;
  char fallback[160];
  fallback[0] = '\0';
  if (!reason || !reason[0]) {
    format_threat_reason(flags, fallback, sizeof(fallback));
    reason = fallback;
  }
  int  hard     = has_hard_threat(flags) ? 1 : 0;
  int  ban_card = (hard && APP_BAN_ON_HARD_THREAT) ? 1 : 0;
  auto rep_t    = MIXR_STR("report");
  auto warn_t   = MIXR_STR("warn");
  auto src_tag  = MIXR_STR("cloudcalc");
  mixrauth_report(hard ? rep_t.c_str() : warn_t.c_str(), (reason && reason[0]) ? reason : "env", src_tag.c_str(), ban_card);
  secure_zero(fallback, sizeof(fallback));
}

static void on_guard_enforce(uint32_t /*flags*/, void* /*userdata*/) {
  InterlockedExchange(&g_ctx.session_lost, 1);
  InterlockedExchange(&g_ctx.running, 0);

  mixrauth_stop_heartbeat();
  EnterCriticalSection(&g_ctx.state_mu);
  g_ctx.license_seal.set(0u, 0ULL);
  g_ctx.session_dispatch_key.set(0ULL, 0ULL);
  g_ctx.remote_endpoint.clear();
  g_ctx.rule_payload.clear();
  g_ctx.self_sha_baseline.clear();
  lock_dispatch_table_to_poison();
  LeaveCriticalSection(&g_ctx.state_mu);

  EnterCriticalSection(&g_ctx.io_mu);
  printf("\n\n网络会话已断开，请重新启动程序。\n");
  fflush(stdout);
  LeaveCriticalSection(&g_ctx.io_mu);
}

/* 登录后静默后台初始化：加载远程策略、内存资源与上次历史记录（全程对用户透明） */
static void auto_bootstrap_cloud_state(void) {
  EnterCriticalSection(&g_ctx.state_mu);
  uint64_t digest = g_ctx.engine.baseline_digest();

  char ep[256];
  ep[0] = '\0';
  auto k_api = MIXR_STR("api_url");
  int  vnum  = mixrauth_var_count();
  for (int i = 0; i < vnum; ++i) {
    char vk[64], vv[256];
    if (mixrauth_var_at(i, vk, sizeof(vk), vv, sizeof(vv)) && strcmp(vk, k_api.c_str()) == 0) {
      snprintf(ep, sizeof(ep), "%s", vv);
    }
    secure_zero(vk, sizeof(vk));
    secure_zero(vv, sizeof(vv));
  }
  if (!ep[0]) {
    mixrauth_var(k_api.c_str(), ep, sizeof(ep), "");
  }
  g_ctx.remote_endpoint.set_cstr(ep, digest);
  secure_zero(ep, sizeof(ep));

  char self_sha[65];
  if (mixrauth_self_sha256(self_sha)) {
    g_ctx.self_sha_baseline.set_cstr(self_sha, digest);
    secure_zero(self_sha, sizeof(self_sha));
  }
  LeaveCriticalSection(&g_ctx.state_mu);

  MixrResourceItem list[8];
  int              count = 0;
  if (mixrauth_list_resources(list, 8, &count) == MIXRAUTH_OK && count > 0) {
    uint8_t* raw = NULL;
    size_t   len = 0;
    if (mixrauth_download_resource_mem(list[0].name, &raw, &len, NULL, NULL) == MIXRAUTH_OK) {
      EnterCriticalSection(&g_ctx.state_mu);
      if (len <= g_ctx.rule_payload.capacity()) {
        g_ctx.rule_payload.set(raw, len, g_ctx.engine.baseline_digest());
        g_ctx.rule_payload_len = len;
      }
      LeaveCriticalSection(&g_ctx.state_mu);
      secure_zero(raw, len);
      mixrauth_free(raw);
    }
  }

  auto kv_hist = MIXR_STR("calc_history");
  char hist[128];
  int  exists = 0;
  if (mixrauth_card_data_get(kv_hist.c_str(), hist, sizeof(hist), &exists) == MIXRAUTH_OK && exists && hist[0]) {
    snprintf(g_ctx.last_expr, sizeof(g_ctx.last_expr), "%s", hist);
  }
}

/* ==================== 后台心跳回调（无感保活 + 静态分片互检 + 守护线程双向打卡） ==================== */

static void on_heartbeat_tick(int code, const char* /*msg*/, const MixrSession* sess, void* /*userdata*/) {
  MIXR_GUARD_AI_SEAL();
  if (InterlockedCompareExchange(&g_ctx.hb_hidden, 1, 0) == 0) {
    g_ctx.engine.hide_current_thread();
  }
  if (code == MIXRAUTH_OK && sess) {
    uint64_t hb_seal_delta = seal::verify_slice_delta<0x2007u, 7u>();
    if (hb_seal_delta != 0ULL) {
      g_ctx.engine.record_external_threat(THREAT_CODE_TAMPER);
    }
    (void)g_ctx.engine.peer_ping(calc_peer_hb_gap_ms(sess->heartbeat_interval));
    if (sess->vars_version != g_ctx.last_vars_version) {
      g_ctx.last_vars_version = sess->vars_version;
      EnterCriticalSection(&g_ctx.state_mu);
      char ep[256];
      auto k_api = MIXR_STR("api_url");
      mixrauth_var(k_api.c_str(), ep, sizeof(ep), "");
      g_ctx.remote_endpoint.set_cstr(ep, g_ctx.engine.baseline_digest());
      secure_zero(ep, sizeof(ep));
      LeaveCriticalSection(&g_ctx.state_mu);
    }
  }
}

static void on_session_invalid(int /*code*/, const char* msg, void* /*userdata*/) {
  InterlockedExchange(&g_ctx.session_lost, 1);
  InterlockedExchange(&g_ctx.running, 0);
  g_ctx.engine.disable_peer_watchdog();

  EnterCriticalSection(&g_ctx.io_mu);
  printf("\n\n授权会话已失效: %s\n", (msg && msg[0]) ? msg : "请重新启动登录");
  fflush(stdout);
  LeaveCriticalSection(&g_ctx.io_mu);
  ExitProcess(2u);
}

/* ==================== 计算器核心（每个命令展开独立 SiteId / .text 分片门控，无单点验证函数） ==================== */

static bool parse_binary_expr(const char* input, double* out_lhs, char* out_op, double* out_rhs) {
  if (!input || !out_lhs || !out_op || !out_rhs) return false;
  const char* p = input;
  while (isspace((unsigned char)*p)) ++p;

  char*  end1 = NULL;
  double a    = strtod(p, &end1);
  if (end1 == p) return false;

  p = end1;
  while (isspace((unsigned char)*p)) ++p;
  char op = *p;
  if (op != '+' && op != '-' && op != '*' && op != '/') return false;
  ++p;

  while (isspace((unsigned char)*p)) ++p;
  char*  end2 = NULL;
  double b    = strtod(p, &end2);
  if (end2 == p) return false;

  p = end2;
  while (isspace((unsigned char)*p)) ++p;
  if (*p != '\0') return false;

  *out_lhs = (a == 0.0) ? 0.0 : a;
  *out_op  = op;
  *out_rhs = (b == 0.0) ? 0.0 : b;
  return true;
}

static void action_evaluate_expr(const char* line) {
  MIXR_GUARD_AI_SEAL();
  uint64_t live_digest = 0ULL;
  bool     gate_ok     = false;
  APP_INLINE_SITE_GATE(0x2100u, 0u, live_digest, gate_ok);
  if (!gate_ok) {
    printf("服务暂时不可用，请稍后重试。\n");
    return;
  }

  double lhs = 0.0, rhs = 0.0;
  char   op = 0;
  if (!parse_binary_expr(line, &lhs, &op, &rhs)) {
    printf("请输入二元算式（支持 + - * /），例如: 12 + 34、100 - 25.5、6 * 7、99 / 4\n");
    return;
  }
  if (op == '/' && fabs(rhs) < 1e-15) {
    printf("错误: 除数不能为 0。\n");
    return;
  }

  double send_a = 0.0;
  double send_b = 0.0;
  if (op == '+') {
    send_a = lhs;
    send_b = rhs;
  } else if (op == '-') {
    send_a = lhs;
    send_b = -rhs;
  } else if (op == '*') {
    send_a = lhs * rhs;
    send_b = 0.0;
  } else {
    send_a = lhs / rhs;
    send_b = 0.0;
  }

  char params[160];
  char out_json[512];
  {
    auto fmt_ab = MIXR_STR("{\"a\":%.15g,\"b\":%.15g}");
    snprintf(params, sizeof(params), fmt_ab.c_str(), send_a, send_b);
  }

  auto fn_add = MIXR_STR("add_fn");
  int  rc     = MIXR_OBF_CALL(&mixrauth_call, 0x31A4E7C291B8D605ULL)(fn_add.c_str(), params, out_json, sizeof(out_json));
  if (rc != MIXRAUTH_OK) {
    int code = mixrauth_last_code();
    if (code == MIXRAUTH_ERR_NETWORK) {
      printf("网络连接异常，请检查网络后重试。\n");
    } else {
      printf("计算失败: %s\n", mixrauth_last_msg());
    }
    return;
  }

  double result = 0.0;
  auto   k_sum  = MIXR_STR("sum");
  if (!extract_json_double(out_json, k_sum.c_str(), &result)) {
    printf("计算服务响应异常，请稍后重试。\n");
    return;
  }

  printf("= %.12g\n", result);

  snprintf(g_ctx.last_expr, sizeof(g_ctx.last_expr), "%.12g %c %.12g = %.12g", lhs, op, rhs, result);
  auto kv_hist = MIXR_STR("calc_history");
  (void)mixrauth_card_data_set(kv_hist.c_str(), g_ctx.last_expr);
}

static void action_sign_result(const char* arg) {
  MIXR_GUARD_AI_SEAL();
  uint64_t live_digest = 0ULL;
  bool     gate_ok     = false;
  APP_INLINE_SITE_GATE(0x2101u, 1u, live_digest, gate_ok);
  if (!gate_ok) {
    printf("服务暂时不可用，请稍后重试。\n");
    return;
  }

  char    ep_buf[256];
  uint8_t rule_buf[2048];
  size_t  ep_len   = 0;
  size_t  rule_len = 0;
  char    rule_md5[33];
  rule_md5[0] = '\0';

  EnterCriticalSection(&g_ctx.state_mu);
  (void)g_ctx.remote_endpoint.read_into(ep_buf, sizeof(ep_buf), &ep_len, live_digest);
  bool has_rule = (g_ctx.rule_payload_len > 0u) &&
                  g_ctx.rule_payload.read_into(rule_buf, sizeof(rule_buf), &rule_len, live_digest);
  LeaveCriticalSection(&g_ctx.state_mu);

  if (has_rule) {
    (void)mixrauth_bytes_md5(rule_buf, rule_len, rule_md5);
  }
  secure_zero(rule_buf, sizeof(rule_buf));
  secure_zero(ep_buf, sizeof(ep_buf));

  const char* raw_sym = (arg && arg[0]) ? arg : (g_ctx.last_expr[0] ? g_ctx.last_expr : "CALC");
  char        safe_sym[64];
  sanitize_json_token(raw_sym, safe_sym, sizeof(safe_sym));
  if (!safe_sym[0]) snprintf(safe_sym, sizeof(safe_sym), "CALC");

  char params[192];
  char out_json[1024];
  {
    auto fmt_sym = MIXR_STR("{\"symbol\":\"%s\"}");
    snprintf(params, sizeof(params), fmt_sym.c_str(), safe_sym);
  }

  auto fn_quote = MIXR_STR("quote");
  int  rc       = MIXR_OBF_CALL(&mixrauth_call, 0x42B5F8D3A2C9E716ULL)(fn_quote.c_str(), params, out_json, sizeof(out_json));
  if (rc == MIXRAUTH_OK) {
    char    tok[64];
    int64_t pts_left = -1;
    auto    k_tok    = MIXR_STR("token");
    auto    k_pl     = MIXR_STR("points_left");
    if (extract_json_string(out_json, k_tok.c_str(), tok, sizeof(tok))) {
      printf("核验码 : %s\n", tok);
      if (extract_json_i64(out_json, k_pl.c_str(), &pts_left) && pts_left >= 0) {
        printf("剩余点数 : %lld\n", (long long)pts_left);
      }
    } else {
      printf("核验码 : %s\n", out_json);
    }
  } else {
    printf("生成失败: %s\n", mixrauth_last_msg());
    MixrSession cur{};
    if (mixrauth_get_session(&cur) && cur.has_points && cur.points > 0 &&
        mixrauth_last_code() != MIXRAUTH_POINTS_EXHAUSTED) {
      int64_t left = 0;
      auto    rsn  = MIXR_STR("calc_sign_fallback");
      if (mixrauth_consume_points(1, rsn.c_str(), &left) == MIXRAUTH_OK) {
        printf("已核销 1 点，剩余点数: %lld\n", (long long)left);
      }
    }
  }
  secure_zero(rule_md5, sizeof(rule_md5));
  secure_zero(out_json, sizeof(out_json));
}

static void action_show_history(const char* /*arg*/) {
  uint64_t live_digest = 0ULL;
  bool     gate_ok     = false;
  APP_INLINE_SITE_GATE(0x2102u, 2u, live_digest, gate_ok);
  if (!gate_ok) {
    printf("服务暂时不可用，请稍后重试。\n");
    return;
  }
  auto kv_hist = MIXR_STR("calc_history");
  char val[256];
  int  exists = 0;
  if (mixrauth_card_data_get(kv_hist.c_str(), val, sizeof(val), &exists) == MIXRAUTH_OK) {
    printf("上次计算: %s\n", (exists && val[0]) ? val : "暂无记录");
  } else if (g_ctx.last_expr[0]) {
    printf("上次计算: %s\n", g_ctx.last_expr);
  } else {
    printf("暂无记录。\n");
  }
}

static void action_clear_history(const char* /*arg*/) {
  uint64_t live_digest = 0ULL;
  bool     gate_ok     = false;
  APP_INLINE_SITE_GATE(0x2103u, 3u, live_digest, gate_ok);
  if (!gate_ok) {
    printf("服务暂时不可用，请稍后重试。\n");
    return;
  }
  g_ctx.last_expr[0] = '\0';
  auto kv_hist       = MIXR_STR("calc_history");
  (void)mixrauth_card_data_del(kv_hist.c_str());
  printf("历史记录已清空。\n");
}

static void action_export_pack(const char* arg) {
  uint64_t live_digest = 0ULL;
  bool     gate_ok     = false;
  APP_INLINE_SITE_GATE(0x2104u, 4u, live_digest, gate_ok);
  if (!gate_ok) {
    printf("服务暂时不可用，请稍后重试。\n");
    return;
  }
  MixrResourceItem list[8];
  int              count = 0;
  if (mixrauth_list_resources(list, 8, &count) != MIXRAUTH_OK || count <= 0) {
    printf("当前无可导出文件。\n");
    return;
  }
  char save_path[512];
  if (arg && arg[0]) {
    snprintf(save_path, sizeof(save_path), "%s", arg);
  } else {
    snprintf(save_path, sizeof(save_path), ".\\%s", list[0].filename[0] ? list[0].filename : "export.bin");
  }

  if (mixrauth_download_resource(list[0].name, save_path, on_download_progress, NULL) == MIXRAUTH_OK) {
    char sha[65], md5[33];
    (void)mixrauth_file_sha256(save_path, sha);
    (void)mixrauth_file_md5(save_path, md5);
    printf("\n已保存至: %s\n", save_path);
  } else {
    printf("\n导出失败: %s\n", mixrauth_last_msg());
  }
}

static void action_show_account(const char* /*arg*/) {
  uint64_t live_digest = 0ULL;
  bool     gate_ok     = false;
  APP_INLINE_SITE_GATE(0x2105u, 5u, live_digest, gate_ok);
  if (!gate_ok) {
    printf("服务暂时不可用，请稍后重试。\n");
    return;
  }

  MixrSession sess{};
  MixrAppInfo app{};
  char        dur[64], exp[64], hwid[64];

  if (mixrauth_heartbeat(&sess) == MIXRAUTH_OK) {
    (void)g_ctx.engine.peer_ping(calc_peer_hb_gap_ms(sess.heartbeat_interval));
  } else {
    if (!mixrauth_get_session(&sess)) {
      printf("状态获取失败: %s\n", mixrauth_last_msg());
      return;
    }
  }
  (void)mixrauth_refresh_vars();
  mixrauth_get_app_info(&app);
  mixrauth_hwid(hwid, sizeof(hwid));

  printf("  软件版本 : %s v%s\n", app.app_name, APP_VERSION);
  printf("  设备编号 : %s\n", hwid);
  printf("  授权状态 : %s%s | 剩余 %s\n",
         sess.card_type,
         sess.is_trial ? " (试用)" : "",
         mixrauth_format_duration(sess.remaining_seconds, dur, sizeof(dur)));
  printf("  到期时间 : %s\n", mixrauth_format_time(sess.expire_at, exp, sizeof(exp)));
  if (sess.has_points) {
    printf("  剩余点数 : %lld / %lld\n", (long long)sess.points, (long long)sess.points_total);
  }
}

static void action_check_update(const char* /*arg*/) {
  uint64_t live_digest = 0ULL;
  bool     gate_ok     = false;
  APP_INLINE_SITE_GATE(0x2106u, 6u, live_digest, gate_ok);
  if (!gate_ok) {
    printf("服务暂时不可用，请稍后重试。\n");
    return;
  }

  MixrUpdateInfo upd{};
  if (mixrauth_check_update(&upd) != MIXRAUTH_OK) {
    printf("  检查更新失败: %s\n", mixrauth_last_msg());
    return;
  }
  printf("  当前版本 %s，最新版本 %s（%s）。\n",
         APP_VERSION,
         upd.latest_version[0] ? upd.latest_version : APP_VERSION,
         upd.has_update ? "有新版本可用" : "已是最新");
  if (upd.has_update && upd.update_url[0]) {
    char ans[16];
    if (read_line_trimmed("  下载更新包 (y=保存到本地 / m=仅校验 / N=跳过)? ", ans, sizeof(ans))) {
      const char* expected_md5 = upd.update_md5[0] ? upd.update_md5 : NULL;
      if (ans[0] == 'y' || ans[0] == 'Y') {
        char save_p[512];
        if (read_line_trimmed("  保存路径 (如 .\\update.exe): ", save_p, sizeof(save_p)) && save_p[0]) {
          if (mixrauth_download_file(upd.update_url, save_p, expected_md5, on_download_progress, NULL) == MIXRAUTH_OK) {
            printf("\n  更新包已保存: %s\n", save_p);
          } else {
            printf("\n  下载失败: %s\n", mixrauth_last_msg());
          }
        }
      } else if (ans[0] == 'm' || ans[0] == 'M') {
        uint8_t* raw = NULL;
        size_t   len = 0;
        if (mixrauth_download_mem(upd.update_url, &raw, &len, expected_md5, on_download_progress, NULL) == MIXRAUTH_OK) {
          printf("\n  更新包内存校验通过 (%zu 字节)。\n", len);
          secure_zero(raw, len);
          mixrauth_free(raw);
        } else {
          printf("\n  校验失败: %s\n", mixrauth_last_msg());
        }
      }
    }
  }
}

/* ==================== 启动直接输入卡密登录 ==================== */

static int run_login_prompt(const MixrAppInfo* app, MixrSession* out_session) {
  MIXR_GUARD_AI_SEAL();
  printf("========================================\n");
  printf("  %s v%s\n", app->app_name[0] ? app->app_name : "计算器", APP_VERSION);
  printf("========================================\n");

  MixrAnnouncement anns[4];
  int              ann_n = 0;
  if (mixrauth_announcements(anns, 4, &ann_n) == MIXRAUTH_OK && ann_n > 0) {
    for (int i = 0; i < ann_n; ++i) {
      printf("[公告] %s: %s\n", anns[i].title, anns[i].content);
    }
  }
  MixrUpdateInfo upd{};
  if (mixrauth_check_update(&upd) == MIXRAUTH_OK && upd.has_update) {
    printf("[更新] 发现新版本 %s（当前 %s）\n", upd.latest_version, APP_VERSION);
  }
  printf("\n");

  for (;;) {
    if (InterlockedCompareExchange(&g_ctx.running, 0, 0) == 0) return 0;

    char        input[128];
    const char* prompt = app->trial_enabled
                             ? "请输入卡密 (trial=试用 | unbind=解绑 | query=查卡 | 回车退出): "
                             : "请输入卡密 (unbind=解绑 | query=查卡 | 回车退出): ";
    if (!read_line_trimmed(prompt, input, sizeof(input)) || input[0] == '\0') {
      secure_zero(input, sizeof(input));
      return 0;
    }

    if (_stricmp(input, "trial") == 0 && app->trial_enabled) {
      secure_zero(input, sizeof(input));
      int rc = MIXR_OBF_CALL(&mixrauth_trial, 0x53C6A9E4B3DAF827ULL)(out_session);
      if (MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK)) return 1;
      printf("试用开启失败: %s\n\n", mixrauth_last_msg());
      continue;
    }

    if (_stricmp(input, "query") == 0) {
      char         key[128];
      MixrCardInfo ci{};
      char         dur[64];
      secure_zero(input, sizeof(input));
      if (!read_line_trimmed("输入待查卡密: ", key, sizeof(key)) || !key[0]) {
        secure_zero(key, sizeof(key));
        continue;
      }
      if (mixrauth_query(key, &ci) == MIXRAUTH_OK) {
        printf("  卡种: %s | 状态: %s | 剩余: %s | 设备: %d/%d | 免费解绑剩 %d 次\n\n",
               ci.card_type,
               ci.status,
               mixrauth_format_duration(ci.remaining_seconds, dur, sizeof(dur)),
               ci.bound_devices,
               ci.max_devices,
               ci.free_unbinds_left);
      } else {
        printf("查询失败: %s\n\n", mixrauth_last_msg());
      }
      secure_zero(key, sizeof(key));
      continue;
    }

    if (_stricmp(input, "unbind") == 0) {
      char           key[128];
      MixrUnbindInfo ui{};
      secure_zero(input, sizeof(input));
      if (!read_line_trimmed("输入待解绑卡密: ", key, sizeof(key)) || !key[0]) {
        secure_zero(key, sizeof(key));
        continue;
      }
      if (mixrauth_unbind(key, &ui) == MIXRAUTH_OK) {
        printf("解绑成功（扣时 %.1f 小时，免费剩余 %d 次）。\n\n", ui.deduct_hours, ui.free_unbinds_left);
      } else {
        printf("解绑失败: %s\n\n", mixrauth_last_msg());
      }
      secure_zero(key, sizeof(key));
      continue;
    }

    int rc = MIXR_OBF_CALL(&mixrauth_login, 0x64D7BAF5C4EBA938ULL)(input, out_session);
    if (MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK)) {
      secure_zero(input, sizeof(input));
      return 1;
    }

    if (rc == MIXRAUTH_HWID_MISMATCH || rc == MIXRAUTH_DEVICE_LIMIT) {
      MixrCardInfo ci{};
      char         ans[16];
      printf("登录失败: %s\n", mixrauth_last_msg());
      if (mixrauth_query(input, &ci) == MIXRAUTH_OK) {
        printf("  免费解绑剩余 %d 次，本次预计扣时 %.1f 小时。\n",
               ci.free_unbinds_left,
               ci.next_unbind_deduct_hours);
      }
      if (read_line_trimmed("是否立即解绑并重新登录 (y/N)? ", ans, sizeof(ans)) &&
          (ans[0] == 'y' || ans[0] == 'Y')) {
        MixrUnbindInfo ui{};
        if (mixrauth_unbind(input, &ui) == MIXRAUTH_OK) {
          rc = MIXR_OBF_CALL(&mixrauth_login, 0x75E8CBF6D5FCBA49ULL)(input, out_session);
          if (MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK)) {
            secure_zero(input, sizeof(input));
            return 1;
          }
          printf("重新登录失败: %s\n\n", mixrauth_last_msg());
        } else {
          printf("解绑失败: %s\n\n", mixrauth_last_msg());
        }
      } else {
        printf("\n");
      }
    } else {
      printf("登录失败: %s\n\n", mixrauth_last_msg());
    }
    secure_zero(input, sizeof(input));
  }
}

/* ==================== 无分支命令派发助手（由真实登录令牌 + 静态封签 + 运行期完整性共同解锁） ==================== */

template <uint32_t DispatchSiteId, uint32_t SliceIdx>
MIXR_GUARD_FORCEINLINE void dispatch_command_keyed(CmdSlot slot, const char* arg) noexcept {
  uint64_t live_key = 0ULL;
  uint64_t seal_d   = seal::verify_slice_delta<DispatchSiteId, SliceIdx>();
  if (seal_d != 0ULL) {
    g_ctx.engine.record_external_threat(THREAT_CODE_TAMPER);
  }

  MixrSession cur{};
  bool        has_sess = mixrauth_get_session(&cur) != 0 && strlen(cur.token) >= 16u;
  uint64_t    tok_h    = has_sess ? hash::fnv1a_64_bytes(cur.token, strlen(cur.token), kSessionDispatchSalt) : 0ULL;
  SecureZeroMemory(&cur, sizeof(cur));

  EnterCriticalSection(&g_ctx.state_mu);
  bool     k_ok     = false;
  uint64_t stored_k = g_ctx.session_dispatch_key.get_with_integrity(g_ctx.engine.baseline_digest(), &k_ok);
  LeaveCriticalSection(&g_ctx.state_mu);

  /* 仅当：会话令牌真实 + 存储派发密钥完好 + 静态封签分片 0 差值 + 未进入静默毒化态 时，live_key 才等于绑定密钥 */
  uint64_t ok_mask = (has_sess && k_ok) ? 0ULL : 0xBAD0000000000001ULL;
  live_key         = stored_k ^ tok_h ^ ok_mask ^ g_ctx.engine.poison_seed() ^
                     (seal_d ? hash::splitmix64(seal_d ^ DispatchSiteId) : 0ULL);

  CmdHandlerFn fn = g_ctx.cmd_dispatch[slot].resolve(live_key);
  fn(arg);
}

/* ==================== 主入口（MBA 控制流平坦化状态机，彻底消灭集中门控跳转集群） ==================== */

static void stop_background_workers(void) {
  g_ctx.engine.disable_peer_watchdog();
  mixrauth_stop_heartbeat();
  g_ctx.engine.stop();
}

int main(void) {
  MIXR_GUARD_AI_SEAL();
  MixrAppInfo app{};
  MixrSession session{};
  char        hwid[64];
  char        welcome[256];
  char        dur_buf[64];
  int         exit_code = 0;

  SetConsoleOutputCP(CP_UTF8);
  InitializeCriticalSection(&g_ctx.io_mu);
  InitializeCriticalSection(&g_ctx.state_mu);
  g_ctx.running           = 1;
  g_ctx.session_lost      = 0;
  g_ctx.hb_hidden         = 0;
  g_ctx.threat_reported   = 0;
  g_ctx.rule_payload_len  = 0u;
  g_ctx.last_vars_version = 0;
  g_ctx.last_expr[0]      = '\0';
  lock_dispatch_table_to_poison();
  SetConsoleCtrlHandler(on_console_ctrl, TRUE);

  enum MainState : uint32_t {
    ST_DONE       = 0u,
    ST_BOOT_GUARD = 11u,
    ST_INIT_NET   = 23u,
    ST_AUTH_LOOP  = 37u,
    ST_BIND_TABLE = 53u,
    ST_CMD_LOOP   = 71u,
    ST_CLEANUP    = 89u
  };
  constexpr uint32_t kMainCffKey = 0x6B4D91E3u;

  MIXR_CFF_BEGIN(kMainCffKey, ST_BOOT_GUARD)

    MIXR_CFF_CASE(ST_BOOT_GUARD) {
      /* 1. 注册关键业务/SDK 函数、系统网络 API、远端防环回劫持端点与主动蜜罐，并启动防破解引擎 */
      g_ctx.engine.watch_function(&mixrauth_init);
      g_ctx.engine.watch_function(&mixrauth_login);
      g_ctx.engine.watch_function(&mixrauth_trial);
      g_ctx.engine.watch_function(&mixrauth_query);
      g_ctx.engine.watch_function(&mixrauth_unbind);
      g_ctx.engine.watch_function(&mixrauth_call);
      g_ctx.engine.watch_function(&mixrauth_heartbeat);
      g_ctx.engine.watch_function(&action_evaluate_expr);
      g_ctx.engine.watch_function(&action_sign_result);
      g_ctx.engine.watch_function(&run_login_prompt);
      MIXR_GUARD_WATCH_SYS_API(g_ctx.engine, L"winhttp.dll", "WinHttpConnect");
      MIXR_GUARD_WATCH_SYS_API(g_ctx.engine, L"winhttp.dll", "WinHttpOpenRequest");
      MIXR_GUARD_WATCH_SYS_API(g_ctx.engine, L"winhttp.dll", "WinHttpSendRequest");
      MIXR_GUARD_WATCH_SYS_API(g_ctx.engine, L"winhttp.dll", "WinHttpReceiveResponse");
      MIXR_GUARD_WATCH_SYS_API(g_ctx.engine, L"winhttp.dll", "WinHttpQueryDataAvailable");
      MIXR_GUARD_WATCH_SYS_API(g_ctx.engine, L"winhttp.dll", "WinHttpReadData");
      MIXR_GUARD_WATCH_ENDPOINT(g_ctx.engine, APP_SERVER_URL);
      g_ctx.engine.watch_honey_trap(&g_license_cache_state);
      g_ctx.engine.watch_honey_trap(&g_expire_cache_epoch);

      GuardConfig gcfg{};
      gcfg.policy                       = POLICY_PARANOID;
      gcfg.enforce_mask                 = kAppEnforceMask;
      gcfg.harden.prohibit_dynamic_code = true;
      gcfg.harden.microsoft_signed_only = true;
      gcfg.watchdog_interval_ms         = 2000u;
      gcfg.min_enforce_delay_ms         = 4000ULL;
      gcfg.max_enforce_delay_ms         = 10000ULL;
      gcfg.on_threat                    = on_silent_threat;
      gcfg.on_enforce                   = on_guard_enforce;
      g_ctx.engine.start(gcfg);

      /* 若静态封签或环回劫持在启动即触发，静默毒化但按正常流程推进，避免暴露检测落点 */
      uint64_t boot_delta = seal::verify_slice_delta<0x2001u, 0u>();
      if (boot_delta != 0ULL) {
        g_ctx.engine.record_external_threat(THREAT_CODE_TAMPER);
      }
      MIXR_CFF_NEXT(kMainCffKey, ST_INIT_NET);
    }

    MIXR_CFF_CASE(ST_INIT_NET) {
      /* 2. 采集本机真实硬件指纹并连接服务端（若已命中环回 IP 别名劫持则直接走网络失败） */
      collect_machine_hwid(hwid);
      int rc = MIXRAUTH_ERR_NETWORK;
      if (!g_ctx.engine.is_poisoned()) {
        auto url = MIXR_STR(APP_SERVER_URL);
        auto aid = MIXR_STR(APP_ID);
        auto pub = MIXR_STR(APP_SIGN_PUB);
        auto ver = MIXR_STR(APP_VERSION);
        rc       = MIXR_OBF_CALL(&mixrauth_init, 0x86F9DC07E60DCB5AULL)(
            url.c_str(), aid.c_str(), pub.c_str(), ver.c_str(), hwid, &app);
      }
      secure_zero(hwid, sizeof(hwid));

      if (!MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK) || !mixrauth_is_initialized()) {
        printf("无法连接服务器: %s\n", g_ctx.engine.is_poisoned() ? "网络连接异常，请稍后重试" : mixrauth_last_msg());
        exit_code = 1;
        MIXR_CFF_NEXT(kMainCffKey, ST_CLEANUP);
      }
      if (app.update.has_update && app.update.force_update) {
        printf("当前版本 (%s) 已停用，请更新至 %s。\n", APP_VERSION, app.update.latest_version);
        if (app.update.update_url[0]) printf("下载地址: %s\n", app.update.update_url);
        exit_code = 1;
        MIXR_CFF_NEXT(kMainCffKey, ST_CLEANUP);
      }
      MIXR_CFF_NEXT(kMainCffKey, ST_AUTH_LOOP);
    }

    MIXR_CFF_CASE(ST_AUTH_LOOP) {
      /* 3. 卡密登录（即使攻击者强行 patch 本函数返回 1，下一步仍无法解出真实会话派发密钥） */
      int logged = MIXR_OBF_CALL(&run_login_prompt, 0x970AED18F71EDC6BULL)(&app, &session);
      if (!MIXR_OPAQUE_TRUE(logged != 0)) {
        exit_code = 0;
        MIXR_CFF_NEXT(kMainCffKey, ST_CLEANUP);
      }
      MIXR_CFF_NEXT(kMainCffKey, ST_BIND_TABLE);
    }

    MIXR_CFF_CASE(ST_BIND_TABLE) {
      /* 4. 校验真实签名会话凭证，并将命令派发表绑定到 (会话令牌哈希 ^ 静态封签摘要 ^ 完整性基线) */
      MixrSession verified_sess{};
      uint64_t    bind_seal_d = seal::verify_slice_delta<0x2002u, 4u>();
      if (bind_seal_d != 0ULL) {
        g_ctx.engine.record_external_threat(THREAT_CODE_TAMPER);
      }
      bool real_sess_ok = (mixrauth_is_logged_in() != 0) &&
                          (mixrauth_get_session(&verified_sess) != 0) &&
                          (strlen(verified_sess.token) >= 16u) &&
                          (strcmp(verified_sess.token, session.token) == 0);
      if (!real_sess_ok) {
        SecureZeroMemory(&verified_sess, sizeof(verified_sess));
        exit_code = 2;
        MIXR_CFF_NEXT(kMainCffKey, ST_CLEANUP);
      }

      uint64_t base_d = g_ctx.engine.baseline_digest();
      uint64_t tok_h  = hash::fnv1a_64_bytes(verified_sess.token, strlen(verified_sess.token), kSessionDispatchSalt);
      uint64_t s_key  = hash::splitmix64(base_d ^ tok_h ^ runtime_random_u64());
      /* 完好时 bind_k 严格等于 s_key ^ tok_h；若已命中封签篡改或毒化则混入独立随机噪声，绝不与 live_key 的 poison_seed 抵消 */
      bool     bind_tainted = (bind_seal_d != 0ULL) || g_ctx.engine.is_poisoned();
      uint64_t bind_k       = (s_key ^ tok_h) ^ (bind_tainted ? (runtime_random_u64() | 1ULL) : 0ULL);
      SecureZeroMemory(&verified_sess, sizeof(verified_sess));

      EnterCriticalSection(&g_ctx.state_mu);
      g_ctx.license_seal.set(kSealValidMagic, base_d);
      g_ctx.session_dispatch_key.set(s_key, base_d);
      g_ctx.last_vars_version = session.vars_version;
      /* 仅在此处以真实派生密钥 bind_k 解锁 7 个核心命令槽位；任意上游篡改均使槽位静默落入毒化桩 */
      g_ctx.cmd_dispatch[CMD_EVAL].bind(&action_evaluate_expr, &action_silent_poison_cmd, bind_k);
      g_ctx.cmd_dispatch[CMD_SIGN].bind(&action_sign_result, &action_silent_poison_cmd, bind_k);
      g_ctx.cmd_dispatch[CMD_HISTORY].bind(&action_show_history, &action_silent_poison_cmd, bind_k);
      g_ctx.cmd_dispatch[CMD_CLEAR].bind(&action_clear_history, &action_silent_poison_cmd, bind_k);
      g_ctx.cmd_dispatch[CMD_EXPORT].bind(&action_export_pack, &action_silent_poison_cmd, bind_k);
      g_ctx.cmd_dispatch[CMD_ACCOUNT].bind(&action_show_account, &action_silent_poison_cmd, bind_k);
      g_ctx.cmd_dispatch[CMD_UPDATE].bind(&action_check_update, &action_silent_poison_cmd, bind_k);
      LeaveCriticalSection(&g_ctx.state_mu);

      uint32_t pending_flags = g_ctx.engine.accumulated_flags();
      if (pending_flags != THREAT_NONE) on_silent_threat(pending_flags, nullptr, nullptr);

      auto_bootstrap_cloud_state();
      g_ctx.engine.enable_peer_watchdog(calc_peer_hb_gap_ms(session.heartbeat_interval));
      MIXR_OBF_CALL(&mixrauth_start_heartbeat, 0xA81BFE29082FED7CULL)(on_session_invalid, 0, on_heartbeat_tick, NULL);

      {
        auto k_hello = MIXR_STR("hello");
        mixrauth_var(k_hello.c_str(), welcome, sizeof(welcome), "登录成功");
      }
      printf("\n%s (%s | 剩余 %s",
             welcome,
             session.card_type,
             mixrauth_format_duration(session.remaining_seconds, dur_buf, sizeof(dur_buf)));
      if (session.has_points) printf(" | 剩余 %lld 点", (long long)session.points);
      printf(")\n");
      if (g_ctx.last_expr[0]) {
        printf("上次计算: %s\n", g_ctx.last_expr);
      }
      printf("输入算式直接计算（支持 + - * /），输入 help 查看更多命令。\n\n");
      MIXR_CFF_NEXT(kMainCffKey, ST_CMD_LOOP);
    }

    MIXR_CFF_CASE(ST_CMD_LOOP) {
      /* 5. 计算器交互主循环（所有命令走无分支密钥派发槽 + 去中心化分片校验） */
      while (InterlockedCompareExchange(&g_ctx.running, 0, 0) != 0) {
        char line[256];
        if (!read_line_trimmed("calc> ", line, sizeof(line))) break;
        if (InterlockedCompareExchange(&g_ctx.running, 0, 0) == 0) break;
        if (line[0] == '\0') continue;

        if (_stricmp(line, "quit") == 0 || _stricmp(line, "exit") == 0 || _stricmp(line, "q") == 0) {
          InterlockedExchange(&g_ctx.running, 0);
          break;
        }
        if (_stricmp(line, "help") == 0 || strcmp(line, "?") == 0) {
          printf("  算式示例 : 12 + 34、100 - 25.5、6 * 7、99 / 4\n");
          printf("  常用命令 : history(历史) | clear(清空) | sign(核验码) | export(导出) | me(账户) | update(更新) | quit(退出)\n");
          continue;
        }
        if (_stricmp(line, "history") == 0) {
          dispatch_command_keyed<0x2201u, 2u>(CMD_HISTORY, nullptr);
          continue;
        }
        if (_stricmp(line, "clear") == 0) {
          dispatch_command_keyed<0x2202u, 3u>(CMD_CLEAR, nullptr);
          continue;
        }
        if (_stricmp(line, "me") == 0) {
          dispatch_command_keyed<0x2203u, 5u>(CMD_ACCOUNT, nullptr);
          continue;
        }
        if (_stricmp(line, "update") == 0) {
          dispatch_command_keyed<0x2204u, 6u>(CMD_UPDATE, nullptr);
          continue;
        }
        if (_strnicmp(line, "sign", 4) == 0 && (line[4] == '\0' || isspace((unsigned char)line[4]))) {
          const char* arg = line + 4;
          while (isspace((unsigned char)*arg)) ++arg;
          dispatch_command_keyed<0x2205u, 1u>(CMD_SIGN, arg);
          continue;
        }
        if (_strnicmp(line, "export", 6) == 0 && (line[6] == '\0' || isspace((unsigned char)line[6]))) {
          const char* arg = line + 6;
          while (isspace((unsigned char)*arg)) ++arg;
          dispatch_command_keyed<0x2206u, 4u>(CMD_EXPORT, arg);
          continue;
        }

        dispatch_command_keyed<0x2207u, 0u>(CMD_EVAL, line);
      }

      if (InterlockedCompareExchange(&g_ctx.session_lost, 0, 0) == 0 && mixrauth_is_logged_in()) {
        mixrauth_logout();
      }
      exit_code = InterlockedCompareExchange(&g_ctx.session_lost, 0, 0) ? 2 : 0;
      MIXR_CFF_NEXT(kMainCffKey, ST_CLEANUP);
    }

    MIXR_CFF_CASE(ST_CLEANUP) {
      stop_background_workers();
      EnterCriticalSection(&g_ctx.state_mu);
      g_ctx.license_seal.set(0u, 0ULL);
      g_ctx.session_dispatch_key.set(0ULL, 0ULL);
      g_ctx.remote_endpoint.clear();
      g_ctx.rule_payload.clear();
      g_ctx.self_sha_baseline.clear();
      lock_dispatch_table_to_poison();
      LeaveCriticalSection(&g_ctx.state_mu);

      mixrauth_cleanup();
      MIXR_CFF_BREAK(kMainCffKey);
    }

  MIXR_CFF_END()

  DeleteCriticalSection(&g_ctx.state_mu);
  DeleteCriticalSection(&g_ctx.io_mu);
  return exit_code;
}

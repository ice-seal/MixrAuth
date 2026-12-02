/**
 * MixrCalc — 简易云端计算器（MixrAuth 授权 SDK + MixrGuard 独立防破解参考实现）
 *
 * 真实商业桌面软件结构：
 *   1. 打开直接输入卡密登录；登录成功后无需任何手动初始化，直接进入 `calc>` 计算界面；
 *   2. 算术核心直连服务端云函数（add_fn 计算求值 + quote 扣点签发防伪凭证），
 *      计算历史自动同步云端 KV，远程策略变量与规则数据自动载入加密内存（不落盘）；
 *   3. 启动即拉起独立隐藏防破解守护线程（ThreadHideFromDebugger），每 2 秒后台自动静默巡检，
 *      即使用户停在登录或计算输入界面不操作，也能主动捕获调试器/Hook/CoW/CE-MCP/IDA-MCP 并延迟静默处置。
 *
 * 只需修改顶部 3 行服务端配置即可用 VS (vs/MixrAuth.sln) 或 CMake 编译运行。
 * 注：Debug 构建自动退让侵入式防护（MIXR_GUARD_ENABLED=0）方便 F5 调试；Release 全量生效。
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
/* 命中硬实锤（调试器 / 代码篡改 / Hook / 内存篡改）时是否联动服务端自动封卡：1=生产拉满，0=仅留痕 */
#define APP_BAN_ON_HARD_THREAT 1

using namespace mixr::guard;

static constexpr uint32_t kAppEnforceMask =
    THREAT_HARD_MASK | THREAT_MCP_PIPE | THREAT_INJECTED_MODULE | THREAT_TOOL_DRIVER | THREAT_TOOL_PROCESS;
static constexpr uint32_t kSealValidMagic = 0x5A3C96E1u;

/* ==================== 全局上下文（授权态与云端敏感配置全部掩码加密） ==================== */

struct AppContext {
  CRITICAL_SECTION         io_mu;
  CRITICAL_SECTION         state_mu;
  volatile LONG            running;
  volatile LONG            session_lost;
  volatile LONG            hb_hidden;
  volatile LONG            hb_started;
  volatile LONG            watchdog_booted;
  volatile LONG            threat_reported;
  volatile uint32_t        async_flags;
  uint64_t                 watchdog_spawn_ms;
  HANDLE                   stop_event;
  HANDLE                   watchdog_thread;
  InterlockedGuard         guard;
  DelayedEnforcer*         enforcer;
  ProtectedValue<uint32_t> license_seal;
  ProtectedValue<uint64_t> watchdog_alive_ms;
  ProtectedValue<uint64_t> hb_alive_ms;
  ProtectedBytes<256>      remote_endpoint;
  ProtectedBytes<2048>     rule_payload;
  ProtectedBytes<65>       self_sha_baseline;
  size_t                   rule_payload_len;
  int                      hb_interval_sec;
  int64_t                  last_vars_version;
  char                     last_expr[128];
};

static AppContext         g_ctx{};
static volatile uint32_t  g_tls_early_flags = THREAT_NONE;
static volatile uint64_t  g_tls_ran_proof   = 0ULL;
static constexpr uint64_t kTlsProofSalt     = 0x7B3E91C4D5A208F6ULL;

/* 启动前 TLS Callback 抢跑检测（Release 早于 main() 执行；同时写入进程绑定执行证明，防 PE 头清零 TLS 目录） */
static void on_tls_early_probe(uint32_t flags) noexcept {
  g_tls_early_flags |= flags;
  g_tls_ran_proof = hash::splitmix64(kTlsProofSalt ^ static_cast<uint64_t>(GetCurrentProcessId()));
}
MIXR_GUARD_REGISTER_TLS_PROBE(on_tls_early_probe)

/* ==================== 控制台、输入与轻量 JSON 解析辅助 ==================== */

static BOOL WINAPI on_console_ctrl(DWORD ctrl_type) {
  if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
    InterlockedExchange(&g_ctx.running, 0);
    if (g_ctx.stop_event) SetEvent(g_ctx.stop_event);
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

/* ==================== 全静默防破解引擎与独立后台守护线程 ==================== */

static void on_silent_threat(uint32_t flags, void* /*userdata*/) {
  if (!mixrauth_is_logged_in()) return;
  if (InterlockedCompareExchange(&g_ctx.threat_reported, 1, 0) != 0) return;
  char reason[128];
  format_threat_reason(flags, reason, sizeof(reason));
  int  hard     = has_hard_threat(flags) ? 1 : 0;
  int  ban_card = (hard && APP_BAN_ON_HARD_THREAT) ? 1 : 0;
  auto rep_t    = MIXR_STR("report");
  auto warn_t   = MIXR_STR("warn");
  auto src_tag  = MIXR_STR("mixrcalc");
  mixrauth_report(hard ? rep_t.c_str() : warn_t.c_str(), reason[0] ? reason : "env", src_tag.c_str(), ban_card);
  secure_zero(reason, sizeof(reason));
}

static uint32_t check_sdk_and_net_integrity(void) noexcept;
static DWORD WINAPI guard_watchdog_proc(LPVOID param);

/* 校验 TLS 执行证明 + 守护线程与心跳线程的双向存活戳（防 PE 清零 TLS、Hook CreateThread、挂起守护或 patch 心跳） */
static uint32_t check_worker_liveness_locked(uint64_t live_digest, bool check_watchdog, bool check_heartbeat) noexcept {
#if !MIXR_GUARD_ENABLED
  (void)live_digest;
  (void)check_watchdog;
  (void)check_heartbeat;
  return THREAT_NONE;
#else
  using PfnGetExitCodeThread = BOOL(WINAPI*)(HANDLE, LPDWORD);

  uint32_t flags  = THREAT_NONE;
  uint64_t now_ms = kuser::interrupt_time_ms();

  /* 1. 验证 PE TLS Callback 在进入 main() 前确实运行过（防清零 PE TLS 目录表） */
  uint64_t expect_tls = hash::splitmix64(kTlsProofSalt ^ static_cast<uint64_t>(GetCurrentProcessId()));
  if (opaque_barrier(g_tls_ran_proof) != opaque_barrier(expect_tls)) {
    flags |= THREAT_CODE_TAMPER;
  }

  /* 2. 校验守护线程处于 OS 活跃状态、已实际启动且最近 15 秒内健康打卡 */
  if (check_watchdog) {
    if (g_ctx.watchdog_thread == NULL) {
      flags |= THREAT_THREAD_UNHIDDEN;
    } else {
      auto  pGetExit = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "GetExitCodeThread", PfnGetExitCodeThread);
      DWORD ec       = STILL_ACTIVE;
      if (pGetExit && pGetExit(g_ctx.watchdog_thread, &ec) && ec != STILL_ACTIVE) {
        flags |= THREAT_THREAD_UNHIDDEN;
      }
      if (InterlockedCompareExchange(&g_ctx.watchdog_booted, 0, 0) == 0 &&
          now_ms > g_ctx.watchdog_spawn_ms + 3000ULL) {
        flags |= THREAT_THREAD_UNHIDDEN;
      }
      bool     wd_ok = false;
      uint64_t wd_ms = g_ctx.watchdog_alive_ms.get_with_integrity(live_digest, &wd_ok);
      if (!wd_ok || (now_ms > wd_ms && (now_ms - wd_ms) > 15000ULL)) {
        flags |= THREAT_THREAD_UNHIDDEN;
      }
    }
  }

  /* 3. 校验心跳线程周期打卡（防 patch 心跳入口为 ret 或挂起心跳线程） */
  if (check_heartbeat && InterlockedCompareExchange(&g_ctx.hb_started, 0, 0) != 0 && mixrauth_is_logged_in()) {
    bool     hb_ok  = false;
    uint64_t hb_ms  = g_ctx.hb_alive_ms.get_with_integrity(live_digest, &hb_ok);
    int      iv_sec = g_ctx.hb_interval_sec > 0 ? g_ctx.hb_interval_sec : 30;
    uint64_t cap_ms = static_cast<uint64_t>(iv_sec) * 3500ULL;
    if (cap_ms < 120000ULL) cap_ms = 120000ULL;
    if (cap_ms > 600000ULL) cap_ms = 600000ULL;
    if (!hb_ok || (now_ms > hb_ms && (now_ms - hb_ms) > cap_ms)) {
      flags |= THREAT_THREAD_UNHIDDEN;
    }
  }
  return flags;
#endif
}

MIXR_GUARD_NOINLINE static bool verify_runtime_gate(uint64_t* out_live_digest, bool check_caller) {
  if (out_live_digest) *out_live_digest = 0ULL;

  uint32_t caller_flag = check_caller ? MIXR_VERIFY_CALLER_LEGIT() : THREAT_NONE;

  EnterCriticalSection(&g_ctx.state_mu);
  uint32_t pulse_flags    = THREAT_NONE;
  uint64_t live_digest    = g_ctx.guard.pulse(POLICY_PARANOID, &pulse_flags, kAppEnforceMask);
  uint32_t extra_flags    = check_sdk_and_net_integrity();
  uint32_t liveness_flags = check_worker_liveness_locked(live_digest, check_caller, true);
  uint32_t all_flags      = caller_flag | pulse_flags | extra_flags | liveness_flags;

  if ((extra_flags & kAppEnforceMask) != 0u || (liveness_flags & kAppEnforceMask) != 0u || caller_flag != THREAT_NONE) {
    live_digest ^= hash::splitmix64(all_flags);
  }
  if (g_ctx.enforcer && all_flags != THREAT_NONE) {
    g_ctx.enforcer->record(all_flags);
  }

  bool should_kill = (g_ctx.enforcer && g_ctx.enforcer->should_enforce());
  bool seal_valid  = false;
  if (!should_kill && mixrauth_is_logged_in()) {
    bool     ok   = false;
    uint32_t seal = g_ctx.license_seal.get_with_integrity(live_digest, &ok);
    seal_valid    = MIXR_OPAQUE_TRUE(ok) && MIXR_OPAQUE_EQ(seal, kSealValidMagic);
    if (seal_valid && all_flags == THREAT_NONE) {
      g_ctx.license_seal.rotate(live_digest);
      g_ctx.watchdog_alive_ms.rotate(live_digest);
      if (InterlockedCompareExchange(&g_ctx.hb_started, 0, 0) != 0) {
        g_ctx.hb_alive_ms.rotate(live_digest);
      }
      g_ctx.remote_endpoint.rotate(live_digest);
      g_ctx.rule_payload.rotate(live_digest);
      g_ctx.self_sha_baseline.rotate(live_digest);
    }
  }
  LeaveCriticalSection(&g_ctx.state_mu);

  if (should_kill) {
    InterlockedExchange(&g_ctx.session_lost, 1);
    InterlockedExchange(&g_ctx.running, 0);
    return false;
  }
  if (out_live_digest) *out_live_digest = live_digest;
  return seal_valid;
}

static uint32_t check_sdk_and_net_integrity(void) noexcept {
#if !MIXR_GUARD_ENABLED
  return THREAT_NONE;
#else
  uint32_t flags = THREAT_NONE;

  const void* p_init   = reinterpret_cast<const void*>(&mixrauth_init);
  const void* p_login  = reinterpret_cast<const void*>(&mixrauth_login);
  const void* p_trial  = reinterpret_cast<const void*>(&mixrauth_trial);
  const void* p_query  = reinterpret_cast<const void*>(&mixrauth_query);
  const void* p_unbind = reinterpret_cast<const void*>(&mixrauth_unbind);
  const void* p_call   = reinterpret_cast<const void*>(&mixrauth_call);
  const void* p_hb     = reinterpret_cast<const void*>(&mixrauth_heartbeat);
  const void* p_gate   = reinterpret_cast<const void*>(&verify_runtime_gate);
  const void* p_wd     = reinterpret_cast<const void*>(&guard_watchdog_proc);

  flags |= hook::check_function_prologue(p_init);
  flags |= hook::check_function_prologue(p_login);
  flags |= hook::check_function_prologue(p_trial);
  flags |= hook::check_function_prologue(p_query);
  flags |= hook::check_function_prologue(p_unbind);
  flags |= hook::check_function_prologue(p_call);
  flags |= hook::check_function_prologue(p_hb);
  flags |= hook::check_function_prologue(p_gate);
  flags |= hook::check_function_prologue(p_wd);

  bool checked = false;
  if (hook::is_page_cow_modified(p_init, &checked) && checked) flags |= THREAT_CODE_TAMPER;
  if (hook::is_page_cow_modified(p_login, &checked) && checked) flags |= THREAT_CODE_TAMPER;
  if (hook::is_page_cow_modified(p_hb, &checked) && checked) flags |= THREAT_CODE_TAMPER;
  if (hook::is_page_cow_modified(p_gate, &checked) && checked) flags |= THREAT_CODE_TAMPER;

  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpConnect");
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpOpenRequest");
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpSendRequest");
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpReceiveResponse");
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpQueryDataAvailable");
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpReadData");

  flags |= g_ctx.async_flags;
  return flags;
#endif
}

/* 后台独立隐藏防破解守护线程：自程序启动起每 2 秒自动静默巡检（登录前后均生效） */
static DWORD WINAPI guard_watchdog_proc(LPVOID /*param*/) {
  InterlockedExchange(&g_ctx.watchdog_booted, 1);
  uint32_t hf = debug::hide_thread_from_debugger(GetCurrentThread());
  if (hf != THREAT_NONE) g_ctx.async_flags |= hf;

  while (WaitForSingleObject(g_ctx.stop_event, 2000u) == WAIT_TIMEOUT) {
    if (InterlockedCompareExchange(&g_ctx.running, 0, 0) == 0) break;

    uint64_t live_d = 0ULL;
    (void)verify_runtime_gate(&live_d, false);

    EnterCriticalSection(&g_ctx.state_mu);
    if (live_d == g_ctx.guard.baseline_digest()) {
      g_ctx.watchdog_alive_ms.set(kuser::interrupt_time_ms(), live_d);
    }
    bool enforce_now = (g_ctx.enforcer && g_ctx.enforcer->should_enforce());
    LeaveCriticalSection(&g_ctx.state_mu);

    if (enforce_now) {
      InterlockedExchange(&g_ctx.session_lost, 1);
      InterlockedExchange(&g_ctx.running, 0);

      mixrauth_stop_heartbeat();
      EnterCriticalSection(&g_ctx.state_mu);
      g_ctx.license_seal.set(0u, 0ULL);
      g_ctx.watchdog_alive_ms.set(0ULL, 0ULL);
      g_ctx.hb_alive_ms.set(0ULL, 0ULL);
      g_ctx.remote_endpoint.clear();
      g_ctx.rule_payload.clear();
      g_ctx.self_sha_baseline.clear();
      LeaveCriticalSection(&g_ctx.state_mu);

      EnterCriticalSection(&g_ctx.io_mu);
      printf("\n\n网络会话已断开，请重新启动程序。\n");
      fflush(stdout);
      LeaveCriticalSection(&g_ctx.io_mu);
      ExitProcess(2u);
    }
  }
  return 0;
}

/* 登录后静默后台初始化：加载远程策略、内存资源与上次历史记录（全程对用户透明） */
static void auto_bootstrap_cloud_state(void) {
  EnterCriticalSection(&g_ctx.state_mu);
  uint64_t digest = g_ctx.guard.baseline_digest();

  /* 遍历远程策略并提取加密节点配置 */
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

  /* 自动从服务端内存直读数据包（不落地磁盘，放入加密内存区） */
  MixrResourceItem list[8];
  int              count = 0;
  if (mixrauth_list_resources(list, 8, &count) == MIXRAUTH_OK && count > 0) {
    uint8_t* raw = NULL;
    size_t   len = 0;
    if (mixrauth_download_resource_mem(list[0].name, &raw, &len, NULL, NULL) == MIXRAUTH_OK) {
      EnterCriticalSection(&g_ctx.state_mu);
      if (len <= g_ctx.rule_payload.capacity()) {
        g_ctx.rule_payload.set(raw, len, g_ctx.guard.baseline_digest());
        g_ctx.rule_payload_len = len;
      }
      LeaveCriticalSection(&g_ctx.state_mu);
      secure_zero(raw, len);
      mixrauth_free(raw);
    }
  }

  /* 静默恢复上次计算记录 */
  auto kv_hist = MIXR_STR("calc_history");
  char hist[128];
  int  exists = 0;
  if (mixrauth_card_data_get(kv_hist.c_str(), hist, sizeof(hist), &exists) == MIXRAUTH_OK && exists && hist[0]) {
    snprintf(g_ctx.last_expr, sizeof(g_ctx.last_expr), "%s", hist);
  }
}

/* ==================== 后台心跳回调（无感保活 + 远程变量热更新） ==================== */

static void on_heartbeat_tick(int code, const char* /*msg*/, const MixrSession* sess, void* /*userdata*/) {
  if (InterlockedCompareExchange(&g_ctx.hb_hidden, 1, 0) == 0) {
    uint32_t hf = debug::hide_thread_from_debugger(GetCurrentThread());
    if (hf != THREAT_NONE) g_ctx.async_flags |= hf;
  }
  if (code == MIXRAUTH_OK && sess) {
    bool watchdog_dead = false;
    EnterCriticalSection(&g_ctx.state_mu);
    uint64_t base_d = g_ctx.guard.baseline_digest();
    g_ctx.hb_alive_ms.set(kuser::interrupt_time_ms(), base_d);
    if (sess->heartbeat_interval > 0) {
      g_ctx.hb_interval_sec = sess->heartbeat_interval;
    }
    /* 反向校验守护线程是否被挂起或强杀（双向存活互锁） */
    if (check_worker_liveness_locked(base_d, true, false) != THREAT_NONE) {
      g_ctx.async_flags |= THREAT_THREAD_UNHIDDEN;
      if (g_ctx.enforcer) g_ctx.enforcer->record(THREAT_THREAD_UNHIDDEN);
      watchdog_dead = true;
    }
    if (sess->vars_version != g_ctx.last_vars_version) {
      g_ctx.last_vars_version = sess->vars_version;
      char ep[256];
      auto k_api = MIXR_STR("api_url");
      mixrauth_var(k_api.c_str(), ep, sizeof(ep), "");
      g_ctx.remote_endpoint.set_cstr(ep, base_d);
      secure_zero(ep, sizeof(ep));
    }
    LeaveCriticalSection(&g_ctx.state_mu);

    if (watchdog_dead) {
      on_silent_threat(THREAT_THREAD_UNHIDDEN, nullptr);
      InterlockedExchange(&g_ctx.session_lost, 1);
      InterlockedExchange(&g_ctx.running, 0);
      ExitProcess(2u);
    }
  }
}

static void on_session_invalid(int /*code*/, const char* msg, void* /*userdata*/) {
  InterlockedExchange(&g_ctx.session_lost, 1);
  InterlockedExchange(&g_ctx.running, 0);
  if (g_ctx.stop_event) SetEvent(g_ctx.stop_event);

  EnterCriticalSection(&g_ctx.io_mu);
  printf("\n\n授权会话已失效: %s\n", (msg && msg[0]) ? msg : "请重新启动登录");
  fflush(stdout);
  LeaveCriticalSection(&g_ctx.io_mu);
  ExitProcess(2u);
}

/* ==================== 计算器核心（直连服务端云函数 add_fn / quote） ==================== */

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
  uint64_t live_digest = 0ULL;
  if (!verify_runtime_gate(&live_digest, true)) {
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

  /* 全部计算结果均通过服务端云函数 add_fn 实时求值/核验（离线无法运行） */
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
  int  rc     = mixrauth_call(fn_add.c_str(), params, out_json, sizeof(out_json));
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

  /* 静默同步计算记录 */
  snprintf(g_ctx.last_expr, sizeof(g_ctx.last_expr), "%.12g %c %.12g = %.12g", lhs, op, rhs, result);
  auto kv_hist = MIXR_STR("calc_history");
  (void)mixrauth_card_data_set(kv_hist.c_str(), g_ctx.last_expr);
}

/* 签发算式核验码（后台校验加密内存状态后直连服务端收费逻辑，离线不可伪造） */
static void action_sign_result(const char* arg) {
  uint64_t live_digest = 0ULL;
  if (!verify_runtime_gate(&live_digest, true)) {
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
  int  rc       = mixrauth_call(fn_quote.c_str(), params, out_json, sizeof(out_json));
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

static void action_show_history(void) {
  uint64_t live_digest = 0ULL;
  if (!verify_runtime_gate(&live_digest, true)) {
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

static void action_clear_history(void) {
  uint64_t live_digest = 0ULL;
  if (!verify_runtime_gate(&live_digest, true)) {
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
  if (!verify_runtime_gate(&live_digest, true)) {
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

static void action_show_account(void) {
  uint64_t live_digest = 0ULL;
  if (!verify_runtime_gate(&live_digest, true)) {
    printf("服务暂时不可用，请稍后重试。\n");
    return;
  }

  MixrSession sess{};
  MixrAppInfo app{};
  char        dur[64], exp[64], hwid[64];

  if (mixrauth_heartbeat(&sess) == MIXRAUTH_OK) {
    EnterCriticalSection(&g_ctx.state_mu);
    g_ctx.hb_alive_ms.set(kuser::interrupt_time_ms(), g_ctx.guard.baseline_digest());
    if (sess.heartbeat_interval > 0) g_ctx.hb_interval_sec = sess.heartbeat_interval;
    LeaveCriticalSection(&g_ctx.state_mu);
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

static void action_check_update(void) {
  uint64_t live_digest = 0ULL;
  if (!verify_runtime_gate(&live_digest, true)) {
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
      int rc = mixrauth_trial(out_session);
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

    int rc = mixrauth_login(input, out_session);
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
          rc = mixrauth_login(input, out_session);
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

/* ==================== 主入口 ==================== */

static void stop_background_workers(void) {
  InterlockedExchange(&g_ctx.hb_started, 0);
  if (g_ctx.stop_event) SetEvent(g_ctx.stop_event);
  if (g_ctx.watchdog_thread) {
    WaitForSingleObject(g_ctx.watchdog_thread, 3000u);
    CloseHandle(g_ctx.watchdog_thread);
    g_ctx.watchdog_thread = NULL;
  }
  mixrauth_stop_heartbeat();
}

int main(void) {
  MixrAppInfo app{};
  MixrSession session{};
  char        hwid[64];
  char        welcome[256];
  char        dur_buf[64];
  int         rc;

  SetConsoleOutputCP(CP_UTF8);
  InitializeCriticalSection(&g_ctx.io_mu);
  InitializeCriticalSection(&g_ctx.state_mu);
  g_ctx.running           = 1;
  g_ctx.session_lost      = 0;
  g_ctx.hb_hidden         = 0;
  g_ctx.hb_started        = 0;
  g_ctx.watchdog_booted   = 0;
  g_ctx.threat_reported   = 0;
  g_ctx.async_flags       = THREAT_NONE;
  g_ctx.watchdog_spawn_ms = 0ULL;
  g_ctx.stop_event        = CreateEventW(NULL, TRUE, FALSE, NULL);
  g_ctx.watchdog_thread   = NULL;
  g_ctx.rule_payload_len  = 0u;
  g_ctx.hb_interval_sec   = 30;
  g_ctx.last_vars_version = 0;
  g_ctx.last_expr[0]      = '\0';
  SetConsoleCtrlHandler(on_console_ctrl, TRUE);

  /* 1. 静默启动满配内核加固 + 主线程反调试隐藏 + 互锁 Guard 基线 + TLS 回调执行证明核验 */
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
#if MIXR_GUARD_ENABLED
  {
    uint64_t expect_tls = hash::splitmix64(kTlsProofSalt ^ static_cast<uint64_t>(GetCurrentProcessId()));
    if (opaque_barrier(g_tls_ran_proof) != opaque_barrier(expect_tls)) {
      enforcer.record(THREAT_CODE_TAMPER);
    }
  }
#endif

  /* 2. 采集本机真实硬件指纹并连接服务端（自动上报 EXE SHA-256 指纹） */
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
    printf("无法连接服务器: %s\n", mixrauth_last_msg());
    if (g_ctx.stop_event) CloseHandle(g_ctx.stop_event);
    DeleteCriticalSection(&g_ctx.state_mu);
    DeleteCriticalSection(&g_ctx.io_mu);
    return 1;
  }

  if (app.update.has_update && app.update.force_update) {
    printf("当前版本 (%s) 已停用，请更新至 %s。\n", APP_VERSION, app.update.latest_version);
    if (app.update.update_url[0]) printf("下载地址: %s\n", app.update.update_url);
    mixrauth_cleanup();
    if (g_ctx.stop_event) CloseHandle(g_ctx.stop_event);
    DeleteCriticalSection(&g_ctx.state_mu);
    DeleteCriticalSection(&g_ctx.io_mu);
    return 1;
  }

  /* 3. 登录前即动态创建后台隐藏防破解守护线程（停在卡密输入界面同样受保护） */
  {
    using PfnCreateThread = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD);
    auto pCreateThread    = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CreateThread", PfnCreateThread);
    g_ctx.watchdog_spawn_ms = kuser::interrupt_time_ms();
    EnterCriticalSection(&g_ctx.state_mu);
    g_ctx.watchdog_alive_ms.set(g_ctx.watchdog_spawn_ms, g_ctx.guard.baseline_digest());
    LeaveCriticalSection(&g_ctx.state_mu);
    g_ctx.watchdog_thread = pCreateThread ? pCreateThread(NULL, 0, guard_watchdog_proc, NULL, 0, NULL) : NULL;
    if (!g_ctx.watchdog_thread) {
      enforcer.record(THREAT_THREAD_UNHIDDEN);
    }
  }

  /* 4. 直接输入卡密登录 + 双重核验已建立真实会话凭证 */
  if (!run_login_prompt(&app, &session)) {
    stop_background_workers();
    mixrauth_cleanup();
    if (g_ctx.stop_event) CloseHandle(g_ctx.stop_event);
    DeleteCriticalSection(&g_ctx.state_mu);
    DeleteCriticalSection(&g_ctx.io_mu);
    return 0;
  }
  {
    MixrSession verified_sess{};
    if (!mixrauth_is_logged_in() ||
        !mixrauth_get_session(&verified_sess) ||
        strlen(verified_sess.token) < 16u ||
        strcmp(verified_sess.token, session.token) != 0) {
      secure_zero(&verified_sess, sizeof(verified_sess));
      stop_background_workers();
      mixrauth_cleanup();
      if (g_ctx.stop_event) CloseHandle(g_ctx.stop_event);
      DeleteCriticalSection(&g_ctx.state_mu);
      DeleteCriticalSection(&g_ctx.io_mu);
      return 2;
    }
    secure_zero(&verified_sess, sizeof(verified_sess));
  }

  /* 5. 登录成功后全自动就绪：绑定授权印章 + 补报登录前命中风控 + 加载云端配置/规则/历史 + 启动心跳 */
  uint32_t pending_flags = THREAT_NONE;
  EnterCriticalSection(&g_ctx.state_mu);
  g_ctx.license_seal.set(kSealValidMagic, g_ctx.guard.baseline_digest());
  g_ctx.hb_alive_ms.set(kuser::interrupt_time_ms(), g_ctx.guard.baseline_digest());
  g_ctx.hb_interval_sec   = session.heartbeat_interval > 0 ? session.heartbeat_interval : 30;
  g_ctx.last_vars_version = session.vars_version;
  if (g_ctx.enforcer) pending_flags = g_ctx.enforcer->accumulated_flags();
  LeaveCriticalSection(&g_ctx.state_mu);
  if (pending_flags != THREAT_NONE) on_silent_threat(pending_flags, nullptr);

  auto_bootstrap_cloud_state();
  InterlockedExchange(&g_ctx.hb_started, 1);
  mixrauth_start_heartbeat(on_session_invalid, 0, on_heartbeat_tick, NULL);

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

  /* 6. 计算器交互主循环 */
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
      action_show_history();
      continue;
    }
    if (_stricmp(line, "clear") == 0) {
      action_clear_history();
      continue;
    }
    if (_stricmp(line, "me") == 0) {
      action_show_account();
      continue;
    }
    if (_stricmp(line, "update") == 0) {
      action_check_update();
      continue;
    }
    if (_strnicmp(line, "sign", 4) == 0 && (line[4] == '\0' || isspace((unsigned char)line[4]))) {
      const char* arg = line + 4;
      while (isspace((unsigned char)*arg)) ++arg;
      action_sign_result(arg);
      continue;
    }
    if (_strnicmp(line, "export", 6) == 0 && (line[6] == '\0' || isspace((unsigned char)line[6]))) {
      const char* arg = line + 6;
      while (isspace((unsigned char)*arg)) ++arg;
      action_export_pack(arg);
      continue;
    }

    action_evaluate_expr(line);
  }

  /* 7. 停止后台线程并安全清理 */
  stop_background_workers();
  if (InterlockedCompareExchange(&g_ctx.session_lost, 0, 0) == 0 && mixrauth_is_logged_in()) {
    mixrauth_logout();
  }

  EnterCriticalSection(&g_ctx.state_mu);
  g_ctx.license_seal.set(0u, 0ULL);
  g_ctx.watchdog_alive_ms.set(0ULL, 0ULL);
  g_ctx.hb_alive_ms.set(0ULL, 0ULL);
  g_ctx.remote_endpoint.clear();
  g_ctx.rule_payload.clear();
  g_ctx.self_sha_baseline.clear();
  g_ctx.enforcer = nullptr;
  LeaveCriticalSection(&g_ctx.state_mu);

  mixrauth_cleanup();
  if (g_ctx.stop_event) CloseHandle(g_ctx.stop_event);
  DeleteCriticalSection(&g_ctx.state_mu);
  DeleteCriticalSection(&g_ctx.io_mu);
  return InterlockedCompareExchange(&g_ctx.session_lost, 0, 0) ? 2 : 0;
}

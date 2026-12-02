/**
 * MixrAuth 客户端 SDK + MixrGuard 独立防破解模块 满配实战控制台示例
 * - mixrauth.h / mixrauth.cpp：纯净授权验证 SDK（内置纯 C P-256 + SHA-256 验签，零反调依赖）；
 * - guard/mixrguard.hpp：独立零依赖防破解模块（8 大维度全开启，含内核双锁、线程隐藏、CoW 改页、
 *   WinHTTP 磁盘原件只读比对与 POLICY_PARANOID 强力环境扫描）。
 *
 * 只需修改顶部 4 行配置即可用 VS (vs/MixrAuth.sln) 或 CMake 编译运行，运行后在控制台输入卡密。
 * 注意：Debug 构建下 MixrGuard 默认自动退让（MIXR_GUARD_ENABLED=0）方便 F5 调试；
 *       Release 构建自动拉满全套防破解（演示模式 ban_card=0 仅留痕防误封测试卡，上线可改 1）。
 */
#include "mixrauth.h"
#include "guard/mixrguard.hpp"

#include <conio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>

/* 只需修改下面 4 行配置（在 Release 下经 MIXR_STR 编译期加密，不落入 .rdata 明文；卡密运行后由用户输入） */
#define DEMO_SERVER_URL "http://23.80.88.152"
#define DEMO_APP_ID     "demo"
#define DEMO_SIGN_PUB   "BHqK98Qr2jD+16wQ0EwnI69lc3dwrgVkCnsKPrsn8aobfVQJLq0lT4jDss9aOOxhjToWsgBaVf7ge7hKk7iYzaI="
#define DEMO_MY_HWID    "DEV-PC-0001" /* 替换为你自己采集的机器码 */

using namespace mixr::guard;

static constexpr uint32_t kDemoEnforceMask =
    THREAT_HARD_MASK | THREAT_MCP_PIPE | THREAT_INJECTED_MODULE | THREAT_TOOL_DRIVER | THREAT_TOOL_PROCESS;

static CRITICAL_SECTION  g_io_mu;
static volatile LONG     g_running           = 1;
static volatile LONG     g_invalidated       = 0;
static volatile LONG     g_beat_count        = 0;
static volatile LONG     g_hb_thread_hidden  = 0;
static volatile uint32_t g_early_tls_flags   = THREAT_NONE;
static volatile uint32_t g_async_guard_flags = THREAT_NONE;
static int               g_last_hb_interval  = 30;
static int64_t           g_last_vars_version = 0;

/* TLS Callback 启动抢跑探针：Release 下早于 main() 执行一次反调试扫描 */
static void on_early_tls_threat(uint32_t flags) noexcept {
  g_early_tls_flags |= flags;
}
MIXR_GUARD_REGISTER_TLS_CALLBACK(on_early_tls_threat)

static BOOL WINAPI on_console_ctrl(DWORD ctrl_type) {
  if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
    InterlockedExchange(&g_running, 0);
    return TRUE;
  }
  return FALSE;
}

static void get_now_clock(char buf[16]) {
  time_t    t = time(NULL);
  struct tm tm_buf;
  if (localtime_s(&tm_buf, &t) == 0) {
    snprintf(buf, 16, "%02d:%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
  } else {
    snprintf(buf, 16, "--:--:--");
  }
}

static void print_vars(void) {
  int  n = mixrauth_var_count();
  int  i;
  char k[128];
  char v[512];
  for (i = 0; i < n; ++i) {
    if (mixrauth_var_at(i, k, sizeof(k), v, sizeof(v))) {
      printf("  %-12s = %s\n", k, v);
    }
  }
}

/* 防破解命中回调：仅此处松耦合调用 mixrauth_report 上报风控日志 */
static void on_guard_first_threat(uint32_t flags, void* userdata) {
  char clock_str[16];
  char reason[128];
  (void)userdata;

  get_now_clock(clock_str);
  format_threat_reason(flags, reason, sizeof(reason));

  EnterCriticalSection(&g_io_mu);
  printf("\n[%s] [Guard] 捕获运行环境异常 (0x%08X): %s\n", clock_str, flags, reason[0] ? reason : "unknown");
  fflush(stdout);
  LeaveCriticalSection(&g_io_mu);

  if (mixrauth_is_logged_in()) {
    /* 演示模式 ban_card=0 仅留痕，方便用 IDA/CE/Frida/MCP 实测而不误封自己的测试卡；生产发布可将硬实锤改传 1 自动封卡 */
    mixrauth_report(has_hard_threat(flags) ? "report" : "warn", reason[0] ? reason : "guard_alert", "demo_guard", 0);
  }
}

/* 示例受保护核心业务函数：同时校验调用者来源与密钥派生耦合的授权状态 */
MIXR_GUARD_NOINLINE static int run_protected_business(
    const ProtectedValue<int>& licensed_state,
    uint64_t                   live_digest,
    uint32_t*                  out_caller_flag) {
  uint32_t caller_flag = MIXR_VERIFY_CALLER_LEGIT();
  if (out_caller_flag) *out_caller_flag = caller_flag;
  if (caller_flag != THREAT_NONE) return -1;

  bool ok   = false;
  int  tier = licensed_state.get_with_integrity(live_digest, &ok);
  if (!MIXR_OPAQUE_TRUE(ok) || !MIXR_OPAQUE_EQ(tier, 1)) {
    return -2;
  }
  return 0;
}

/* 针对 SDK 关键入口、业务函数与 WinHTTP 网络层的补充防 Hook / CoW 改页核验 */
static uint32_t run_extra_hook_and_cow_checks(void) noexcept {
#if !MIXR_GUARD_ENABLED
  return THREAT_NONE;
#else
  uint32_t flags = THREAT_NONE;

  /* 1. 检查 mixrauth 核心导出入口与受保护业务函数头部是否被下 0xCC 或 Inline Hook */
  const void* p_login = reinterpret_cast<const void*>(&mixrauth_login);
  const void* p_hb    = reinterpret_cast<const void*>(&mixrauth_heartbeat);
  const void* p_biz   = reinterpret_cast<const void*>(&run_protected_business);
  flags |= hook::check_function_prologue(p_login);
  flags |= hook::check_function_prologue(p_hb);
  flags |= hook::check_function_prologue(p_biz);

  /* 2. QueryWorkingSetEx 写时复制（CoW）物理页核验：即便改完字节再还原也能捕获写页痕迹 */
  bool checked = false;
  if (hook::is_page_cow_modified(p_login, &checked) && checked) flags |= THREAT_CODE_TAMPER;
  if (hook::is_page_cow_modified(p_biz, &checked) && checked) flags |= THREAT_CODE_TAMPER;

  /* 3. WinHTTP 三大核心网络 API 磁盘原件只读比对（防网络层 Hook 劫持响应） */
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpConnect");
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpSendRequest");
  flags |= MIXR_VERIFY_SYS_API_CLEAN(L"winhttp.dll", "WinHttpReadData");

  /* 4. 合并后台心跳线程上报的隐藏核验异常 */
  flags |= g_async_guard_flags;
  return flags;
#endif
}

static void print_heartbeat(int code, const char* msg, const MixrSession* sess) {
  char clock_str[16];
  char rem_str[64];

  get_now_clock(clock_str);
  EnterCriticalSection(&g_io_mu);
  if (code == MIXRAUTH_OK && sess) {
    LONG n = InterlockedIncrement(&g_beat_count);
    printf("[%s] 心跳 #%ld | 间隔 %ds | 剩余 %s",
           clock_str,
           (long)n,
           sess->heartbeat_interval,
           mixrauth_format_duration(sess->remaining_seconds, rem_str, sizeof(rem_str)));
    if (sess->has_points) {
      printf(" | 点数 %lld", (long long)sess->points);
    }
    printf(" | 变量 v%lld\n", (long long)sess->vars_version);

    if (sess->heartbeat_interval != g_last_hb_interval) {
      printf("[%s] 心跳间隔已更新: %ds -> %ds\n", clock_str, g_last_hb_interval, sess->heartbeat_interval);
      g_last_hb_interval = sess->heartbeat_interval;
    }
    if (sess->vars_version != g_last_vars_version) {
      printf("[%s] 远程变量已更新 (v%lld -> v%lld):\n",
             clock_str,
             (long long)g_last_vars_version,
             (long long)sess->vars_version);
      g_last_vars_version = sess->vars_version;
      print_vars();
    }
  } else if (code == MIXRAUTH_ERR_NETWORK || code == MIXRAUTH_RATE_LIMIT) {
    printf("[%s] 心跳暂时异常: %s\n", clock_str, msg);
  }
  LeaveCriticalSection(&g_io_mu);
}

static void on_heartbeat_tick(int code, const char* msg, const MixrSession* sess, void* userdata) {
  (void)userdata;
  /* 首次收到心跳回调时，将后台心跳线程本身也对调试器隐藏并反向核验 */
  if (InterlockedCompareExchange(&g_hb_thread_hidden, 1, 0) == 0) {
    uint32_t hf = debug::hide_thread_from_debugger(GetCurrentThread());
    if (hf != THREAT_NONE) {
      g_async_guard_flags |= hf;
    }
  }
  print_heartbeat(code, msg, sess);
}

static void on_session_invalid(int code, const char* msg, void* userdata) {
  char clock_str[16];
  (void)userdata;
  get_now_clock(clock_str);
  EnterCriticalSection(&g_io_mu);
  printf("\n[%s] 会话失效 (%d): %s\n", clock_str, code, msg);
  LeaveCriticalSection(&g_io_mu);
  InterlockedExchange(&g_invalidated, 1);
  InterlockedExchange(&g_running, 0);
}

int main(void) {
  MixrAppInfo      info;
  MixrCardInfo     card;
  MixrSession      session;
  MixrResourceItem resources[16];
  int              res_count = 0;
  int              rc;
  int              i;
  char             buf1[256];
  char             buf2[256];

  SetConsoleOutputCP(CP_UTF8);
  InitializeCriticalSection(&g_io_mu);
  SetConsoleCtrlHandler(on_console_ctrl, TRUE);

  /* 0. MixrGuard 满配启动加固：内核全缓解（含禁 RWX 动态代码 + 仅微软签名 DLL）+ 进程 DACL + 主线程隐藏 */
  HardenOptions hopts{};
  hopts.prohibit_dynamic_code = true;
  hopts.microsoft_signed_only = true;
  HardenReport hrep           = harden_process(hopts);

  bool     main_thread_hidden = false;
  uint32_t hide_flag          = debug::hide_thread_from_debugger(GetCurrentThread(), &main_thread_hidden);

  InterlockedGuard guard;
  guard.init();
  DelayedEnforcer enforcer(3000ULL, 8000ULL, kDemoEnforceMask, on_guard_first_threat, nullptr);

  printf("[MixrGuard] 防护=%s | 策略=PARANOID | 内核缓解=%s | 禁RWX=%s | 仅微软签名=%s | DACL=%s | 线程隐藏=%s\n",
         MIXR_GUARD_ENABLED ? "满配(Release)" : "已退让(Debug)",
         hrep.image_load_policy_applied ? "OK" : "跳过",
         hrep.dynamic_code_prohibited ? "OK" : "跳过",
         hrep.ms_signed_only_applied ? "OK" : "跳过",
         hrep.dacl_restricted ? "OK" : "跳过",
         main_thread_hidden ? "OK" : "跳过");
  printf("[MixrGuard] .text代码基线=0x%016llX\n", (unsigned long long)guard.baseline_digest());
  if (g_early_tls_flags != THREAT_NONE) enforcer.record(g_early_tls_flags);
  if (hide_flag != THREAT_NONE) enforcer.record(hide_flag);

  /* 1. 初始化（配置串经 MIXR_STR 编译期加密，离开作用域自动擦除栈缓冲） */
  {
    auto url  = MIXR_STR(DEMO_SERVER_URL);
    auto app  = MIXR_STR(DEMO_APP_ID);
    auto pub  = MIXR_STR(DEMO_SIGN_PUB);
    auto hwid = MIXR_STR(DEMO_MY_HWID);
    rc        = mixrauth_init(url.c_str(), app.c_str(), pub.c_str(), "1.0.0", hwid.c_str(), &info);
  }
  if (!MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK)) {
    printf("初始化失败 (%d): %s\n", rc, mixrauth_last_msg());
    DeleteCriticalSection(&g_io_mu);
    return 1;
  }
  printf("%s\n", mixrauth_last_msg());
  printf("  应用: %s (%s)\n", info.app_name, info.app_id);
  printf("  策略: 状态=%s | 心跳=%ds | 解绑扣时=%.1fh | 版本=%s | 指纹校验=%s\n",
         info.status,
         info.heartbeat_interval,
         info.unbind_deduct_hours,
         info.update.latest_version,
         info.integrity_mode);
  if (mixrauth_self_sha256(buf1)) {
    printf("  本机 EXE SHA-256: %s\n", buf1);
  }
  for (i = 0; i < info.announcement_count; ++i) {
    printf("  公告: %s\n", info.announcements[i].title);
  }
  printf("\n");

  /* 2. 由用户交互式输入卡密并查卡 + 登录（登录失败可重试，用完立即擦除栈上明文） */
  ProtectedValue<int> licensed_state(0, guard.baseline_digest());
  for (;;) {
    char   card_input[128];
    char*  card_ptr = card_input;
    size_t klen;

    printf("请输入卡密 (直接回车退出): ");
    fflush(stdout);
    if (!fgets(card_input, (int)sizeof(card_input), stdin)) {
      mixrauth_cleanup();
      DeleteCriticalSection(&g_io_mu);
      return 0;
    }
    klen = strlen(card_input);
    while (klen > 0 && (card_input[klen - 1] == '\r' || card_input[klen - 1] == '\n' ||
                        card_input[klen - 1] == ' ' || card_input[klen - 1] == '\t')) {
      card_input[--klen] = '\0';
    }
    while (*card_ptr == ' ' || *card_ptr == '\t') {
      ++card_ptr;
    }
    if (card_ptr[0] == '\0') {
      secure_zero(card_input, sizeof(card_input));
      mixrauth_cleanup();
      DeleteCriticalSection(&g_io_mu);
      return 0;
    }

    if (mixrauth_query(card_ptr, &card) == MIXRAUTH_OK) {
      printf("\n查卡成功\n");
      printf("  卡种: %s | 状态: %s | 剩余: %s\n",
             card.card_type,
             card.status,
             mixrauth_format_duration(card.remaining_seconds, buf1, sizeof(buf1)));
      printf("  解绑: 免费剩余 %d 次 | 下次预计扣时 %.1fh\n\n",
             card.free_unbinds_left,
             card.next_unbind_deduct_hours);
    } else {
      printf("\n查卡失败 (%d): %s\n\n", mixrauth_last_code(), mixrauth_last_msg());
    }

    rc = mixrauth_login(card_ptr, &session);
    secure_zero(card_input, sizeof(card_input));
    if (MIXR_OPAQUE_EQ(rc, MIXRAUTH_OK)) {
      break;
    }
    printf("登录失败 (%d): %s\n\n", rc, mixrauth_last_msg());
  }
  licensed_state.set(1, guard.baseline_digest());

  printf("%s\n", mixrauth_last_msg());
  printf("  卡种: %s | 剩余: %s",
         session.card_type,
         mixrauth_format_duration(session.remaining_seconds, buf1, sizeof(buf1)));
  if (session.has_points) {
    printf(" | 点数: %lld", (long long)session.points);
  }
  printf("\n");
  printf("  到期: %s\n\n", mixrauth_format_time(session.expire_at, buf2, sizeof(buf2)));

  /* 3b. 执行满配强力档防破解体检（POLICY_PARANOID + CoW + WinHTTP 原件比对 + 密钥耦合业务校验） */
  {
    uint32_t gflags      = THREAT_NONE;
    uint64_t live_digest = guard.pulse(POLICY_PARANOID, &gflags, kDemoEnforceMask);
    uint32_t extra_flags = run_extra_hook_and_cow_checks();
    if ((extra_flags & kDemoEnforceMask) != 0u) {
      live_digest ^= hash::splitmix64(extra_flags);
    }
    enforcer.record(gflags | extra_flags);
    uint32_t caller_flag = THREAT_NONE;
    int      biz_rc      = run_protected_business(licensed_state, live_digest, &caller_flag);
    enforcer.record(caller_flag);
    uint32_t all_flags = gflags | extra_flags | caller_flag;
    format_threat_reason(all_flags, buf1, sizeof(buf1));
    printf("防破解体检(PARANOID): 状态=%s (flags=0x%08X%s%s) | 密钥耦合业务校验=%s\n\n",
           all_flags == THREAT_NONE ? "健康" : "异常",
           all_flags,
           buf1[0] ? ", " : "",
           buf1,
           biz_rc == 0 ? "通过" : "已静默阻断");
  }

  /* 4. 远程变量 */
  printf("远程变量\n");
  print_vars();
  printf("\n");

  /* 5. 云函数 / 云数据 / 资源（调用名与键名同样用 MIXR_STR 编译期加密） */
  printf("云端能力\n");
  {
    auto fn_add = MIXR_STR("add_fn");
    auto p_add  = MIXR_STR("{\"a\":18,\"b\":24}");
    if (mixrauth_call(fn_add.c_str(), p_add.c_str(), buf1, sizeof(buf1)) == MIXRAUTH_OK) {
      printf("  add_fn  : %s\n", buf1);
    }
    auto fn_q = MIXR_STR("quote");
    auto p_q  = MIXR_STR("{\"symbol\":\"MIXRAUTH\"}");
    if (mixrauth_call(fn_q.c_str(), p_q.c_str(), buf1, sizeof(buf1)) == MIXRAUTH_OK) {
      MixrSession cur;
      mixrauth_get_session(&cur);
      printf("  quote   : %s\n", buf1);
      printf("  剩余点数: %lld\n", (long long)cur.points);
    }
    auto kv_k = MIXR_STR("last_preset");
    auto kv_v = MIXR_STR("fast_mode");
    if (mixrauth_card_data_set(kv_k.c_str(), kv_v.c_str()) == MIXRAUTH_OK) {
      int exists = 0;
      if (mixrauth_card_data_get(kv_k.c_str(), buf1, sizeof(buf1), &exists) == MIXRAUTH_OK && exists) {
        printf("  云数据  : last_preset = %s\n", buf1);
      }
    }
  }
  if (mixrauth_list_resources(resources, 16, &res_count) == MIXRAUTH_OK && res_count > 0) {
    uint8_t* bytes = NULL;
    size_t   len   = 0;
    if (mixrauth_download_resource_mem(resources[0].name, &bytes, &len, NULL, NULL) == MIXRAUTH_OK) {
      printf("  资源    : %s (%zu bytes)\n", resources[0].name, len);
      mixrauth_free(bytes);
    }
  }
  printf("\n");

  /* 6. 心跳保活 + 周期强力静默巡检 */
  g_last_hb_interval  = session.heartbeat_interval;
  g_last_vars_version = session.vars_version;
  printf("在线保活中 (心跳 %ds | 按键: h=心跳  v=变量  g=满配防破解体检  q=退出)\n\n", session.heartbeat_interval);
  fflush(stdout);

  mixrauth_start_heartbeat(on_session_invalid, 0, on_heartbeat_tick, NULL);

  uint64_t last_guard_ms = kuser::interrupt_time_ms();
  while (InterlockedCompareExchange(&g_running, 0, 0) != 0) {
    /* 每 5 秒静默执行一次满配巡检，健康时轮换授权态内存掩码；延迟窗口到期后自动断开退出 */
    uint64_t now_ms = kuser::interrupt_time_ms();
    if (now_ms - last_guard_ms >= 5000ULL) {
      last_guard_ms        = now_ms;
      uint32_t pf          = THREAT_NONE;
      uint64_t live_digest = guard.pulse(POLICY_PARANOID, &pf, kDemoEnforceMask);
      uint32_t ef          = run_extra_hook_and_cow_checks();
      uint32_t total       = pf | ef;
      enforcer.record(total);
      if (total == THREAT_NONE) {
        licensed_state.rotate(live_digest);
      }
    }
    if (enforcer.should_enforce()) {
      char clock_str[16];
      char reason[128];
      get_now_clock(clock_str);
      format_threat_reason(enforcer.accumulated_flags(), reason, sizeof(reason));
      EnterCriticalSection(&g_io_mu);
      printf("\n[%s] [Guard] 延迟处置生效，终止受保护会话 (%s)\n", clock_str, reason[0] ? reason : "tamper");
      LeaveCriticalSection(&g_io_mu);
      InterlockedExchange(&g_invalidated, 1);
      InterlockedExchange(&g_running, 0);
      break;
    }

    if (_kbhit()) {
      int ch = _getch();
      if (ch == 'q' || ch == 'Q' || ch == 27) {
        InterlockedExchange(&g_running, 0);
        break;
      } else if (ch == 'h' || ch == 'H') {
        MixrSession hb;
        int         hrc = mixrauth_heartbeat(&hb);
        if (hrc == MIXRAUTH_OK || hrc == MIXRAUTH_ERR_NETWORK || hrc == MIXRAUTH_RATE_LIMIT) {
          print_heartbeat(hrc, mixrauth_last_msg(), hrc == MIXRAUTH_OK ? &hb : NULL);
        } else {
          on_session_invalid(hrc, mixrauth_last_msg(), NULL);
          break;
        }
      } else if (ch == 'v' || ch == 'V') {
        MixrSession cur;
        mixrauth_get_session(&cur);
        EnterCriticalSection(&g_io_mu);
        printf("\n远程变量 (v%lld)\n", (long long)cur.vars_version);
        print_vars();
        printf("\n");
        LeaveCriticalSection(&g_io_mu);
      } else if (ch == 'g' || ch == 'G') {
        char     clock_str[16];
        char     reason[128];
        uint32_t pf          = THREAT_NONE;
        uint64_t live_digest = guard.pulse(POLICY_PARANOID, &pf, kDemoEnforceMask);
        uint32_t ef          = run_extra_hook_and_cow_checks();
        if ((ef & kDemoEnforceMask) != 0u) {
          live_digest ^= hash::splitmix64(ef);
        }
        uint32_t cf     = THREAT_NONE;
        int      biz_rc = run_protected_business(licensed_state, live_digest, &cf);
        uint32_t total  = pf | ef | cf;
        enforcer.record(total);
        get_now_clock(clock_str);
        format_threat_reason(total, reason, sizeof(reason));
        EnterCriticalSection(&g_io_mu);
        printf("\n[%s] [Guard] 满配体检(PARANOID): %s (flags=0x%08X%s%s) | 业务校验=%s | 延迟处置=%s\n\n",
               clock_str,
               total == THREAT_NONE ? "健康" : "发现异常",
               total,
               reason[0] ? ", " : "",
               reason,
               biz_rc == 0 ? "通过" : "已静默阻断",
               enforcer.is_armed() ? "已装填" : "未触发");
        LeaveCriticalSection(&g_io_mu);
      }
    }
    Sleep(150);
  }

  mixrauth_stop_heartbeat();
  if (!InterlockedCompareExchange(&g_invalidated, 0, 0) && mixrauth_is_logged_in()) {
    mixrauth_logout();
    printf("\n%s\n", mixrauth_last_msg());
  }

  mixrauth_cleanup();
  DeleteCriticalSection(&g_io_mu);
  return InterlockedCompareExchange(&g_invalidated, 0, 0) ? 2 : 0;
}

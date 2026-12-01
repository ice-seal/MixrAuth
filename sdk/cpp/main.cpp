/**
 * MixrAuth 客户端 SDK 控制台示例（C 风格写法）
 * 修改顶部 5 行配置后直接编译运行。
 */
#include "mixrauth.h"

#include <conio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>

/* 只需修改下面 5 行配置 */
static const char* kServerUrl = "http://23.80.88.152";
static const char* kAppId     = "demo";
static const char* kSignPub   = "BHqK98Qr2jD+16wQ0EwnI69lc3dwrgVkCnsKPrsn8aobfVQJLq0lT4jDss9aOOxhjToWsgBaVf7ge7hKk7iYzaI=";
static const char* kCardKey   = "DEMO-GQ6T-T2SR-BWDZ-3EGQ";
static const char* kMyHwid    = "DEV-PC-0001"; /* 替换为你自己采集的机器码 */

static CRITICAL_SECTION g_io_mu;
static volatile LONG    g_running = 1;
static volatile LONG    g_invalidated = 0;
static volatile LONG    g_beat_count = 0;
static int              g_last_hb_interval = 30;
static int64_t          g_last_vars_version = 0;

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
  const char*      dbg;

  SetConsoleOutputCP(CP_UTF8);
  InitializeCriticalSection(&g_io_mu);
  SetConsoleCtrlHandler(on_console_ctrl, TRUE);

  /* 1. 初始化（SDK 会自动计算并在登录/试用时上报当前 EXE 的 SHA-256 指纹） */
  rc = mixrauth_init(kServerUrl, kAppId, kSignPub, "1.0.0", kMyHwid, &info);
  if (rc != MIXRAUTH_OK) {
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

  /* 2. 查卡 */
  if (mixrauth_query(kCardKey, &card) == MIXRAUTH_OK) {
    printf("查卡成功\n");
    printf("  卡种: %s | 状态: %s | 剩余: %s\n",
           card.card_type,
           card.status,
           mixrauth_format_duration(card.remaining_seconds, buf1, sizeof(buf1)));
    printf("  解绑: 免费剩余 %d 次 | 下次预计扣时 %.1fh\n\n",
           card.free_unbinds_left,
           card.next_unbind_deduct_hours);
  } else {
    printf("查卡失败 (%d): %s\n\n", mixrauth_last_code(), mixrauth_last_msg());
  }

  /* 3. 登录 */
  rc = mixrauth_login(kCardKey, &session);
  if (rc != MIXRAUTH_OK) {
    printf("登录失败 (%d): %s\n", rc, mixrauth_last_msg());
    DeleteCriticalSection(&g_io_mu);
    return 1;
  }
  printf("%s\n", mixrauth_last_msg());
  printf("  卡种: %s | 剩余: %s",
         session.card_type,
         mixrauth_format_duration(session.remaining_seconds, buf1, sizeof(buf1)));
  if (session.has_points) {
    printf(" | 点数: %lld", (long long)session.points);
  }
  printf("\n");
  printf("  到期: %s\n\n", mixrauth_format_time(session.expire_at, buf2, sizeof(buf2)));

  /* 4. 远程变量 */
  printf("远程变量\n");
  print_vars();
  printf("\n");

  /* 5. 云函数 / 云数据 / 资源 */
  printf("云端能力\n");
  if (mixrauth_call("add_fn", "{\"a\":18,\"b\":24}", buf1, sizeof(buf1)) == MIXRAUTH_OK) {
    printf("  add_fn  : %s\n", buf1);
  }
  if (mixrauth_call("quote", "{\"symbol\":\"MIXRAUTH\"}", buf1, sizeof(buf1)) == MIXRAUTH_OK) {
    MixrSession cur;
    mixrauth_get_session(&cur);
    printf("  quote   : %s\n", buf1);
    printf("  剩余点数: %lld\n", (long long)cur.points);
  }
  if (mixrauth_card_data_set("last_preset", "fast_mode") == MIXRAUTH_OK) {
    int exists = 0;
    if (mixrauth_card_data_get("last_preset", buf1, sizeof(buf1), &exists) == MIXRAUTH_OK && exists) {
      printf("  云数据  : last_preset = %s\n", buf1);
    }
  }
  if (mixrauth_list_resources(resources, 16, &res_count) == MIXRAUTH_OK && res_count > 0) {
    uint8_t* bytes = NULL;
    size_t   len = 0;
    if (mixrauth_download_resource_mem(resources[0].name, &bytes, &len, NULL, NULL) == MIXRAUTH_OK) {
      printf("  资源    : %s (%zu bytes)\n", resources[0].name, len);
      mixrauth_free(bytes);
    }
  }

  dbg = mixrauth_guard_check();
  if (dbg != NULL) {
    printf("  风控    : %s\n", dbg);
    mixrauth_report("warn", dbg, "demo", 0);
  }
  printf("\n");

  /* 6. 心跳保活 */
  g_last_hb_interval = session.heartbeat_interval;
  g_last_vars_version = session.vars_version;
  printf("在线保活中 (心跳 %ds | 按键: h=心跳  v=变量  q=退出)\n\n", session.heartbeat_interval);

  mixrauth_start_heartbeat(on_session_invalid, 0, on_heartbeat_tick, NULL);

  while (InterlockedCompareExchange(&g_running, 0, 0) != 0) {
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

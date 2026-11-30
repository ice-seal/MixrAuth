/**
 * MixrAuth 客户端 SDK 控制台示例（纯 C 风格写法，单文件全功能演示）
 *
 * 使用方法：
 *   1. 安装好服务端后，把下方配置改成后台「应用管理 -> SDK 与公钥」对应的地址、应用标识、公钥和卡密；
 *   2. 机器码 kMyHwid 由开发者按自己项目的硬件策略自行获取后传入（SDK 不做任何隐式硬件采集）；
 *   3. 编译运行即可依次体验全部接口，并保持在线进入心跳保活循环，方便测试踢下线、封禁、冻结及热更新。
 */
#include "mixrauth.h"

#include <conio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>

/* ==================== 只需修改下面 5 行配置 ==================== */
static const char* kServerUrl = "http://23.80.88.152";
static const char* kAppId     = "demo";
static const char* kSignPub   = "BHqK98Qr2jD+16wQ0EwnI69lc3dwrgVkCnsKPrsn8aobfVQJLq0lT4jDss9aOOxhjToWsgBaVf7ge7hKk7iYzaI=";
static const char* kCardKey   = "DEMO-GQ6T-T2SR-BWDZ-3EGQ";
static const char* kMyHwid    = "DEV-PC-0001"; /* 请替换为你自己采集的机器码（如主板/硬盘/CPU 序列号哈希） */
/* ============================================================== */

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

static void print_title(const char* name) {
  printf("\n========== %s ==========\n", name);
}

static void print_all_vars(void) {
  int  n = mixrauth_var_count();
  int  i;
  char k[128];
  char v[512];
  if (n <= 0) {
    printf("      (空)\n");
    return;
  }
  for (i = 0; i < n; ++i) {
    if (mixrauth_var_at(i, k, sizeof(k), v, sizeof(v))) {
      printf("      %s = %s\n", k, v);
    }
  }
}

static void print_heartbeat_result(int code, const char* msg, const MixrSession* sess, const char* tag) {
  char clock_str[16];
  char rem_str[64];
  char srv_time[64];

  get_now_clock(clock_str);
  EnterCriticalSection(&g_io_mu);
  if (code == MIXRAUTH_OK && sess) {
    LONG n = InterlockedIncrement(&g_beat_count);
    printf("[%s] %s #%ld %s | 间隔=%ds | 剩余=%s",
           clock_str,
           tag,
           (long)n,
           msg,
           sess->heartbeat_interval,
           mixrauth_format_duration(sess->remaining_seconds, rem_str, sizeof(rem_str)));
    if (sess->has_points) {
      printf(" | 剩余点数=%lld", (long long)sess->points);
    }
    printf(" | 变量版本=%lld | 服务端时间=%s\n",
           (long long)sess->vars_version,
           mixrauth_format_time(sess->server_time, srv_time, sizeof(srv_time)));

    if (sess->heartbeat_interval != g_last_hb_interval) {
      printf("  -> 检测到服务端心跳间隔变更（%ds -> %ds），下一跳起自动生效\n",
             g_last_hb_interval,
             sess->heartbeat_interval);
      g_last_hb_interval = sess->heartbeat_interval;
    }
    if (sess->vars_version != g_last_vars_version) {
      printf("  -> 检测到远程变量热更新（v%lld -> v%lld）：\n",
             (long long)g_last_vars_version,
             (long long)sess->vars_version);
      g_last_vars_version = sess->vars_version;
      print_all_vars();
    }
  } else if (code == MIXRAUTH_ERR_NETWORK) {
    printf("[%s] %s 网络波动（将在下个周期重试）: %s\n", clock_str, tag, msg);
  }
  LeaveCriticalSection(&g_io_mu);
}

static void on_heartbeat_tick(int code, const char* msg, const MixrSession* sess, void* userdata) {
  (void)userdata;
  print_heartbeat_result(code, msg, sess, "定时心跳");
}

static void on_session_invalid(int code, const char* msg, void* userdata) {
  char clock_str[16];
  (void)userdata;
  get_now_clock(clock_str);
  EnterCriticalSection(&g_io_mu);
  printf("\n[%s] 会话已失效 [%d]: %s\n", clock_str, code, msg);
  printf("心跳保活自动停止，客户端退出。\n");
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

  /* 1. 初始化 SDK：传入地址、应用标识、公钥、版本号与开发者自己的机器码，一次拉齐该应用公共配置 */
  print_title("1. 初始化应用配置（心跳间隔 / 解绑扣时 / 试用 / 更新 / 公告）");
  rc = mixrauth_init(kServerUrl, kAppId, kSignPub, "1.0.0", kMyHwid, &info);
  if (rc != MIXRAUTH_OK) {
    printf("初始化失败 [%d]: %s\n", rc, mixrauth_last_msg());
    DeleteCriticalSection(&g_io_mu);
    return 1;
  }
  printf("%s | 传入机器码 (HWID): %s\n", mixrauth_last_msg(), kMyHwid);
  printf("品牌 / 应用: %s / %s (%s) | 状态: %s%s\n",
         info.brand_name,
         info.app_name,
         info.app_id,
         info.status,
         info.frozen ? " [已冻结]" : "");
  if (strcmp(info.status, "maintenance") == 0 && info.maintenance_msg[0]) {
    printf("维护提示: %s\n", info.maintenance_msg);
  }
  printf("心跳间隔: %ds | 最大解绑: %s | 解绑扣时: %.1f 小时 | 免费试用: %s\n",
         info.heartbeat_interval,
         info.max_unbinds < 0 ? "不限" : (snprintf(buf1, sizeof(buf1), "%d", info.max_unbinds), buf1),
         info.unbind_deduct_hours,
         info.trial_enabled ? (snprintf(buf2, sizeof(buf2), "%lldh", (long long)(info.trial_seconds / 3600)), buf2) : "关闭");
  printf("最新版本: %s | 需要更新: %s | 有效公告: %d 条\n",
         info.update.latest_version,
         info.update.has_update ? "是" : "否",
         info.announcement_count);
  for (i = 0; i < info.announcement_count; ++i) {
    printf("  - [%s] %s\n", info.announcements[i].type, info.announcements[i].title);
  }

  /* 2. 查卡：登录/解绑前可先知道状态、剩余时间、免费解绑次数及下次解绑扣时 */
  print_title("2. 查询卡密状态与解绑扣时规则");
  if (mixrauth_query(kCardKey, &card) == MIXRAUTH_OK) {
    printf("卡种: %s | 状态: %s | 剩余: %s | 剩余点数: %s\n",
           card.card_type,
           card.status,
           mixrauth_format_duration(card.remaining_seconds, buf1, sizeof(buf1)),
           card.has_points ? (snprintf(buf2, sizeof(buf2), "%lld", (long long)card.points), buf2) : "非点卡");
    printf("已解绑 %d/%d | 本周期免费解绑剩余: %d | 下次解绑预计扣时: %.1f 小时\n",
           card.unbind_count,
           card.max_unbinds,
           card.free_unbinds_left,
           card.next_unbind_deduct_hours);
  } else {
    printf("查卡失败 [%d]: %s\n", mixrauth_last_code(), mixrauth_last_msg());
  }

  /* 3. 卡密登录（自动绑定传入的机器码并拉取远程变量） */
  print_title("3. 卡密登录 & 远程变量");
  rc = mixrauth_login(kCardKey, &session);
  if (rc != MIXRAUTH_OK) {
    printf("登录失败 [%d]: %s\n", rc, mixrauth_last_msg());
    DeleteCriticalSection(&g_io_mu);
    return 1;
  }
  printf("%s！卡种=%s | 剩余=%s | 到期=%s | 心跳间隔=%ds\n",
         mixrauth_last_msg(),
         session.card_type,
         mixrauth_format_duration(session.remaining_seconds, buf1, sizeof(buf1)),
         mixrauth_format_time(session.expire_at, buf2, sizeof(buf2)),
         session.heartbeat_interval);
  printf("远程变量 hello = %s\n", mixrauth_var("hello", buf1, sizeof(buf1), "(未配置)"));
  printf("远程变量 api_url = %s\n", mixrauth_var("api_url", buf1, sizeof(buf1), "(未配置)"));

  /* 4. 调用服务端云函数（核心逻辑放服务端，防止本地逆向） */
  print_title("4. 调用云函数（免费 add_fn & 扣点 quote）");
  if (mixrauth_call("add_fn", "{\"a\":18,\"b\":24}", buf1, sizeof(buf1)) == MIXRAUTH_OK) {
    printf("add_fn(18, 24) => %s\n", buf1);
  } else {
    printf("add_fn 失败 [%d]: %s\n", mixrauth_last_code(), mixrauth_last_msg());
  }
  if (mixrauth_call("quote", "{\"symbol\":\"MIXRAUTH\"}", buf1, sizeof(buf1)) == MIXRAUTH_OK) {
    MixrSession cur;
    mixrauth_get_session(&cur);
    printf("quote => %s | 剩余点数=%lld\n", buf1, (long long)cur.points);
  } else {
    printf("quote 失败 [%d]: %s\n", mixrauth_last_code(), mixrauth_last_msg());
  }

  /* 5. 卡密云端 KV 存取（跨设备保存用户配置） */
  print_title("5. 卡密云端数据 KV");
  if (mixrauth_card_data_set("last_preset", "fast_mode") == MIXRAUTH_OK) {
    if (mixrauth_card_data_get("last_preset", buf1, sizeof(buf1)) == MIXRAUTH_OK) {
      printf("读取云端配置 last_preset = %s\n", buf1);
    }
  }

  /* 6. 资源文件直读内存（自动校验 MD5，不落地磁盘） */
  print_title("6. 资源文件内存加载");
  if (mixrauth_list_resources(resources, 16, &res_count) == MIXRAUTH_OK) {
    printf("可下载资源数: %d\n", res_count);
    if (res_count > 0) {
      uint8_t* bytes = NULL;
      size_t   len = 0;
      if (mixrauth_download_resource_mem(resources[0].name, &bytes, &len, NULL, NULL) == MIXRAUTH_OK) {
        printf("内存加载 [%s] %s，字节数=%zu (MD5 已校验)\n", resources[0].name, mixrauth_last_msg(), len);
        mixrauth_free(bytes);
      } else {
        printf("资源加载失败 [%d]: %s\n", mixrauth_last_code(), mixrauth_last_msg());
      }
    }
  }

  /* 7. 环境安全检测 */
  print_title("7. 环境安全检测");
  dbg = mixrauth_guard_check();
  if (dbg != NULL) {
    printf("检测到调试器 (%s)，上报风险事件...\n", dbg);
    mixrauth_report("warn", dbg, "demo self-check", 0);
  } else {
    printf("环境检测正常（未发现调试器）\n");
  }

  /* 8. 启动后台持续心跳保活循环 */
  print_title("8. 持续在线心跳保活");
  g_last_hb_interval = session.heartbeat_interval;
  g_last_vars_version = session.vars_version;

  printf("已保持在线状态，当前心跳间隔 %d 秒（由服务端下发；在后台「应用管理 -> 设置」修改后，下一跳自动热生效）。\n",
         session.heartbeat_interval);
  printf("现在可以打开管理后台「在线会话」查看本机在线记录，或测试踢下线 / 封禁 / 冻结 / 热更新远程变量。\n");
  printf("快捷键：[h] 立即发送一次心跳  |  [v] 查看当前远程变量  |  [q / Esc / Ctrl+C] 主动下线并退出\n\n");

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
        if (hrc == MIXRAUTH_OK || hrc == MIXRAUTH_ERR_NETWORK) {
          print_heartbeat_result(hrc, mixrauth_last_msg(), hrc == MIXRAUTH_OK ? &hb : NULL, "手动心跳");
        } else {
          char clock_str[16];
          get_now_clock(clock_str);
          EnterCriticalSection(&g_io_mu);
          printf("[%s] 手动心跳失败 [%d]: %s\n", clock_str, hrc, mixrauth_last_msg());
          LeaveCriticalSection(&g_io_mu);
          InterlockedExchange(&g_invalidated, 1);
          InterlockedExchange(&g_running, 0);
          break;
        }
      } else if (ch == 'v' || ch == 'V') {
        MixrSession cur;
        char        clock_str[16];
        get_now_clock(clock_str);
        mixrauth_get_session(&cur);
        EnterCriticalSection(&g_io_mu);
        printf("[%s] 当前远程变量 (v%lld):\n", clock_str, (long long)cur.vars_version);
        print_all_vars();
        LeaveCriticalSection(&g_io_mu);
      }
    }
    Sleep(150);
  }

  mixrauth_stop_heartbeat();
  if (!InterlockedCompareExchange(&g_invalidated, 0, 0) && mixrauth_is_logged_in()) {
    print_title("9. 主动退出登录");
    mixrauth_logout();
    printf("%s，退出程序。\n", mixrauth_last_msg());
  }

  DeleteCriticalSection(&g_io_mu);
  return InterlockedCompareExchange(&g_invalidated, 0, 0) ? 2 : 0;
}

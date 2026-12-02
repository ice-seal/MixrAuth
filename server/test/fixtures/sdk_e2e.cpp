/**
 * 纯 C SDK <-> Node.js 真实 Socket 互操作测试驱动（仅用于自动化测试，非用户示例）
 * 参数：sdk_e2e.exe <server_url> <app_id> <sign_pub> <card_key> [mode]
 */
#include "mixrauth.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static volatile LONG g_self_stop_beat_seen = 0;
static volatile LONG g_v2_invalid_count = 0;
static volatile LONG g_v2_ok_beat_count = 0;

static void on_self_stop_beat(int code, const char* msg, const MixrSession* sess, void* userdata) {
  (void)msg;
  (void)sess;
  (void)userdata;
  if (code == MIXRAUTH_OK) {
    mixrauth_stop_heartbeat(); /* 验证回调线程内自停不死锁且可安全自回收 */
    InterlockedExchange(&g_self_stop_beat_seen, 1);
  }
}

static void on_v2_invalid(int code, const char* msg, void* userdata) {
  (void)code;
  (void)msg;
  (void)userdata;
  InterlockedIncrement(&g_v2_invalid_count);
}

static void on_v2_beat(int code, const char* msg, const MixrSession* sess, void* userdata) {
  (void)msg;
  (void)sess;
  (void)userdata;
  if (code == MIXRAUTH_OK) {
    InterlockedIncrement(&g_v2_ok_beat_count);
  }
}

typedef struct ConcurrentDlArg {
  const char* url;
  const char* save_path;
  int         rc;
} ConcurrentDlArg;

static DWORD WINAPI concurrent_dl_thread(LPVOID param) {
  ConcurrentDlArg* a = (ConcurrentDlArg*)param;
  a->rc = mixrauth_download_file(a->url, a->save_path, NULL, NULL, NULL);
  return 0;
}

static int fail(const char* step, int code, const char* msg) {
  fprintf(stderr, "[FAIL] %s code=%d msg=%s\n", step, code, msg ? msg : "");
  return 1;
}

int main(int argc, char** argv) {
  const char*      server_url;
  const char*      app_id;
  const char*      sign_pub;
  const char*      card_key;
  const char*      mode;
  const char*      version = "1.0.0";
  const char*      hwid = "C-E2E-HWID-001";
  MixrAppInfo      app_info;
  MixrUpdateInfo   upd;
  MixrAnnouncement anns[16];
  int              ann_count = 0;
  MixrCardInfo     q0;
  MixrSession      lg;
  MixrSession      hb;
  MixrSession      cur;
  MixrResourceItem resources[16];
  int              res_count = 0;
  uint8_t*         bytes = NULL;
  size_t           bytes_len = 0;
  int64_t          pts = 0;
  MixrUnbindInfo   u1, u2, u3;
  MixrCardInfo     q3;
  char             buf[512];
  char             rem[64];
  char             exp_t[64];
  int              rc;

  if (argc < 5) {
    fprintf(stderr, "usage: sdk_e2e <url> <app_id> <sign_pub> <card_key> [mode]\n");
    return 2;
  }

  server_url = argv[1];
  app_id = argv[2];
  sign_pub = argv[3];
  card_key = argv[4];
  mode = (argc >= 6) ? argv[5] : "full";

  if (strcmp(mode, "bad_sig") == 0) {
    rc = mixrauth_init(server_url, app_id, sign_pub, version, hwid, &app_info);
    if (rc != MIXRAUTH_ERR_SIGNATURE) {
      return fail("bad_sig_expect_ERR_SIGNATURE", rc, mixrauth_last_msg());
    }
    printf("BAD_SIG_OK\n");
    return 0;
  }

  if (strcmp(mode, "ping") == 0) {
    rc = mixrauth_init(server_url, app_id, sign_pub, version, hwid, &app_info);
    if (rc != MIXRAUTH_OK) return fail("ping_init", rc, mixrauth_last_msg());
    printf("PING_OK\n");
    return 0;
  }

  if (strcmp(mode, "expect_sig_err") == 0) {
    rc = mixrauth_init(server_url, app_id, sign_pub, version, hwid, &app_info);
    if (rc != MIXRAUTH_ERR_SIGNATURE) {
      return fail("expect_sig_err", rc, mixrauth_last_msg());
    }
    printf("SIG_REJECT_OK\n");
    return 0;
  }

  if (strcmp(mode, "integrity_reject") == 0) {
    rc = mixrauth_init(server_url, app_id, sign_pub, version, hwid, &app_info);
    if (rc != MIXRAUTH_OK) return fail("integrity_reject_init", rc, mixrauth_last_msg());
    rc = mixrauth_login(card_key, &lg);
    if (rc != MIXRAUTH_INTEGRITY_FAILED) {
      return fail("integrity_reject_expect_1027", rc, mixrauth_last_msg());
    }
    printf("INTEGRITY_REJECT_OK\n");
    return 0;
  }

  if (strcmp(mode, "integrity_ok") == 0) {
    rc = mixrauth_init(server_url, app_id, sign_pub, version, hwid, &app_info);
    if (rc != MIXRAUTH_OK) return fail("integrity_ok_init", rc, mixrauth_last_msg());
    rc = mixrauth_login(card_key, &lg);
    if (rc != MIXRAUTH_OK) return fail("integrity_ok_login", rc, mixrauth_last_msg());
    printf("INTEGRITY_PASS_OK\n");
    return 0;
  }

  /* 二审回归模式 1：入参边界(M1)、严格 Base64(L3)、64KB params 拦截(M4)、trim 登录/查卡、0 字节资源(M3)、重定向与长 URL + 并发落盘(H2/M2/H5) */
  if (strcmp(mode, "audit_v2_dl") == 0) {
    const char* redir_url = (argc >= 7) ? argv[6] : "";
    const char* long_url = (argc >= 8) ? argv[7] : "";
    char        over_hwid[140];
    char        over_app[72];
    char        bad_b64_pub[160];
    char        padded_key[160];
    char*       big_params;
    char        dl_path[MAX_PATH];
    ConcurrentDlArg dl_args[4];
    HANDLE          dl_threads[4];
    int             i;

    memset(over_hwid, 'A', 129);
    over_hwid[129] = '\0';
    memset(over_app, 'a', 65);
    over_app[65] = '\0';

    if (mixrauth_init("ftp://127.0.0.1:8080", app_id, sign_pub, version, hwid, &app_info) != MIXRAUTH_BAD_REQUEST) {
      return fail("v2_reject_ftp_scheme", mixrauth_last_code(), mixrauth_last_msg());
    }
    if (mixrauth_init(server_url, over_app, sign_pub, version, hwid, &app_info) != MIXRAUTH_BAD_REQUEST) {
      return fail("v2_reject_overlen_app", mixrauth_last_code(), mixrauth_last_msg());
    }
    if (mixrauth_init(server_url, app_id, sign_pub, version, over_hwid, &app_info) != MIXRAUTH_BAD_REQUEST) {
      return fail("v2_reject_overlen_hwid", mixrauth_last_code(), mixrauth_last_msg());
    }
    /* L3: URL-safe '-'/'_' 不得混入标准 Base64 公钥 */
    snprintf(bad_b64_pub, sizeof(bad_b64_pub), "%s", sign_pub);
    bad_b64_pub[2] = '-';
    if (mixrauth_init(server_url, app_id, bad_b64_pub, version, hwid, &app_info) != MIXRAUTH_BAD_REQUEST) {
      return fail("v2_reject_urlsafe_b64", mixrauth_last_code(), mixrauth_last_msg());
    }
    /* 纯 C P-256 公钥曲线校验：拦截不在曲线上的 0x04 点（全 0 坐标）与非规范坐标（>= p） */
    if (mixrauth_init(
            server_url,
            app_id,
            "BAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",
            version,
            hwid,
            &app_info) != MIXRAUTH_BAD_REQUEST) {
      return fail("v2_reject_off_curve_pub", mixrauth_last_code(), mixrauth_last_msg());
    }
    if (mixrauth_init(
            server_url,
            app_id,
            "BP////////////////////////////////////////////////////////////////////////////////////8=",
            version,
            hwid,
            &app_info) != MIXRAUTH_BAD_REQUEST) {
      return fail("v2_reject_ge_p_pub", mixrauth_last_code(), mixrauth_last_msg());
    }

    rc = mixrauth_init(server_url, app_id, sign_pub, version, "  C-V2-HWID-01  ", &app_info);
    if (rc != MIXRAUTH_OK) return fail("v2_init_trimmed", rc, mixrauth_last_msg());
    if (strcmp(mixrauth_hwid(buf, sizeof(buf)), "C-V2-HWID-01") != 0) {
      return fail("v2_hwid_trimmed", 0, buf);
    }

    /* M1: 卡密前后空白自动裁剪 */
    snprintf(padded_key, sizeof(padded_key), "  %s  ", card_key);
    rc = mixrauth_query(padded_key, &q0);
    if (rc != MIXRAUTH_OK) return fail("v2_query_trimmed", rc, mixrauth_last_msg());
    rc = mixrauth_login(padded_key, &lg);
    if (rc != MIXRAUTH_OK) return fail("v2_login_trimmed", rc, mixrauth_last_msg());

    /* M4: >64KB params_json 本地前置拦截 */
    big_params = (char*)malloc(70000);
    if (!big_params) return fail("v2_alloc_big", 0, "oom");
    big_params[0] = '{';
    big_params[1] = '"';
    big_params[2] = 'a';
    big_params[3] = '"';
    big_params[4] = ':';
    big_params[5] = '"';
    memset(big_params + 6, 'x', 66000);
    big_params[66006] = '"';
    big_params[66007] = '}';
    big_params[66008] = '\0';
    rc = mixrauth_call("add_fn", big_params, buf, sizeof(buf));
    free(big_params);
    if (rc != MIXRAUTH_BAD_REQUEST) return fail("v2_call_over_64kb", rc, mixrauth_last_msg());

    /* M3: 0 字节云端资源下载（内存 + 落盘） */
    rc = mixrauth_download_resource_mem("empty.dat", &bytes, &bytes_len, NULL, NULL);
    if (rc != MIXRAUTH_OK || !bytes || bytes_len != 0) {
      return fail("v2_zero_byte_res_mem", rc, mixrauth_last_msg());
    }
    mixrauth_free(bytes);
    bytes = NULL;
    if (GetTempPathA(sizeof(dl_path) - 40, dl_path) == 0) return fail("v2_temp_path", 0, "GetTempPathA");
    strcat_s(dl_path, sizeof(dl_path), "mixr_v2_empty.dat");
    rc = mixrauth_download_resource("empty.dat", dl_path, NULL, NULL);
    if (rc != MIXRAUTH_OK) return fail("v2_zero_byte_res_file", rc, mixrauth_last_msg());
    DeleteFileA(dl_path);

    /* H2 + M2: 通用下载支持 302 重定向、大写 HTTP:// 与 >1500 字节预签名长 URL */
    rc = mixrauth_download_mem(long_url, &bytes, &bytes_len, NULL, NULL, NULL);
    if (rc != MIXRAUTH_OK || !bytes || bytes_len == 0) {
      return fail("v2_long_url_mem", rc, mixrauth_last_msg());
    }
    mixrauth_free(bytes);
    bytes = NULL;

    /* H5: 4 线程并发下载到同一路径（302 重定向 + 原子临时序号零冲突） */
    if (GetTempPathA(sizeof(dl_path) - 40, dl_path) == 0) return fail("v2_temp_path2", 0, "GetTempPathA");
    strcat_s(dl_path, sizeof(dl_path), "mixr_v2_concurrent.bin");
    for (i = 0; i < 4; ++i) {
      dl_args[i].url = redir_url;
      dl_args[i].save_path = dl_path;
      dl_args[i].rc = -999;
      dl_threads[i] = CreateThread(NULL, 0, concurrent_dl_thread, &dl_args[i], 0, NULL);
    }
    WaitForMultipleObjects(4, dl_threads, TRUE, 15000);
    for (i = 0; i < 4; ++i) {
      CloseHandle(dl_threads[i]);
      if (dl_args[i].rc != MIXRAUTH_OK && dl_args[i].rc != MIXRAUTH_ERR_IO) {
        DeleteFileA(dl_path);
        return fail("v2_concurrent_dl", dl_args[i].rc, "unexpected download failure");
      }
    }
    /* 至少有成功落盘且绝不能是临时文件创建冲突导致全部失败 */
    {
      int ok_cnt = 0;
      for (i = 0; i < 4; ++i) {
        if (dl_args[i].rc == MIXRAUTH_OK) ok_cnt++;
      }
      if (ok_cnt == 0) {
        DeleteFileA(dl_path);
        return fail("v2_concurrent_dl_none_ok", dl_args[0].rc, "all 4 concurrent downloads failed");
      }
    }
    DeleteFileA(dl_path);

    /* H4: 指向会挂起心跳的代理时，mixrauth_stop_heartbeat() 必须在 1 秒内中断返回 */
    mixrauth_cleanup();
    printf("AUDIT_V2_DL_OK\n");
    return 0;
  }

  /* 二审回归模式 2：H1 重登与在途心跳竞态 + H4 可中断异步心跳 + M5 points_total 同步 + H3 非心跳即时清会话 */
  if (strcmp(mode, "audit_v2_hb") == 0) {
    const char* hang_url = (argc >= 7) ? argv[6] : "";
    const char* kick_url = (argc >= 8) ? argv[7] : "";
    const char* add_pts_url = (argc >= 9) ? argv[8] : "";
    ULONGLONG   t0;
    ULONGLONG   elapsed;
    uint8_t*    tmp_b = NULL;
    size_t      tmp_l = 0;

    /* 1. H1: 通过延迟代理验证“心跳在途期间重登”绝不误触发 on_invalid 且不杀死心跳线程 */
    rc = mixrauth_init(server_url, app_id, sign_pub, version, "C-V2-HWID-01", &app_info);
    if (rc != MIXRAUTH_OK) return fail("v2_hb_init", rc, mixrauth_last_msg());
    rc = mixrauth_login(card_key, &lg);
    if (rc != MIXRAUTH_OK) return fail("v2_hb_login1", rc, mixrauth_last_msg());

    InterlockedExchange(&g_v2_invalid_count, 0);
    InterlockedExchange(&g_v2_ok_beat_count, 0);
    mixrauth_start_heartbeat(on_v2_invalid, 1, on_v2_beat, NULL);
    /* 等 1.15s 让第 1 次心跳发往代理并在代理中延迟 700ms，期间立刻重登（服务端顶掉第 1 个会话） */
    Sleep(1150);
    rc = mixrauth_login(card_key, &lg);
    if (rc != MIXRAUTH_OK) {
      mixrauth_stop_heartbeat();
      return fail("v2_hb_relogin", rc, mixrauth_last_msg());
    }
    /* 等待第 1 次过时心跳（返回 KICKED）被静默丢弃，并等到第 2 次新会话心跳成功 */
    {
      int w;
      for (w = 0; w < 50 && InterlockedCompareExchange(&g_v2_ok_beat_count, 0, 0) < 1; ++w) {
        Sleep(100);
      }
    }
    mixrauth_stop_heartbeat();
    if (InterlockedCompareExchange(&g_v2_invalid_count, 0, 0) != 0) {
      return fail("v2_h1_spurious_on_invalid", 0, "stale heartbeat fired on_invalid after relogin");
    }
    if (InterlockedCompareExchange(&g_v2_ok_beat_count, 0, 0) < 1) {
      return fail("v2_h1_hb_thread_died", 0, "heartbeat thread stopped after relogin");
    }
    if (!mixrauth_is_logged_in()) {
      return fail("v2_h1_logged_in_lost", 0, "new session was invalidated by stale heartbeat");
    }

    /* 2. M5: 后台加点后，mixrauth_heartbeat 同步更新 points 与 points_total */
    if (add_pts_url[0]) {
      int64_t before_pts = lg.points;
      int64_t before_total = lg.points_total;
      if (mixrauth_download_mem(add_pts_url, &tmp_b, &tmp_l, NULL, NULL, NULL) != MIXRAUTH_OK) {
        return fail("v2_m5_trigger_add_pts", mixrauth_last_code(), mixrauth_last_msg());
      }
      mixrauth_free(tmp_b);
      tmp_b = NULL;
      rc = mixrauth_heartbeat(&hb);
      if (rc != MIXRAUTH_OK || hb.points != before_pts + 50 || hb.points_total != before_total + 50) {
        return fail("v2_m5_points_total_sync", rc, "points or points_total did not sync on heartbeat");
      }
    }

    /* 2b. M3: 当签发 size=0 的资源令牌被恶意代理返回非空响应体时，max_bytes=0 必须在流式阶段立即拦截（MIXRAUTH_ERR_NETWORK） */
    rc = mixrauth_download_resource_mem("empty.dat", &bytes, &bytes_len, NULL, NULL);
    if (rc != MIXRAUTH_ERR_NETWORK) {
      if (bytes) mixrauth_free(bytes);
      return fail("v2_m3_zero_cap_enforced", rc, mixrauth_last_msg());
    }

    /* 3. H3: 非心跳接口收到被踢/失效码时，本地 mixrauth_is_logged_in() 立刻清零 */
    if (kick_url[0]) {
      if (mixrauth_download_mem(kick_url, &tmp_b, &tmp_l, NULL, NULL, NULL) != MIXRAUTH_OK) {
        return fail("v2_h3_trigger_kick", mixrauth_last_code(), mixrauth_last_msg());
      }
      mixrauth_free(tmp_b);
      tmp_b = NULL;
      rc = mixrauth_refresh_vars();
      if (rc == MIXRAUTH_OK || mixrauth_is_logged_in() != 0) {
        return fail("v2_h3_non_hb_invalidate", rc, "expected local session cleared immediately after kicked non-hb call");
      }
    }

    /* 4. H4: 服务端挂起心跳不响应时，mixrauth_stop_heartbeat() 在 <1500ms 内毫秒级中断返回（而非卡死 15s） */
    if (hang_url[0]) {
      rc = mixrauth_init(hang_url, app_id, sign_pub, version, "C-V2-HWID-01", &app_info);
      if (rc != MIXRAUTH_OK) return fail("v2_h4_init", rc, mixrauth_last_msg());
      rc = mixrauth_login(card_key, &lg);
      if (rc != MIXRAUTH_OK) return fail("v2_h4_login", rc, mixrauth_last_msg());
      mixrauth_start_heartbeat(NULL, 1, NULL, NULL);
      Sleep(1300); /* 此时后台异步心跳已发出并卡在挂起的 TCP 连接上 */
      t0 = GetTickCount64();
      mixrauth_stop_heartbeat();
      elapsed = GetTickCount64() - t0;
      if (elapsed >= 1500ULL) {
        char em[96];
        snprintf(em, sizeof(em), "stop_heartbeat took %llu ms (expected < 1500ms)", (unsigned long long)elapsed);
        return fail("v2_h4_cancel_too_slow", 0, em);
      }
    }

    mixrauth_cleanup();
    printf("AUDIT_V2_HB_OK\n");
    return 0;
  }

  /* 0. 审计回归：未初始化拦截、空/非法公钥拦截、空 hwid 拦截、MixrAppInfo 栈体量校验、空指针安全 */
  static_assert(sizeof(MixrAppInfo) <= 8192, "MixrAppInfo stack footprint too large");
  if (mixrauth_file_sha256(NULL, NULL) != 0 || mixrauth_self_sha256(NULL) != 0 ||
      mixrauth_file_md5(NULL, NULL) != 0 || mixrauth_bytes_md5(NULL, 5, buf) != 0) {
    return fail("hash_null_guards", 0, "expected 0 on NULL args");
  }
  {
    char md5_empty[33];
    char self_sha[65];
    if (!mixrauth_bytes_md5(NULL, 0, md5_empty) ||
        strcmp(md5_empty, "d41d8cd98f00b204e9800998ecf8427e") != 0) {
      return fail("empty_bytes_md5", 0, md5_empty);
    }
    if (!mixrauth_self_sha256(self_sha) || strlen(self_sha) != 64) {
      return fail("self_sha256", 0, self_sha);
    }
  }
  if (mixrauth_query(card_key, &q0) != MIXRAUTH_BAD_REQUEST) {
    return fail("expect_uninit_query_rejected", mixrauth_last_code(), mixrauth_last_msg());
  }
  if (mixrauth_init(server_url, app_id, "", version, hwid, &app_info) != MIXRAUTH_BAD_REQUEST) {
    return fail("expect_empty_sign_pub_rejected", mixrauth_last_code(), mixrauth_last_msg());
  }
  if (mixrauth_init(server_url, app_id, "not-a-valid-p256-key", version, hwid, &app_info) != MIXRAUTH_BAD_REQUEST) {
    return fail("expect_invalid_sign_pub_rejected", mixrauth_last_code(), mixrauth_last_msg());
  }
  if (mixrauth_init(server_url, "demo\r\nX-Injected: 1", sign_pub, version, hwid, &app_info) != MIXRAUTH_BAD_REQUEST) {
    return fail("expect_crlf_app_id_rejected", mixrauth_last_code(), mixrauth_last_msg());
  }
  rc = mixrauth_init(server_url, app_id, sign_pub, version, "", &app_info);
  if (rc != MIXRAUTH_BAD_REQUEST) {
    return fail("expect_missing_hwid_rejected", rc, mixrauth_last_msg());
  }

  /* 1. init（唯一入口，默认自动计算并上报当前 EXE 的 SHA-256，无需额外参数） */
  rc = mixrauth_init(server_url, app_id, sign_pub, version, hwid, &app_info);
  if (rc != MIXRAUTH_OK || strcmp(app_info.app_id, app_id) != 0 || app_info.heartbeat_interval <= 0) {
    return fail("init", rc, mixrauth_last_msg());
  }
  if (fabs(app_info.unbind_deduct_hours - 2.0) > 1e-6 || !app_info.trial_enabled) {
    return fail("init_fields", rc, "unexpected unbind_deduct_hours or trial_enabled");
  }
  if (strcmp(app_info.update.latest_version, "1.0.0") != 0 || app_info.announcement_count <= 0) {
    return fail("init_update_or_ann", rc, "unexpected update or announcements");
  }
  if (!mixrauth_is_initialized() || strcmp(mixrauth_hwid(buf, sizeof(buf)), hwid) != 0) {
    return fail("hwid_cached", 0, "hwid not stored");
  }

  /* 1b. 事务式 init 校验：再次 init 失败（无效地址）不可破坏已有的初始化状态 */
  rc = mixrauth_init("http://127.0.0.1:1", app_id, sign_pub, version, "OTHER-HWID", &app_info);
  if (rc == MIXRAUTH_OK || !mixrauth_is_initialized() || strcmp(mixrauth_hwid(buf, sizeof(buf)), hwid) != 0) {
    return fail("failed_reinit_preserved_state", rc, mixrauth_last_msg());
  }

  /* 独立 checkUpdate & announcements 仍兼容 */
  rc = mixrauth_check_update(&upd);
  if (rc != MIXRAUTH_OK || strcmp(upd.latest_version, "1.0.0") != 0) {
    return fail("check_update", rc, mixrauth_last_msg());
  }
  rc = mixrauth_announcements(anns, 16, &ann_count);
  if (rc != MIXRAUTH_OK || ann_count <= 0) {
    return fail("announcements", rc, mixrauth_last_msg());
  }

  /* 2. query */
  rc = mixrauth_query(card_key, &q0);
  if (rc != MIXRAUTH_OK) return fail("query", rc, mixrauth_last_msg());
  if (q0.free_unbinds_left != 2 || fabs(q0.unbind_deduct_hours - 2.0) > 1e-6) {
    return fail("query_unbind_fields", rc, "unexpected free/deduct values");
  }
  if (fabs(q0.next_unbind_deduct_hours - 0.0) > 1e-6) {
    return fail("next_unbind_deduct_hours", rc, "expected 0 while free unbinds remain");
  }

  /* 3. login & vars & formatting helpers */
  rc = mixrauth_login(card_key, &lg);
  if (rc != MIXRAUTH_OK || !lg.has_points || lg.points != 100) {
    return fail("login", rc, mixrauth_last_msg());
  }
  if (strcmp(mixrauth_last_msg(), "登录成功") != 0) {
    return fail("login_msg", rc, mixrauth_last_msg());
  }
  if (!mixrauth_format_duration(lg.remaining_seconds, rem, sizeof(rem))[0] ||
      !mixrauth_format_time(lg.expire_at, exp_t, sizeof(exp_t))[0]) {
    return fail("format_helpers", 0, "empty formatted text");
  }
  if (strcmp(mixrauth_var("api_url", buf, sizeof(buf), ""), "https://api.mixrnet.com/v1") != 0) {
    return fail("var", 0, buf);
  }

  /* 4. heartbeat + 后台心跳回调内自停验证 */
  rc = mixrauth_heartbeat(&hb);
  if (rc != MIXRAUTH_OK || hb.heartbeat_interval <= 0) {
    return fail("heartbeat", rc, mixrauth_last_msg());
  }
  InterlockedExchange(&g_self_stop_beat_seen, 0);
  mixrauth_start_heartbeat(NULL, 1, on_self_stop_beat, NULL);
  {
    int wait_loops;
    for (wait_loops = 0; wait_loops < 40 && !InterlockedCompareExchange(&g_self_stop_beat_seen, 0, 0); ++wait_loops) {
      Sleep(100);
    }
    if (!InterlockedCompareExchange(&g_self_stop_beat_seen, 0, 0)) {
      mixrauth_stop_heartbeat();
      return fail("heartbeat_self_stop", 0, "expected on_beat callback within 4s");
    }
    mixrauth_stop_heartbeat();
  }

  /* 5. cloud functions（含非法 params_json 拦截与缓冲区不足 ERR_BUFFER 检测） */
  if (mixrauth_call("add_fn", "{invalid_json", buf, sizeof(buf)) != MIXRAUTH_BAD_REQUEST) {
    return fail("call_invalid_params_json", mixrauth_last_code(), mixrauth_last_msg());
  }
  {
    char tiny[4] = "xxx";
    rc = mixrauth_call("add_fn", "{\"a\":17,\"b\":25}", tiny, sizeof(tiny));
    if (rc != MIXRAUTH_ERR_BUFFER || tiny[0] != '\0') {
      return fail("call_expect_err_buffer", rc, mixrauth_last_msg());
    }
  }
  rc = mixrauth_call("add_fn", "{\"a\":17,\"b\":25}", buf, sizeof(buf));
  if (rc != MIXRAUTH_OK || strstr(buf, "\"sum\":42") == NULL) {
    return fail("call_add_fn", rc, buf);
  }
  rc = mixrauth_call("quote", "{\"symbol\":\"C11\"}", buf, sizeof(buf));
  mixrauth_get_session(&cur);
  if (rc != MIXRAUTH_OK || strstr(buf, "\"symbol\":\"C11\"") == NULL || cur.points != 99) {
    return fail("call_quote", rc, buf);
  }

  /* 6. consume points（含 amount <= 0 校验） */
  if (mixrauth_consume_points(0, "zero", &pts) != MIXRAUTH_BAD_REQUEST ||
      mixrauth_consume_points(-3, "neg", &pts) != MIXRAUTH_BAD_REQUEST) {
    return fail("consume_invalid_amount", mixrauth_last_code(), mixrauth_last_msg());
  }
  rc = mixrauth_consume_points(4, "c-e2e", &pts);
  if (rc != MIXRAUTH_OK || pts != 95) {
    return fail("consume_points", rc, mixrauth_last_msg());
  }

  /* 7. card data KV（验证存在非空、缓冲区不足 ERR_BUFFER、存在空串 vs 键不存在） */
  {
    int  exists = -1;
    char tiny[2] = "x";
    rc = mixrauth_card_data_set("k1", "v1_long");
    if (rc != MIXRAUTH_OK) return fail("card_data_set", rc, mixrauth_last_msg());
    rc = mixrauth_card_data_get("k1", tiny, sizeof(tiny), &exists);
    if (rc != MIXRAUTH_ERR_BUFFER || exists != 1 || tiny[0] != '\0') {
      return fail("card_data_get_err_buffer", rc, mixrauth_last_msg());
    }
    rc = mixrauth_card_data_get("k1", buf, sizeof(buf), &exists);
    if (rc != MIXRAUTH_OK || !exists || strcmp(buf, "v1_long") != 0) {
      return fail("card_data_get", rc, buf);
    }
    rc = mixrauth_card_data_set("k_empty", "");
    if (rc != MIXRAUTH_OK) return fail("card_data_set_empty", rc, mixrauth_last_msg());
    exists = 0;
    rc = mixrauth_card_data_get("k_empty", buf, sizeof(buf), &exists);
    if (rc != MIXRAUTH_OK || exists != 1 || buf[0] != '\0') {
      return fail("card_data_get_empty_exists", rc, mixrauth_last_msg());
    }
    rc = mixrauth_card_data_del("k1");
    if (rc != MIXRAUTH_OK) return fail("card_data_del", rc, mixrauth_last_msg());
    rc = mixrauth_card_data_del("k_empty");
    if (rc != MIXRAUTH_OK) return fail("card_data_del_empty", rc, mixrauth_last_msg());
    exists = 1;
    rc = mixrauth_card_data_get("k1", buf, sizeof(buf), &exists);
    if (rc != MIXRAUTH_OK || exists != 0 || buf[0] != '\0') {
      return fail("card_data_get_missing", rc, mixrauth_last_msg());
    }
  }

  /* 8. resources list + SHA-256 + memory & atomic file download */
  rc = mixrauth_list_resources(resources, 16, &res_count);
  if (rc != MIXRAUTH_OK || res_count <= 0 || strlen(resources[0].sha256) != 64) {
    return fail("list_resources", rc, mixrauth_last_msg());
  }
  rc = mixrauth_download_resource_mem("sample.bin", &bytes, &bytes_len, NULL, NULL);
  if (rc != MIXRAUTH_OK || !bytes || bytes_len == 0) {
    return fail("download_resource_mem", rc, mixrauth_last_msg());
  }
  mixrauth_free(bytes);
  {
    char tmp_path[MAX_PATH];
    if (GetTempPathA(sizeof(tmp_path) - 32, tmp_path) > 0) {
      strcat_s(tmp_path, sizeof(tmp_path), "mixr_e2e_sample.bin");
      rc = mixrauth_download_resource("sample.bin", tmp_path, NULL, NULL);
      if (rc != MIXRAUTH_OK) return fail("download_resource_file", rc, mixrauth_last_msg());
      DeleteFileA(tmp_path);
    }
  }

  /* 9. report warn */
  rc = mixrauth_report("warn", "e2e_probe", "testing warn", 0);
  if (rc != MIXRAUTH_OK) return fail("report", rc, mixrauth_last_msg());

  /* 10. unbind 3 times: 1st free (0h, 且自动清本地登录态), 2nd free (0h), 3rd paid (2h) */
  rc = mixrauth_unbind(card_key, &u1);
  if (rc != MIXRAUTH_OK || !u1.free_unbind || fabs(u1.deduct_hours - 0.0) > 1e-6) {
    return fail("unbind_1", rc, mixrauth_last_msg());
  }
  if (mixrauth_is_logged_in() != 0) {
    return fail("unbind_clears_local_session", 0, "expected logged_in == 0 after unbinding active card");
  }
  if (mixrauth_login(card_key, NULL) != MIXRAUTH_OK) return fail("relogin_2", mixrauth_last_code(), mixrauth_last_msg());
  rc = mixrauth_unbind(card_key, &u2);
  if (rc != MIXRAUTH_OK || !u2.free_unbind || u2.free_unbinds_left != 0) {
    return fail("unbind_2", rc, mixrauth_last_msg());
  }
  if (mixrauth_login(card_key, NULL) != MIXRAUTH_OK) return fail("relogin_3", mixrauth_last_code(), mixrauth_last_msg());
  rc = mixrauth_query(card_key, &q3);
  if (rc != MIXRAUTH_OK || fabs(q3.next_unbind_deduct_hours - 2.0) > 1e-6) {
    return fail("query_before_paid_unbind", rc, "expected 2.0h next deduct");
  }
  rc = mixrauth_unbind(card_key, &u3);
  if (rc != MIXRAUTH_OK || u3.free_unbind || fabs(u3.deduct_hours - 2.0) > 1e-6) {
    return fail("unbind_3_paid", rc, mixrauth_last_msg());
  }

  /* 11. mixrauth_cleanup() 清理后重新 init 仍可正常工作 */
  mixrauth_cleanup();
  if (mixrauth_is_initialized() != 0 || mixrauth_is_logged_in() != 0) {
    return fail("cleanup_reset", 0, "expected cleared state after cleanup");
  }
  rc = mixrauth_init(server_url, app_id, sign_pub, version, hwid, &app_info);
  if (rc != MIXRAUTH_OK || !mixrauth_is_initialized()) {
    return fail("reinit_after_cleanup", rc, mixrauth_last_msg());
  }
  mixrauth_cleanup();

  printf("FULL_E2E_OK\n");
  return 0;
}

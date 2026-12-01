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

static void on_self_stop_beat(int code, const char* msg, const MixrSession* sess, void* userdata) {
  (void)msg;
  (void)sess;
  (void)userdata;
  if (code == MIXRAUTH_OK) {
    mixrauth_stop_heartbeat(); /* 验证回调线程内自停不死锁且可安全自回收 */
    InterlockedExchange(&g_self_stop_beat_seen, 1);
  }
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

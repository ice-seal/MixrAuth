/**
 * 纯 C SDK <-> Node.js 真实 Socket 互操作测试驱动（仅用于自动化测试，非用户示例）
 * 参数：sdk_e2e.exe <server_url> <app_id> <sign_pub> <card_key> [backup_pub] [mode]
 */
#include "mixrauth.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail(const char* step, int code, const char* msg) {
  fprintf(stderr, "[FAIL] %s code=%d msg=%s\n", step, code, msg ? msg : "");
  return 1;
}

int main(int argc, char** argv) {
  MixrConfig       cfg;
  const char*      card_key;
  const char*      mode;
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
    fprintf(stderr, "usage: sdk_e2e <url> <app_id> <sign_pub> <card_key> [backup_pub] [mode]\n");
    return 2;
  }

  memset(&cfg, 0, sizeof(cfg));
  cfg.server_url = argv[1];
  cfg.app_id = argv[2];
  cfg.sign_pub = argv[3];
  card_key = argv[4];
  if (argc >= 6 && strcmp(argv[5], "-") != 0) cfg.sign_pub_backup = argv[5];
  mode = (argc >= 7) ? argv[6] : "full";
  cfg.version = "1.0.0";
  cfg.hwid = "C-E2E-HWID-001";
  cfg.timeout_ms = 15000;

  if (strcmp(mode, "bad_sig") == 0) {
    rc = mixrauth_init_ex(&cfg, &app_info);
    if (rc != MIXRAUTH_ERR_SIGNATURE) {
      return fail("bad_sig_expect_ERR_SIGNATURE", rc, mixrauth_last_msg());
    }
    printf("BAD_SIG_OK\n");
    return 0;
  }

  if (strcmp(mode, "ping") == 0) {
    rc = mixrauth_init_ex(&cfg, &app_info);
    if (rc != MIXRAUTH_OK) return fail("ping_init", rc, mixrauth_last_msg());
    printf("PING_OK\n");
    return 0;
  }

  /* 0. 校验未传 hwid 时必须明确拒绝（不再自动采集机器码） */
  rc = mixrauth_init(cfg.server_url, cfg.app_id, cfg.sign_pub, cfg.version, "", &app_info);
  if (rc != MIXRAUTH_BAD_REQUEST) {
    return fail("expect_missing_hwid_rejected", rc, mixrauth_last_msg());
  }

  /* 1. init（传入开发者自己的 hwid，一次拉齐心跳间隔、解绑扣时、试用开关、更新与公告） */
  rc = (cfg.sign_pub_backup == NULL)
           ? mixrauth_init(cfg.server_url, cfg.app_id, cfg.sign_pub, cfg.version, cfg.hwid, &app_info)
           : mixrauth_init_ex(&cfg, &app_info);
  if (rc != MIXRAUTH_OK || strcmp(app_info.app_id, cfg.app_id) != 0 || app_info.heartbeat_interval <= 0) {
    return fail("init", rc, mixrauth_last_msg());
  }
  if (fabs(app_info.unbind_deduct_hours - 2.0) > 1e-6 || !app_info.trial_enabled) {
    return fail("init_fields", rc, "unexpected unbind_deduct_hours or trial_enabled");
  }
  if (strcmp(app_info.update.latest_version, "1.0.0") != 0 || app_info.announcement_count <= 0) {
    return fail("init_update_or_ann", rc, "unexpected update or announcements");
  }
  if (!mixrauth_is_initialized() || strcmp(mixrauth_hwid(buf, sizeof(buf)), cfg.hwid) != 0) {
    return fail("hwid_cached", 0, "hwid not stored");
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

  /* 4. heartbeat */
  rc = mixrauth_heartbeat(&hb);
  if (rc != MIXRAUTH_OK || hb.heartbeat_interval <= 0) {
    return fail("heartbeat", rc, mixrauth_last_msg());
  }

  /* 5. cloud functions */
  rc = mixrauth_call("add_fn", "{\"a\":17,\"b\":25}", buf, sizeof(buf));
  if (rc != MIXRAUTH_OK || strstr(buf, "\"sum\":42") == NULL) {
    return fail("call_add_fn", rc, buf);
  }
  rc = mixrauth_call("quote", "{\"symbol\":\"C11\"}", buf, sizeof(buf));
  mixrauth_get_session(&cur);
  if (rc != MIXRAUTH_OK || strstr(buf, "\"symbol\":\"C11\"") == NULL || cur.points != 99) {
    return fail("call_quote", rc, buf);
  }

  /* 6. consume points */
  rc = mixrauth_consume_points(4, "c-e2e", &pts);
  if (rc != MIXRAUTH_OK || pts != 95) {
    return fail("consume_points", rc, mixrauth_last_msg());
  }

  /* 7. card data KV */
  rc = mixrauth_card_data_set("k1", "v1");
  if (rc != MIXRAUTH_OK) return fail("card_data_set", rc, mixrauth_last_msg());
  rc = mixrauth_card_data_get("k1", buf, sizeof(buf));
  if (rc != MIXRAUTH_OK || strcmp(buf, "v1") != 0) return fail("card_data_get", rc, buf);
  rc = mixrauth_card_data_del("k1");
  if (rc != MIXRAUTH_OK) return fail("card_data_del", rc, mixrauth_last_msg());

  /* 8. resources list + memory download + MD5 */
  rc = mixrauth_list_resources(resources, 16, &res_count);
  if (rc != MIXRAUTH_OK || res_count <= 0) return fail("list_resources", rc, mixrauth_last_msg());
  rc = mixrauth_download_resource_mem("sample.bin", &bytes, &bytes_len, NULL, NULL);
  if (rc != MIXRAUTH_OK || !bytes || bytes_len == 0) {
    return fail("download_resource_mem", rc, mixrauth_last_msg());
  }
  mixrauth_free(bytes);

  /* 9. report warn */
  rc = mixrauth_report("warn", "e2e_probe", "testing warn", 0);
  if (rc != MIXRAUTH_OK) return fail("report", rc, mixrauth_last_msg());

  /* 10. unbind 3 times: 1st free (0h), 2nd free (0h), 3rd paid (2h) */
  rc = mixrauth_unbind(card_key, &u1);
  if (rc != MIXRAUTH_OK || !u1.free_unbind || fabs(u1.deduct_hours - 0.0) > 1e-6) {
    return fail("unbind_1", rc, mixrauth_last_msg());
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

  printf("FULL_E2E_OK\n");
  return 0;
}

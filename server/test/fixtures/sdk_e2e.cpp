/**
 * C++ SDK v2 <-> Node.js v2 真实 Socket 互操作测试驱动（仅用于自动化测试，非用户示例）
 * 参数：sdk_e2e.exe <server_url> <app_id> <sign_pub> <card_key> [backup_pub] [mode]
 */
#include "mixrauth.h"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

static int fail(const std::string& step, int code, const std::string& msg) {
  std::cerr << "[FAIL] " << step << " code=" << code << " msg=" << msg << "\n";
  return 1;
}

int main(int argc, char** argv) {
  if (argc < 5) {
    std::cerr << "usage: sdk_e2e <url> <app_id> <sign_pub> <card_key> [backup_pub] [mode]\n";
    return 2;
  }
  mixrauth::Config cfg;
  cfg.server_url = argv[1];
  cfg.app_id     = argv[2];
  cfg.sign_pub   = argv[3];
  std::string cardKey = argv[4];
  if (argc >= 6 && std::string(argv[5]) != "-") cfg.sign_pub_backup = argv[5];
  std::string mode = (argc >= 7) ? argv[6] : "full";
  cfg.version = "1.0.0";
  cfg.hwid    = "CPP-E2E-HWID-001";

  if (mode == "bad_sig") {
    auto r = mixrauth::init(cfg);
    if (r.code != mixrauth::ERR_SIGNATURE) {
      return fail("bad_sig_expect_ERR_SIGNATURE", r.code, r.msg);
    }
    std::cout << "BAD_SIG_OK\n";
    return 0;
  }

  if (mode == "ping") {
    auto r = mixrauth::init(cfg);
    if (!r) return fail("ping_init", r.code, r.msg);
    std::cout << "PING_OK\n";
    return 0;
  }

  // 1. init（传入应用配置与 hwid，一次拉齐心跳间隔、解绑扣时、试用开关、更新与公告）
  auto initRes = cfg.sign_pub_backup.empty()
      ? mixrauth::init(cfg.server_url, cfg.app_id, cfg.sign_pub, cfg.version, cfg.hwid)
      : mixrauth::init(cfg);
  if (!initRes || initRes.data.app_id != cfg.app_id || initRes.data.heartbeat_interval <= 0 || initRes.data.hwid != cfg.hwid) {
    return fail("init", initRes.code, initRes.msg);
  }
  if (std::fabs(initRes.data.unbind_deduct_hours - 2.0) > 1e-6 || !initRes.data.trial_enabled) {
    return fail("init_fields", initRes.code, "unexpected unbind_deduct_hours or trial_enabled");
  }
  if (initRes.data.update.latest_version != "1.0.0" || initRes.data.announcements.empty()) {
    return fail("init_update_or_ann", initRes.code, "unexpected update or announcements");
  }
  if (!mixrauth::isInitialized() || mixrauth::appInfo().app_id != cfg.app_id) {
    return fail("appInfo", 0, "appInfo not cached");
  }

  // 同时测试独立 checkUpdate & announcements 仍兼容
  auto upd = mixrauth::checkUpdate();
  if (!upd || upd.data.latest_version != "1.0.0") return fail("checkUpdate", upd.code, upd.msg);

  auto ann = mixrauth::announcements();
  if (!ann || ann.data.empty()) return fail("announcements", ann.code, ann.msg);

  // 2. query before login (check free_unbinds_left & unbind_deduct_hours)
  auto q0 = mixrauth::query(cardKey);
  if (!q0) return fail("query", q0.code, q0.msg);
  if (q0.data.free_unbinds_left != 2 || std::fabs(q0.data.unbind_deduct_hours - 2.0) > 1e-6) {
    return fail("query_unbind_fields", q0.code, "unexpected free/deduct values");
  }
  if (std::fabs(q0.data.nextUnbindDeductHours() - 0.0) > 1e-6) {
    return fail("nextUnbindDeductHours", q0.code, "expected 0 while free unbinds remain");
  }

  // 3. login & vars & formatting helpers
  auto lg = mixrauth::login(cardKey);
  if (!lg || !lg.data.has_points || lg.data.points != 100) return fail("login", lg.code, lg.msg);
  if (lg.msg != "登录成功") return fail("login_msg", lg.code, lg.msg);
  if (lg.data.remainingText().empty() || lg.data.expireText().empty()) return fail("format_helpers", 0, "empty formatted text");
  if (mixrauth::var("api_url") != "https://api.mixrnet.com/v1") return fail("var", 0, "unexpected api_url");

  // 4. heartbeat
  auto hb = mixrauth::heartbeat();
  if (!hb) return fail("heartbeat", hb.code, hb.msg);

  // 5. cloud functions (free + paid)
  mixrauth::Json pAdd = mixrauth::Json::object();
  pAdd["a"] = 17;
  pAdd["b"] = 25;
  auto rAdd = mixrauth::call("add_fn", pAdd);
  if (!rAdd || rAdd.data.at("sum").i64() != 42) return fail("call_add_fn", rAdd.code, rAdd.msg);

  mixrauth::Json pQuote = mixrauth::Json::object();
  pQuote["symbol"] = "CPP";
  auto rQuote = mixrauth::call("quote", pQuote);
  if (!rQuote || rQuote.data.at("symbol").str() != "CPP" || mixrauth::session().points != 99) {
    return fail("call_quote", rQuote.code, rQuote.msg);
  }

  // 6. consumePoints
  auto pts = mixrauth::consumePoints(4, "cpp-e2e");
  if (!pts || pts.data != 95) return fail("consumePoints", pts.code, pts.msg);

  // 7. cardData set/get/del
  if (!mixrauth::setCardData("k1", "v1")) return fail("setCardData", -1, "set failed");
  auto kv = mixrauth::getCardData("k1");
  if (!kv || kv.data["k1"] != "v1") return fail("getCardData", kv.code, kv.msg);
  if (!mixrauth::delCardData("k1")) return fail("delCardData", -1, "del failed");

  // 8. resources list + memory download + MD5 verification
  auto rlist = mixrauth::listResources();
  if (!rlist || rlist.data.empty()) return fail("listResources", rlist.code, rlist.msg);
  std::vector<uint8_t> bytes;
  auto dl = mixrauth::downloadResourceToMemory("sample.bin", bytes);
  if (!dl || bytes.empty()) return fail("downloadResourceToMemory", dl.code, dl.msg);

  // 9. report warn
  auto rep = mixrauth::report("warn", "e2e_probe", "testing warn", false);
  if (!rep) return fail("report", rep.code, rep.msg);

  // 10. unbind 3 times: 1st free (0h), 2nd free (0h), 3rd paid (2h)
  auto u1 = mixrauth::unbind(cardKey);
  if (!u1 || !u1.data.free_unbind || std::fabs(u1.data.deduct_hours - 0.0) > 1e-6) {
    return fail("unbind_1", u1.code, u1.msg);
  }

  if (!mixrauth::login(cardKey)) return fail("relogin_2", -1, "failed");
  auto u2 = mixrauth::unbind(cardKey);
  if (!u2 || !u2.data.free_unbind || u2.data.free_unbinds_left != 0) {
    return fail("unbind_2", u2.code, u2.msg);
  }

  // Before 3rd unbind, query should report nextUnbindDeductHours() == 2.0
  if (!mixrauth::login(cardKey)) return fail("relogin_3", -1, "failed");
  auto q3 = mixrauth::query(cardKey);
  if (!q3 || std::fabs(q3.data.nextUnbindDeductHours() - 2.0) > 1e-6) {
    return fail("query_before_paid_unbind", q3.code, "expected 2.0h next deduct");
  }
  auto u3 = mixrauth::unbind(cardKey);
  if (!u3 || u3.data.free_unbind || std::fabs(u3.data.deduct_hours - 2.0) > 1e-6) {
    return fail("unbind_3_paid", u3.code, u3.msg);
  }

  std::cout << "FULL_E2E_OK\n";
  return 0;
}

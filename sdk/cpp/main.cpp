/**
 * MixrAuth C++ SDK 极简控制台示例（by MixrNet，单文件全功能演示）
 *
 * 使用方法：
 *   1. 安装好服务端后，把下方 4 个常量改成后台「演示应用 demo」对应的地址、应用标识、公钥和卡密；
 *   2. 编译并运行即可依次体验全部接口（查卡/扣时预告 -> 登录 -> 变量 -> 云函数 -> 扣点 -> 云数据 -> 资源内存加载 -> 心跳 -> 退出）。
 */
#include "mixrauth.h"

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

// ==================== 只需修改下面 4 行配置 ====================
static const char* kServerUrl = "https://auth.mixrnet.com";
static const char* kAppId     = "demo";
static const char* kSignPub   = "请替换为后台应用详情页复制的 ECDSA P-256 公钥";
static const char* kCardKey   = "DEMO-XXXX-XXXX-XXXX-XXXX";
// ==============================================================

static void title(const char* name) {
  std::cout << "\n========== " << name << " ==========\n";
}

int main() {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
#endif

  // 1. 初始化客户端（按应用独立 ECDSA P-256 验签，零握手）
  mixrauth::Config cfg;
  cfg.server_url = kServerUrl;
  cfg.app_id     = kAppId;
  cfg.sign_pub   = kSignPub;
  cfg.version    = "1.0.0";

  mixrauth::Client client(cfg);
  std::cout << "本机硬件指纹 (HWID): " << client.hwid() << "\n";

  // 2. 公开接口：检查版本更新与公告
  title("1. 检查更新 & 客户端公告");
  if (auto u = client.checkUpdate()) {
    std::cout << "最新版本: " << u.data.latest_version
              << " | 需要更新: " << (u.data.has_update ? "是" : "否") << "\n";
  } else {
    std::cout << "检查更新失败 [" << u.code << "]: " << u.msg << "\n";
    return 1;
  }
  if (auto ann = client.announcements()) {
    std::cout << "有效公告条数: " << ann.data.size() << "\n";
    for (const auto& a : ann.data) {
      std::cout << "  - [" << a.type << "] " << a.title << "\n";
    }
  }

  // 3. 查卡：登录/解绑前可先知道状态、免费解绑剩余次数以及下次解绑将扣多少小时
  title("2. 查询卡密状态与解绑扣时规则");
  if (auto q = client.query(kCardKey)) {
    std::cout << "卡种: " << q.data.card_type
              << " | 状态: " << q.data.status
              << " | 剩余点数: " << (q.data.has_points ? std::to_string(q.data.points) : "非点卡") << "\n";
    std::cout << "已解绑 " << q.data.unbind_count << "/" << q.data.max_unbinds
              << " | 本周期免费解绑剩余: " << q.data.free_unbinds_left
              << " | 下次解绑预计扣时: " << q.data.nextUnbindDeductHours() << " 小时\n";
  } else {
    std::cout << "查卡失败 [" << q.code << "]: " << q.msg << "\n";
  }

  // 4. 卡密登录（自动绑定本机硬件码并拉取远程变量）
  title("3. 卡密登录 & 远程变量");
  auto login = client.login(kCardKey);
  if (!login) {
    std::cout << "登录失败 [" << login.code << "]: " << login.msg << "\n";
    return 1;
  }
  std::cout << "登录成功！卡种=" << login.data.card_type
            << " | 剩余秒数=" << login.data.remaining_seconds
            << " | 心跳间隔=" << login.data.heartbeat_interval << "s\n";
  std::cout << "远程变量 hello = " << client.var("hello", "(未配置)") << "\n";
  std::cout << "远程变量 api_url = " << client.var("api_url", "(未配置)") << "\n";

  // 5. 调用服务端云函数（核心算法放服务端，防止本地逆向）
  title("4. 调用云函数（免费 add_fn & 扣点 quote）");
  {
    mixrauth::Json args = mixrauth::Json::object();
    args["a"] = 18;
    args["b"] = 24;
    if (auto r = client.call("add_fn", args)) {
      std::cout << "add_fn(18, 24) => " << r.data.dump() << "\n";
    } else {
      std::cout << "add_fn 失败 [" << r.code << "]: " << r.msg << "\n";
    }
  }
  {
    mixrauth::Json args = mixrauth::Json::object();
    args["symbol"] = "MIXRAUTH";
    if (auto r = client.call("quote", args)) {
      std::cout << "quote => " << r.data.dump()
                << " | 剩余点数=" << client.session().points << "\n";
    } else {
      std::cout << "quote 失败 [" << r.code << "]: " << r.msg << "\n";
    }
  }

  // 6. 卡密云端 KV 存取（可用于跨设备同步用户配置）
  title("5. 卡密云端数据 KV");
  if (client.setCardData("last_preset", "fast_mode")) {
    if (auto kv = client.getCardData("last_preset")) {
      std::cout << "读取云端配置 last_preset = " << kv.data["last_preset"] << "\n";
    }
  }

  // 7. 资源文件直读内存（自动校验 MD5，不落地磁盘）
  title("6. 资源文件内存加载");
  if (auto list = client.listResources()) {
    std::cout << "可下载资源数: " << list.data.size() << "\n";
    if (!list.data.empty()) {
      std::vector<uint8_t> bytes;
      const std::string& resName = list.data[0].name;
      if (auto dl = client.downloadResourceToMemory(resName, bytes)) {
        std::cout << "内存加载 [" << resName << "] 成功，字节数=" << bytes.size() << " (MD5 已校验)\n";
      } else {
        std::cout << "资源加载失败 [" << dl.code << "]: " << dl.msg << "\n";
      }
    }
  }

  // 8. 心跳保活（正式项目可直接调用 client.startHeartbeat(...) 在后台自动保活）
  title("7. 心跳与安全检测");
  if (auto hb = client.heartbeat()) {
    std::cout << "心跳正常，服务端时间戳=" << hb.data.server_time
              << " | 变量版本=" << hb.data.vars_version << "\n";
  }
  std::string dbg = mixrauth::guard::checkAll();
  if (!dbg.empty()) {
    std::cout << "检测到调试器 (" << dbg << ")，上报风险事件...\n";
    client.report("warn", dbg, "demo self-check", false);
  } else {
    std::cout << "环境检测正常（未发现调试器）\n";
  }

  // 9. 退出登录
  title("8. 退出登录");
  client.logout();
  std::cout << "全部演示执行完毕！\n";
  return 0;
}

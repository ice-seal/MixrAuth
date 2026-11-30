/**
 * MixrAuth C++ SDK 极简控制台示例（by MixrNet，单文件全功能演示）
 *
 * 使用方法：
 *   1. 安装好服务端后，把下方 4 个常量改成后台「演示应用 demo」对应的地址、应用标识、公钥和卡密；
 *   2. 编译并运行即可依次体验全部接口，随后自动进入后台心跳保活循环（保持在线以便测试心跳、后台踢下线、封禁/冻结及远程变量热更新）。
 */
#include "mixrauth.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <conio.h>
#include <windows.h>
#endif

// ==================== 只需修改下面 4 行配置 ====================
static const char* kServerUrl = "http://23.80.88.152";
static const char* kAppId = "demo";
static const char* kSignPub = "BHqK98Qr2jD+16wQ0EwnI69lc3dwrgVkCnsKPrsn8aobfVQJLq0lT4jDss9aOOxhjToWsgBaVf7ge7hKk7iYzaI=";
static const char* kCardKey = "DEMO-GQ6T-T2SR-BWDZ-3EGQ";
// ==============================================================

static std::mutex g_io_mu;
static std::atomic<bool> g_running{true};
static std::atomic<bool> g_invalidated{false};

#ifdef _WIN32
static BOOL WINAPI onConsoleCtrl(DWORD ctrlType) {
  if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_BREAK_EVENT || ctrlType == CTRL_CLOSE_EVENT) {
    g_running.store(false);
    return TRUE;
  }
  return FALSE;
}
#endif

static std::string nowClock() {
  std::time_t t = std::time(nullptr);
  std::tm tmBuf{};
#ifdef _WIN32
  localtime_s(&tmBuf, &t);
#else
  localtime_r(&t, &tmBuf);
#endif
  char buf[16]{};
  std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
  return buf;
}

static void title(const char* name) {
  std::cout << "\n========== " << name << " ==========\n";
}

int main() {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCtrlHandler(onConsoleCtrl, TRUE);
#endif

  // 1. 初始化 SDK：直接传入服务端地址、应用标识、公钥、版本号（第 5 参 hwid 留空时在 init 内自动采集本机指纹）
  title("1. 初始化应用配置（硬件指纹 / 心跳间隔 / 解绑扣时 / 试用 / 更新 / 公告）");
  auto init = mixrauth::init(kServerUrl, kAppId, kSignPub, "1.0.0");
  if (!init) {
    std::cout << "初始化失败 [" << init.code << "]: " << init.msg << "\n";
    return 1;
  }
  const auto& info = init.data;
  std::cout << init.msg << " | 本机硬件指纹 (HWID): " << info.hwid << "\n";
  std::cout << "品牌 / 应用: " << info.brand_name << " / " << info.app_name << " (" << info.app_id << ")"
            << " | 状态: " << info.status << (info.frozen ? " [已冻结]" : "") << "\n";
  if (info.status == "maintenance" && !info.maintenance_msg.empty()) {
    std::cout << "维护提示: " << info.maintenance_msg << "\n";
  }
  std::cout << "心跳间隔: " << info.heartbeat_interval << "s"
            << " | 最大解绑: " << (info.max_unbinds < 0 ? "不限" : std::to_string(info.max_unbinds))
            << " | 解绑扣时: " << info.unbind_deduct_hours << " 小时"
            << " | 免费试用: " << (info.trial_enabled ? (std::to_string(info.trial_seconds / 3600) + "h") : "关闭") << "\n";
  std::cout << "最新版本: " << info.update.latest_version
            << " | 需要更新: " << (info.update.has_update ? "是" : "否")
            << " | 有效公告: " << info.announcements.size() << " 条\n";
  for (const auto& a : info.announcements) {
    std::cout << "  - [" << a.type << "] " << a.title << "\n";
  }

  // 2. 查卡：登录/解绑前可先知道状态、剩余时间、免费解绑剩余次数以及下次解绑将扣多少小时
  title("2. 查询卡密状态与解绑扣时规则");
  if (auto q = mixrauth::query(kCardKey)) {
    std::cout << "卡种: " << q.data.card_type
              << " | 状态: " << q.data.status
              << " | 剩余: " << q.data.remainingText()
              << " | 剩余点数: " << (q.data.has_points ? std::to_string(q.data.points) : "非点卡") << "\n";
    std::cout << "已解绑 " << q.data.unbind_count << "/" << q.data.max_unbinds
              << " | 本周期免费解绑剩余: " << q.data.free_unbinds_left
              << " | 下次解绑预计扣时: " << q.data.nextUnbindDeductHours() << " 小时\n";
  } else {
    std::cout << "查卡失败 [" << q.code << "]: " << q.msg << "\n";
  }

  // 3. 卡密登录（自动绑定本机硬件码并拉取远程变量）
  title("3. 卡密登录 & 远程变量");
  auto login = mixrauth::login(kCardKey);
  if (!login) {
    std::cout << "登录失败 [" << login.code << "]: " << login.msg << "\n";
    return 1;
  }
  std::cout << login.msg << "！卡种=" << login.data.card_type
            << " | 剩余=" << login.data.remainingText()
            << " | 到期=" << login.data.expireText()
            << " | 心跳间隔=" << login.data.heartbeat_interval << "s\n";
  std::cout << "远程变量 hello = " << mixrauth::var("hello", "(未配置)") << "\n";
  std::cout << "远程变量 api_url = " << mixrauth::var("api_url", "(未配置)") << "\n";

  // 4. 调用服务端云函数（核心算法放服务端，防止本地逆向）
  title("4. 调用云函数（免费 add_fn & 扣点 quote）");
  {
    mixrauth::Json args = mixrauth::Json::object();
    args["a"] = 18;
    args["b"] = 24;
    if (auto r = mixrauth::call("add_fn", args)) {
      std::cout << "add_fn(18, 24) => " << r.data.dump() << "\n";
    } else {
      std::cout << "add_fn 失败 [" << r.code << "]: " << r.msg << "\n";
    }
  }
  {
    mixrauth::Json args = mixrauth::Json::object();
    args["symbol"] = "MIXRAUTH";
    if (auto r = mixrauth::call("quote", args)) {
      std::cout << "quote => " << r.data.dump()
                << " | 剩余点数=" << mixrauth::session().points << "\n";
    } else {
      std::cout << "quote 失败 [" << r.code << "]: " << r.msg << "\n";
    }
  }

  // 5. 卡密云端 KV 存取（可用于跨设备同步用户配置）
  title("5. 卡密云端数据 KV");
  if (mixrauth::setCardData("last_preset", "fast_mode")) {
    if (auto kv = mixrauth::getCardData("last_preset")) {
      std::cout << "读取云端配置 last_preset = " << kv.data["last_preset"] << "\n";
    }
  }

  // 6. 资源文件直读内存（自动校验 MD5，不落地磁盘）
  title("6. 资源文件内存加载");
  if (auto list = mixrauth::listResources()) {
    std::cout << "可下载资源数: " << list.data.size() << "\n";
    if (!list.data.empty()) {
      std::vector<uint8_t> bytes;
      const std::string& resName = list.data[0].name;
      if (auto dl = mixrauth::downloadResourceToMemory(resName, bytes)) {
        std::cout << "内存加载 [" << resName << "] " << dl.msg << "，字节数=" << bytes.size() << " (MD5 已校验)\n";
      } else {
        std::cout << "资源加载失败 [" << dl.code << "]: " << dl.msg << "\n";
      }
    }
  }

  // 7. 环境安全检测
  title("7. 环境安全检测");
  std::string dbg = mixrauth::guard::checkAll();
  if (!dbg.empty()) {
    std::cout << "检测到调试器 (" << dbg << ")，上报风险事件...\n";
    mixrauth::report("warn", dbg, "demo self-check", false);
  } else {
    std::cout << "环境检测正常（未发现调试器）\n";
  }

  // 8. 启动后台心跳保活循环（间隔由服务端下发，修改后台「应用管理 -> 设置」后下一跳自动动态生效）
  title("8. 持续在线心跳保活");
  std::atomic<int> beatCount{0};
  std::atomic<int> lastHbInterval{login.data.heartbeat_interval};
  std::atomic<int64_t> lastVarsVersion{login.data.vars_version};

  auto printHeartbeat = [&](const mixrauth::Result<mixrauth::SessionInfo>& hb, const char* tag) {
    std::lock_guard<std::mutex> lk(g_io_mu);
    if (hb) {
      int n = ++beatCount;
      std::cout << "[" << nowClock() << "] " << tag << " #" << n << " " << hb.msg
                << " | 间隔=" << hb.data.heartbeat_interval << "s"
                << " | 剩余=" << hb.data.remainingText()
                << (hb.data.has_points ? (" | 剩余点数=" + std::to_string(hb.data.points)) : "")
                << " | 变量版本=" << hb.data.vars_version
                << " | 服务端时间=" << mixrauth::formatTime(hb.data.server_time) << "\n";
      int prevIv = lastHbInterval.exchange(hb.data.heartbeat_interval);
      if (hb.data.heartbeat_interval != prevIv) {
        std::cout << "  ↳ 检测到服务端心跳间隔变更（" << prevIv << "s -> " << hb.data.heartbeat_interval
                  << "s），下一跳起自动生效\n";
      }
      int64_t prevVer = lastVarsVersion.exchange(hb.data.vars_version);
      if (hb.data.vars_version != prevVer) {
        std::cout << "  ↳ 检测到远程变量热更新（v" << prevVer << " -> v" << hb.data.vars_version << "）：\n";
        for (const auto& kv : hb.data.vars) {
          std::cout << "      " << kv.first << " = " << kv.second << "\n";
        }
      }
    } else if (hb.code == mixrauth::ERR_NETWORK) {
      std::cout << "[" << nowClock() << "] " << tag << " 网络波动（将在下个周期重试）: " << hb.msg << "\n";
    }
  };

  std::cout << "已保持在线状态，当前心跳间隔 " << login.data.heartbeat_interval
            << " 秒（由服务端下发；在后台「应用管理 -> 设置」修改后，下一跳自动热生效）。\n";
  std::cout << "现在可以打开管理后台「在线会话」查看本机在线记录，或测试踢下线 / 封禁 / 冻结 / 热更新远程变量。\n";
  std::cout << "快捷键：[h] 立即发送一次心跳  |  [v] 查看当前远程变量  |  [q / Esc / Ctrl+C] 主动下线并退出\n\n";

  mixrauth::startHeartbeat(
      [](int code, const std::string& msg) {
        std::lock_guard<std::mutex> lk(g_io_mu);
        std::cout << "\n[" << nowClock() << "] 会话已失效 [" << code << "]: " << msg << "\n";
        std::cout << "心跳保活自动停止，客户端退出。\n";
        g_invalidated.store(true);
        g_running.store(false);
      },
      0,  // 传 0 表示完全跟随服务端下发的 heartbeat_interval（支持运行期动态热更新）
      [&](const mixrauth::Result<mixrauth::SessionInfo>& hb) {
        printHeartbeat(hb, "定时心跳");
      });

  while (g_running.load()) {
#ifdef _WIN32
    if (_kbhit()) {
      int ch = _getch();
      if (ch == 'q' || ch == 'Q' || ch == 27) {
        g_running.store(false);
        break;
      } else if (ch == 'h' || ch == 'H') {
        auto hb = mixrauth::heartbeat();
        if (hb || hb.code == mixrauth::ERR_NETWORK) {
          printHeartbeat(hb, "手动心跳");
        } else {
          std::lock_guard<std::mutex> lk(g_io_mu);
          std::cout << "[" << nowClock() << "] 手动心跳失败 [" << hb.code << "]: " << hb.msg << "\n";
          g_invalidated.store(true);
          g_running.store(false);
          break;
        }
      } else if (ch == 'v' || ch == 'V') {
        auto s = mixrauth::session();
        std::lock_guard<std::mutex> lk(g_io_mu);
        std::cout << "[" << nowClock() << "] 当前远程变量 (v" << s.vars_version << "):\n";
        if (s.vars.empty()) {
          std::cout << "  (空)\n";
        } else {
          for (const auto& kv : s.vars) {
            std::cout << "  " << kv.first << " = " << kv.second << "\n";
          }
        }
      }
    }
#endif
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
  }

  mixrauth::stopHeartbeat();
  if (!g_invalidated.load() && mixrauth::isLoggedIn()) {
    title("9. 主动退出登录");
    auto lo = mixrauth::logout();
    std::cout << lo.msg << "，退出程序。\n";
  }
  return g_invalidated.load() ? 2 : 0;
}

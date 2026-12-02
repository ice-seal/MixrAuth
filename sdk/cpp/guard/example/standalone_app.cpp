/**
 * MixrGuard 独立开箱示例（100% 零授权 SDK 依赖，任意 C++17 Windows 软件可直接照搬）
 *
 * 展示普通商业软件如何仅用 ~10 行宏就一次性获得：
 *   - 启动前 TLS 反调试 + 防 PE 头清零
 *   - 构建后 PE 静态封签（mixr_seal.exe）+ 白盒代码哈希直解字符串（MIXR_SEAL_STR）
 *   - 入口动态解密凭据（MIXR_GUARD_CALL_PROVEN，patch `mov eax, 1; ret` 彻底无效）
 *   - 去中心化无分支受保护函数派发（MIXR_GUARD_RUN_PROTECTED，无单点门控、无 Jcc）
 *   - 加密防篡改变量（SealedVar<T>）+ 零误报防环回 IP 劫持 + 后台工作线程防杀死
 */

#include "../mixrguard.hpp"

#include <cstdio>
#include <cstring>

using namespace mixr::guard;

/* ==================== 第 1 步：全局 1 行初始化 ==================== */
MIXR_GUARD_BOOTSTRAP("Acme Technologies Inc.", "Acme Studio Pro", "legal@acme-soft.com")

/* 加密且自动绑定 .text 静态封签与线程活性的敏感业务状态 */
static SealedVar<int> g_license_level;

/* ==================== 开发者自己的业务函数（零样板） ==================== */

/* 示例 1：把你自己的授权/校验函数升级为防 `return 1` 入口动态解密函数（只需加 2 行宏） */
MIXR_GUARD_NOINLINE static bool verify_my_own_license(const char* serial, MIXR_GUARD_PROVEN_PARAM) {
  MIXR_GUARD_FUNC_ENTRY(2u); /* 入口动态解掩码（绑定 .text 分片 2） */

  /* 模拟开发者自己的任意校验逻辑（完全不依赖任何外部 SDK） */
  auto expected = MIXR_SEAL_STR(0u, "ACME-PRO-2026");
  if (!serial || std::strcmp(serial, expected.c_str()) != 0) {
    return false;
  }

  /* 校验真正通过后，用业务派生证明解锁调用方凭据 */
  MIXR_GUARD_FUNC_COMMIT(0xA1B2C3D4E5F60718ULL);
  return true;
}

/* 示例 2：核心付费功能 + 被篡改/盗版时的静默降级回退桩（无需手写任何门控代码） */
MIXR_GUARD_NOINLINE static int run_premium_compute(int a, int b) {
  auto tag = MIXR_SEAL_STR(1u, "PREMIUM_ENGINE_V1");
  bool ok  = false;
  int  lv  = MIXR_GUARD_LOAD(g_license_level, 3u, &ok);
  if (!ok || lv < 1 || tag.c_str()[0] != 'P') return -1;
  return (a + b) * lv;
}

MIXR_GUARD_NOINLINE static int run_degraded_fallback(int /*a*/, int /*b*/) {
  return -999; /* 静默降级或返回无效结果，不暴露任何检测落点 */
}

/* 示例 3：开发者自己的任意后台线程（2 行接入防杀死/防挂起，杀线程即令全盘状态无分支失真） */
static volatile LONG g_worker_stop = 0;

static DWORD WINAPI my_background_worker(LPVOID /*param*/) {
  MIXR_GUARD_WORKER_BOOT(); /* 1 行写入启动证明并隐藏本线程防调试 */
  while (InterlockedCompareExchange(&g_worker_stop, 0, 0) == 0) {
    MIXR_GUARD_WORKER_PULSE(); /* 1 行周期打卡 */
    Sleep(200);
  }
  return 0;
}

/* ==================== main()：极简 3 行启动防破解 ==================== */

int main(int argc, char** argv) {
  const bool expect_tamper = (argc >= 2 && std::strcmp(argv[1], "--expect-tamper") == 0);

  /* 第 2 步：注册要看护的函数/服务端点并 1 行启动引擎 */
  MIXR_GUARD_WATCH_FN(&verify_my_own_license);
  MIXR_GUARD_WATCH_FN(&run_premium_compute);
  MIXR_GUARD_PROTECT_ENDPOINT("https://203.0.113.99"); /* 零误报防环回 IP 别名劫持（不扫无关端口） */

  GuardConfig cfg{};
  cfg.policy               = POLICY_BALANCED; /* 面向大众商业软件零误杀推荐档位 */
  cfg.harden_on_start      = !expect_tamper;
  cfg.enable_watchdog      = true;
  cfg.watchdog_interval_ms = 500u;
  cfg.exit_on_enforce      = false; /* 演示模式手动检查结果 */
  MIXR_GUARD_START_CFG(cfg);

  /* 若本程序被静态篡改 .text 1 字节后在 --expect-tamper 模式运行，验证白盒直解与无分支派发自动失效 */
  if (expect_tamper) {
    constexpr uint32_t kExpectedSerialHash = hash::fnv1a_32("ACME-PRO-2026");
    int  r = MIXR_GUARD_RUN_PROTECTED(0u, &run_premium_compute, &run_degraded_fallback, 10, 20);
    auto s = MIXR_SEAL_STR(0u, "ACME-PRO-2026");
    MIXR_GUARD_STOP();
    if (r == -999 && hash::fnv1a_32_rt(s.c_str()) != kExpectedSerialHash) {
      std::printf("STANDALONE_TAMPER_CAUGHT_OK\n");
      return 0;
    }
    std::fprintf(stderr, "Expected tamper to trigger fallback & corrupt MIXR_SEAL_STR (r=%d)\n", r);
    return 1;
  }

  /* 启动开发者自己的后台工作线程并绑定防杀死互锁 */
  MIXR_GUARD_WORKER_ENABLE(5000ULL, 2000ULL);
  HANDLE worker = CreateThread(nullptr, 0u, &my_background_worker, nullptr, 0u, nullptr);
  Sleep(50);

  /* 第 3 步：调用受保护的授权校验与付费功能（全程零样板、零单点门控） */
  auto demo_input = MIXR_STR("ACME-PRO-2026"); /* 真实软件中来自用户输入/配置文件 */
  bool authed     = MIXR_GUARD_CALL_PROVEN(&verify_my_own_license, 0xA1B2C3D4E5F60718ULL, demo_input.c_str());
  if (!authed) {
    std::fprintf(stderr, "Auth check unexpectedly failed on clean binary\n");
    InterlockedExchange(&g_worker_stop, 1);
    if (worker) { WaitForSingleObject(worker, 2000u); CloseHandle(worker); }
    MIXR_GUARD_STOP();
    return 1;
  }

  g_license_level.store(3);
  int val = MIXR_GUARD_RUN_PROTECTED(1u, &run_premium_compute, &run_degraded_fallback, 10, 20);

  InterlockedExchange(&g_worker_stop, 1);
  if (worker) {
    WaitForSingleObject(worker, 2000u);
    CloseHandle(worker);
  }
  MIXR_GUARD_WORKER_DISABLE();
  MIXR_GUARD_STOP();

  if (val != 90) {
    std::fprintf(stderr, "Unexpected compute result: %d (expected 90)\n", val);
    return 1;
  }
  std::printf("STANDALONE_OK val=%d\n", val);
  return 0;
}

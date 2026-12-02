# MixrGuard — 独立 C++17 Windows 防破解模块

**Header-Only · 零第三方依赖 · 零额外 `.lib` 链接 · 零杀软误报 · 完全独立于授权 SDK**

任意 Windows C++17 软件（桌面 GUI、Qt/ImGui、控制台工具、商业插件、游戏客户端等）只需将整个 `guard/` 目录复制到自己工程中，包含 `#include "guard/mixrguard.hpp"`，即可在 **5~10 行代码** 内接入完整的商用级运行时防破解能力，无需引入 `mixrauth` 或任何外部库。

---

## 模块结构

| 头文件 | 职责 |
| --- | --- |
| `mixrguard.hpp` | 唯一对外聚合入口（包含下方全部组件与 `GuardEngine`） |
| `guard_engine.hpp` | **开箱即用运行时引擎 `GuardEngine`**（一键封装内核加固、TLS 执行证明、隐藏守护线程、函数/API 监控、双向线程互锁与随机延迟处置） |
| `process_hardening.hpp` | Windows 内核级缓解策略（`SetProcessMitigationPolicy`、禁止当前目录 DLL 加载、进程 DACL 防 `OpenProcess` 内存读写） |
| `obf_string.hpp` | 编译期滚动随机密钥字符串加密 `MIXR_STR` / `MIXR_WSTR`（RAII 析构自动擦除栈内存，`.rdata` 零明文） |
| `api_resolver.hpp` | 动态加密解析系统 DLL 导出 API（不进 IAT，自动核验模块位于 `System32/SysWOW64` 防 DLL 劫持） |
| `opaque_mba.hpp` | MBA 算术混淆 + 环境绑定不透明谓词（`MIXR_OPAQUE_EQ` / `MIXR_OPAQUE_TRUE`） |
| `protected_mem.hpp` | 动态随机掩码 + MAC 完整性校验容器 `ProtectedValue<T>` / `ProtectedBytes<N>`（抗 CE 扫描与改内存） |
| `anti_debug.hpp` | 直接内联 PEB（`BeingDebugged`/`NtGlobalFlag`/`ProcessHeap`）、`NtQueryInformationProcess` 三项、内核调试器、全线程 `DR0-DR3` 硬件断点、`PAGE_GUARD`、SEH 句柄陷阱、`KUSER_SHARED_DATA + __rdtsc` 双时钟与 `ThreadHideFromDebugger` 反向核验 |
| `anti_hook.hpp` | 函数头 Inline Hook 检测、**全 `.text` 写时复制（CoW）批扫描**（即使改完还原仍留痕捕获）、系统 API 磁盘原件只读比对、IAT 合法性、防变速时钟、调用者 `_ReturnAddress()` 校验、线程起始地址审计与 Manual-Map 扫描 |
| `anti_tooling.hpp` | 只读枚举 `\\.\pipe\*` 捕获 AI-MCP（CE-MCP / IDA-MCP / Frida）桥接管道、已加载注入模块审计、分析驱动与工具进程探针 |
| `anti_ai.hpp` | 可选合规商业版权 / EULA / 标准 PE `VS_VERSION_INFO` 元数据宏（`MIXR_GUARD_PE_VERSION_INFO` / `MIXR_GUARD_AI_DRM_NOTICE` / `MIXR_GUARD_AI_SEAL`，无提示词痕迹，杀软零误报） |
| `binary_seal.hpp` | **构建后 PE 静态完整性封签 + 白盒密钥直解字符串 (`MIXR_SEAL_STR`) + 去中心化多点内联分片互检**（配合 `tools/mixr_seal.cpp` 给 `.text` 8 分片 + PE EntryPoint/TLS 目录 RVA 加密封签；静态/动态改 1 字节即令关键字符串无需 `Jcc` 直接解成乱码） |
| `anti_net.hpp` | **零误报网络劫持检测**（动态调 `iphlpapi.dll!GetIpAddrTable` / `ws2_32.dll!getaddrinfo`，专打环回 IP 别名劫持与 hosts 重定向 mock server，不扫第三方端口、本地开发地址自动豁免） |
| `obf_flow.hpp` | **抗静态反汇编结构混淆、入口动态解密凭据与主动蜜罐**（CFG 兼容间接加密调用 `MIXR_OBF_CALL`、无分支密钥派发槽 `KeyedDispatchEntry`、入口动态解密凭据 `EntryReceipt` 防 `return 1`、封签耦合控制流平坦化 `MIXR_CFF_SEAL_SELECT`、主动蜜罐 `HoneyTrapU64`） |

---

## 5 分钟快速接入

### 1. 复制目录并启用 C++17
将 `guard/` 整个文件夹复制到你的项目包含目录即可，无需链接额外 `.lib`。推荐 Release 开启：
- MSVC 编译：`/std:c++17 /O2 /guard:cf`
- MSVC 链接：`/GUARD:CF /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT`

> **Debug 友好**：在 `_DEBUG` 构建下，`MIXR_GUARD_ENABLED` 默认为 `0`，侵入式反调试与进程限制自动退让，不干扰 VS F5 本地调试；`Release` 自动全量生效。

### 2. 最小接入示例（纯独立软件，不依赖任何授权 SDK）

```cpp
#include "guard/mixrguard.hpp"

using namespace mixr::guard;

// [可选，推荐] 放在主程序单个 .cpp 全局作用域：
// 注册 main() 前的 TLS 反调试抢跑探针，并内置“防 PE 头清零 TLS 目录”证明
MIXR_GUARD_INSTALL_TLS()

static GuardEngine          g_guard;
static ProtectedValue<int>  g_vip_level; // 受完整性摘要耦合保护的敏感业务状态

static bool check_license_core() {
  // 你的核心授权/校验逻辑...
  return true;
}

static void on_threat_detected(uint32_t flags, const char* reason, void* /*ud*/) {
  // 首次命中威胁时静默回调（锁外调用，可安全上报到你自己的风控日志/后端/mixrauth_report）
  (void)flags;
  (void)reason;
}

static void on_enforce_exit(uint32_t /*flags*/, void* /*ud*/) {
  // 随机延迟窗口到期前执行业务清理（如擦除密钥、释放句柄），返回后引擎按配置退出进程
  g_vip_level.set(0, 0ULL);
}

int main() {
  // 1. 注册你需要重点看护的自有业务函数与关键系统 API（API 名称编译期与运行期全程密文）
  g_guard.watch_function(&check_license_core);
  MIXR_GUARD_WATCH_SYS_API(g_guard, L"ws2_32.dll", "WSASend");

  // 2. 启动防破解引擎（自动完成内核加固 + 主线程隐藏 + TLS 证明核验 + 隐藏后台守护线程）
  GuardConfig cfg{};
  cfg.policy               = POLICY_BALANCED; // 桌面通用软件推荐 BALANCED；高对抗可选 STRICT / PARANOID
  cfg.watchdog_interval_ms = 2000u;           // 后台静默巡检周期（毫秒）
  cfg.min_enforce_delay_ms = 4000ULL;         // 随机延迟静默处置窗口下限
  cfg.max_enforce_delay_ms = 10000ULL;        // 随机延迟静默处置窗口上限
  cfg.on_threat            = on_threat_detected;
  cfg.on_enforce           = on_enforce_exit;
  g_guard.start(cfg);

  // 3. 把业务敏感变量绑定到引擎的代码完整性基线摘要（一旦 .text 被 patch，读取静默返回无效）
  if (check_license_core()) {
    g_vip_level.set(1, g_guard.baseline_digest());
  }

  // 4. 在核心业务入口 1 行门控检查（自动查调用者返回地址 + 守护线程活性 + .text CoW + 全线程硬件断点）
  uint64_t live_digest = 0ULL;
  if (!MIXR_GUARD_GATE(g_guard, &live_digest)) {
    return 2;
  }
  bool ok = false;
  if (!MIXR_OPAQUE_TRUE(g_vip_level.get_with_integrity(live_digest, &ok) == 1 && ok)) {
    return 2;
  }

  // 5. 正常退出时停止守护线程
  g_guard.stop();
  return 0;
}
```

### 3. 如果你的软件有后台工作/心跳线程（可选：双向存活互锁）

如果你的软件本身有定时心跳线程或核心工作线程，只需接入 2 行即可开启**守护线程 ↔ 业务线程双向互锁**（挂起或 patch 任意一方都会被另一方立刻抓获）：

```cpp
// 启动业务/心跳线程前启用外部线程监控（允许最大打卡间隔，如 120 秒）
g_guard.enable_peer_watchdog(120000ULL);

// 在业务/心跳线程入口隐藏自身，并在每次健康周期打卡：
void my_worker_loop() {
  g_guard.hide_current_thread();
  while (running) {
    if (do_heartbeat_ok()) {
      // 刷新自身存活戳，同时反向核验守护线程是否仍活跃
      g_guard.peer_ping();
    }
    Sleep(30000);
  }
}
```

### 4. 可选：合规商业版权 / EULA 与标准 PE 版本资源（`anti_ai.hpp`）

可在资源文件（`.rc`）、主程序全局作用域与核心函数内接入纯自然、合规的商业版权与 17 U.S.C. 1201 / 软件保护条例技术保护元数据（不含恶意特征词、不出现“AI / CTF”等露馅喊话、避免 `.example` 测试域名，杀软零误报）：

```rc
// app.rc（写入标准 Windows PE .rsrc 节 VS_VERSION_INFO）
#include "guard/anti_ai.hpp"
MIXR_GUARD_PE_VERSION_INFO(1, 0, 0, 108, "1.0.0.108",
                           "Acme Technologies Inc.", "Acme Studio Pro",
                           "Acme Studio Pro Commercial Desktop Client",
                           "AcmeStudioPro.exe", "2024-2026", "legal@acme-soft.com")
```

```cpp
// main.cpp 全局作用域（在 .rdata 写入 UTF-8 + UTF-16LE 双份标准商业版权与 EULA 声明）
MIXR_GUARD_AI_DRM_NOTICE("Acme Technologies Inc.", "Acme Studio Pro", "legal@acme-soft.com")

bool check_license_core() {
  MIXR_GUARD_AI_SEAL(); // 运行期永不执行，仅在反编译伪代码中保留简洁的商业模块版权标识
  // ...
}
```

### 5. 抗静态 Patch 与去中心化门控（封死“静态改字节导出新 EXE”与“单点门控”）

```cpp
// 1. 全局作用域声明构建后封签槽（Release 强制校验 mixr_seal.exe 封签，Debug 自动放行）
#ifdef _DEBUG
MIXR_GUARD_DEFINE_SEAL(false)
#else
MIXR_GUARD_DEFINE_SEAL(true)
#endif

// 2. 启动时注册受保护远端端点（防环回 IP 别名劫持 mock.py，绝不扫无关端口）与主动蜜罐
static flow::HoneyTrapU64 g_decoy_vip(0ULL);
MIXR_GUARD_WATCH_ENDPOINT(g_guard, "https://api.yourcompany.com");
g_guard.watch_honey_trap(&g_decoy_vip);

// 3. 在每个业务函数内部使用去中心化多态内联门控（每个函数不同 site_id 与 .text 分片 0..7，无单点校验函数）
uint64_t live_digest = 0ULL;
MIXR_GUARD_INLINE_GATE(g_guard, 0x2101u, 1u, &live_digest);

// 4. Release 构建后执行一行零依赖封签（tools/mixr_seal.cpp）：
//    mixr_seal.exe YourApp.exe
```

---

## 档位选型建议

| 场景 | 推荐 `cfg.policy` | `cfg.harden` 强力选项 |
| --- | --- | --- |
| 普通面向大众的桌面商业软件（含插件/第三方未签名 DLL） | `POLICY_BALANCED` | 默认即可（`prohibit_dynamic_code = false`, `microsoft_signed_only = false`） |
| 含 JS / Lua / .NET JIT 的软件 | `POLICY_BALANCED` 或 `POLICY_STRICT` | `prohibit_dynamic_code = false`（勿禁用 JIT 所需的动态代码页） |
| 纯原生 C++ 商业工具 / 高对抗软件（如计算器/交易客户端/无第三方未签名 DLL） | `POLICY_STRICT` 或 `POLICY_PARANOID` | 可开启 `prohibit_dynamic_code = true`、`microsoft_signed_only = true` |

> **提示**：`POLICY_PARANOID` 会扫描本机分析工具进程与驱动；如果你的目标用户群体包含开发者或系统运维，建议使用 `POLICY_BALANCED` 或 `POLICY_STRICT`（仅针对本进程调试器、篡改、注入与 AI-MCP 管道，对普通工具进程零误伤）。

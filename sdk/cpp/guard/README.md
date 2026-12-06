# MixrGuard — 独立即插即用 C++17 Windows 防破解模块

**Header-Only · 零授权 SDK 绑定 · 零第三方 `.lib` · 零杀软误报 · 拿到手 3 步直接接入任意软件**

任意 Windows C++17 软件（控制台 / Win32 / Qt / ImGui / 游戏 / 工业桌面端 / 商业插件）只需复制 `guard/` 目录（以及可选的构建后封签工具 `tools/mixr_seal.cpp`），**不依赖 `mixrauth` 或任何外部库**，写不到 10 行宏即可获得全套白盒防破解能力。

完整零 SDK 独立可编译示例见 [example/standalone_app.cpp](example/standalone_app.cpp) 与 Visual Studio 工程 [../vs/mixrguard_standalone.vcxproj](../vs/mixrguard_standalone.vcxproj)（已包含在 [../vs/MixrAuth.sln](../vs/MixrAuth.sln) 中，打开即可生成运行）。

---

## 拿到手 3 步直接用（零样板代码）

### 第 1 步：复制目录并开启 C++17
将 `guard/` 目录复制到你的工程包含目录（如需防“静态改 EXE 导出破解版”，一并复制 `tools/mixr_seal.cpp`）。推荐 Release 编译链接选项：
- 编译：`/std:c++17 /O2 /guard:cf`
- 链接：`/GUARD:CF /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT`

> **Debug 零干扰**：`_DEBUG` 构建下 `MIXR_GUARD_ENABLED` 默认为 `0`，反调试、白盒封签与进程限制自动退让，VS F5 正常下断点调试；`Release` 自动全量生效。

### 第 2 步：在你的代码中接入 5 个一键原语（支持多 `.cpp` 工程）

```cpp
#include "guard/mixrguard.hpp"
using namespace mixr::guard;

// 1) 主程序任意单个 .cpp 全局作用域写 1 行：
//    自动完成 TLS 启动前反调试 + 静态封签槽 + 商业版权元数据（如不需要版权串可用 MIXR_GUARD_BOOTSTRAP_MINIMAL()）
MIXR_GUARD_BOOTSTRAP("Your Company Inc.", "Your App Pro", "legal@yourcompany.com")

// 2) 白盒加密变量（自动绑定 .text 静态封签与线程活性，CE 改内存/静态改 1 字节自动静默失效）
static SealedVar<int> g_vip_level;

// 3) 保护你的授权/核心判断函数不被 `mov eax, 1; ret` 跳过（仅加 2 行宏）：
bool check_my_license(const char* serial, MIXR_GUARD_PROVEN_PARAM) {
  MIXR_GUARD_FUNC_ENTRY(2); // 入口动态解掩码，绑定 .text 分片 2
  auto secret = MIXR_SEAL_STR(0, "MY-PRO-KEY"); // 白盒由实时 .text 哈希直解，改 1 字节直接解成乱码（0 Jcc）
  if (!serial || strcmp(serial, secret.c_str()) != 0) return false;
  MIXR_GUARD_FUNC_COMMIT(0xA1B2C3D4ULL); // 真实完成后解锁凭据
  return true;
}

// 4) 核心业务函数 + 篡改时的静默降级桩：
int my_vip_compute(int a, int b) {
  bool ok = false;
  int  lv = MIXR_GUARD_LOAD(g_vip_level, 3, &ok);
  return ok ? (a + b) * lv : -1;
}
int my_degraded_stub(int, int) { return -1; }

int main(int argc, char** argv) {
  // 启动防破解引擎（内核加固 + 隐藏主线程 + 静态封签核验 + 自动内置蜜罐 + 隐藏后台守护线程）
  MIXR_GUARD_WATCH_FN(&check_my_license);
  MIXR_GUARD_WATCH_FN(&my_vip_compute);
  MIXR_GUARD_PROTECT_ENDPOINT("https://api.yourcompany.com"); // [可选] 零误报防环回 IP 别名 / hosts 劫持
  MIXR_GUARD_START();

  // 混淆间接调用 + 验证入口动态解密凭据（把 check_my_license 入口 patch 为 return true 彻底无效）
  const char* user_serial = (argc > 1) ? argv[1] : ""; // 来自用户输入、命令行或配置文件
  if (MIXR_GUARD_CALL_PROVEN(&check_my_license, 0xA1B2C3D4ULL, user_serial)) {
    g_vip_level.store(3);
    // 1 行去中心化多态内联门控 + 无分支密钥派发（无单点函数、无 0F 8x 门控远跳）
    int res = MIXR_GUARD_RUN_PROTECTED(1, &my_vip_compute, &my_degraded_stub, 10, 20);
    (void)res;
  }

  MIXR_GUARD_STOP();
  return 0;
}
```

### 第 3 步：Release 构建后执行 1 行封签（封死静态 Patch 导出新 EXE）
在 Visual Studio 工程属性 `PostBuildEvent`（仅 Release 配置）加上一行命令：
```bat
mixr_seal.exe "$(TargetPath)"
```
> 建议每个商业产品使用自己的专属构建密钥：编译时加 `-DMIXR_GUARD_SEAL_KEY=0x你的64位随机十六进制ULL`，封签时传入 `mixr_seal.exe YourApp.exe --key 0x同上`。

---

## 按需扩展能力（全部零 SDK 依赖）

### 1. 绑定任意后台工作/心跳线程（防杀死、防挂起）
如果你的软件有自己的心跳线程、定时任务或游戏主循环，加 3 行即可让**杀线程 = 全盘 `SealedVar` 与 `MIXR_GUARD_RUN_PROTECTED` 自动无分支失真**：
```cpp
MIXR_GUARD_WORKER_ENABLE(15000ULL, 3000ULL); // 允许最大心跳间隔 15s，启动握手宽限 3s
// 后台线程函数内部：
DWORD WINAPI my_worker(LPVOID) {
  MIXR_GUARD_WORKER_BOOT();       // 入口写入启动证明 + 隐藏本线程防调试
  while (running) {
    MIXR_GUARD_WORKER_PULSE();    // 周期刷新活性戳
    Sleep(2000);
  }
  return 0;
}
```

### 2. 自定义告警上报与处置策略（对接任意你自己的日志/风控后端）
```cpp
GuardConfig cfg{};
cfg.policy               = POLICY_BALANCED; // 大众桌面软件零误杀推荐；高对抗可选 STRICT / PARANOID
cfg.min_enforce_delay_ms = 4000ULL;         // 随机延迟静默毒化窗口，打断逆向与 AI 试错定位
cfg.max_enforce_delay_ms = 10000ULL;
cfg.on_threat  = [](uint32_t flags, const char* reason, void*) { /* 上报到你自己的后端 */ };
cfg.on_enforce = [](uint32_t flags, void*) { g_vip_level.clear(); /* 延迟到期清理后退出 */ };
MIXR_GUARD_START_CFG(cfg);
```

### 3. 标准 PE `VS_VERSION_INFO` 版本资源（2 行 `.rc`）
```rc
#include "guard/anti_ai.hpp"
MIXR_GUARD_PE_VERSION_INFO(1, 0, 0, 1, "1.0.0.1", "Your Company Inc.", "Your App Pro",
                           "Your App Commercial Client", "YourApp.exe", "2024-2026", "legal@yourcompany.com")
```

### 4. 高级白盒与控制流原语（按需选用）
- `MIXR_SEAL_STR_EX(slice_idx, "text", fault_mask)`：白盒 `.text` 哈希直解字符串并叠加额外故障掩码；
- `MIXR_OBF_CALL(fn, salt)`：CFG 兼容加密间接调用，斩断 IDA 静态调用图；
- `MIXR_CFF_BEGIN / CASE / SELECT / SEAL_SELECT / END`：MBA 乱序控制流平坦化状态机；
- `flow::KeyedDispatchEntry<FnPtr>` / `flow::EntryReceipt` / `flow::HoneyTrapU64`：底层可组合白盒原语。

---

## 模块头文件一览

| 文件 | 职责 |
| --- | --- |
| `mixrguard.hpp` | 唯一对外聚合总头（包含全部模块与 `guard_easy.hpp`） |
| `guard_easy.hpp` | **开箱即用一键接入层**（`MIXR_GUARD_BOOTSTRAP` / `START` / `SealedVar` / `RUN_PROTECTED` / `CALL_PROVEN` / `WORKER_*`） |
| `guard_engine.hpp` | 运行时引擎 `GuardEngine`（内核加固、TLS 证明、隐藏守护线程、四态多态无锁内联门控、静默延迟毒化与通用工作线程活性耦合） |
| `binary_seal.hpp` | 构建后 PE 静态完整性封签 + 白盒密钥直解字符串 `MIXR_SEAL_STR`（配合 `tools/mixr_seal.cpp`，覆盖 `.text` 8 分片 + ASLR 无关 EntryPoint/TLS RVA） |
| `obf_flow.hpp` | 抗静态反汇编结构混淆（`MIXR_OBF_CALL`、`KeyedDispatchEntry`、`EntryReceipt`、`MIXR_CFF_SEAL_SELECT`、`HoneyTrapU64`） |
| `anti_net.hpp` | 零误报防环回 IP 别名 / hosts 劫持（动态调 `iphlpapi.dll` / `ws2_32.dll`，不扫第三方端口、本地开发地址自动豁免） |
| `anti_debug.hpp` | 直接内联 PEB、`NtQueryInformationProcess`、内核调试器、全线程 `DR0-DR3`、`PAGE_GUARD`、SEH 陷阱、无分支双时钟与 `ThreadHideFromDebugger` 反向核验 |
| `anti_hook.hpp` | 函数头检测、全 `.text` 写时复制（CoW）批扫、系统 API 磁盘原件只读比对、IAT 审计、防变速时钟、调用者来源与 Manual-Map 扫描 |
| `anti_tooling.hpp` | 只读枚举 `\\.\pipe\*` 捕获 AI-MCP 桥接管道、注入模块审计，以及可选强力档驱动/进程探针 |
| `process_hardening.hpp` | Windows 内核缓解策略（`SetProcessMitigationPolicy`、禁用当前目录 DLL 搜索、进程 DACL 收紧） |
| `obf_string.hpp` / `api_resolver.hpp` / `opaque_mba.hpp` / `protected_mem.hpp` | 编译期滚动加密字符串、System32 动态解析（零敏感 IAT）、无分支 MBA 谓词与随机掩码 MAC 内存容器 |
| `anti_ai.hpp` | 合规商业版权 / EULA 与标准 PE `VS_VERSION_INFO` 元数据宏（零杀软误报） |

---

## 档位选型建议

| 场景 | 推荐 `cfg.policy` | `cfg.harden` 选项 |
| --- | --- | --- |
| 普通面向大众的桌面商业软件（含插件/第三方未签名 DLL） | `POLICY_BALANCED` | 默认即可（`prohibit_dynamic_code = false`, `microsoft_signed_only = false`） |
| 含 JS / Lua / .NET JIT 的软件 | `POLICY_BALANCED` 或 `POLICY_STRICT` | `prohibit_dynamic_code = false` |
| 纯原生 C++ 商业工具 / 高对抗客户端 | `POLICY_STRICT` 或 `POLICY_PARANOID` | 可开启 `prohibit_dynamic_code = true`、`microsoft_signed_only = true` |

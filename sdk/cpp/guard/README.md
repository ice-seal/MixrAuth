# MixrGuard — 独立 Windows C++17 防破解加固模块

`MixrGuard` 是一套 **Header-Only（纯头文件）、零第三方依赖、与 `mixrauth` 验证 SDK 双向零依赖** 的 Windows C++17 防破解模块，供开发者直接嵌入自己的业务代码与授权调用点。

- **彻底解耦**：不依赖 `mixrauth.h` / `mixrauth.cpp`，也不额外链接 `bcrypt.lib` / `winhttp.lib` / `psapi.lib`（仅依赖默认 `kernel32.lib`）；
- **杀软友好**：全程仅采用只读验证、微软官方 `SetProcessMitigationPolicy` 内核缓解与内核只读共享页 `KUSER_SHARED_DATA`，**绝不覆写 `ntdll.dll`，绝不分配 RWX Syscall Shellcode**；
- **防单点爆破**：纯头文件 + `__forceinline` + 逐调用点编译期随机种子，将暗桩分散编译进业务函数内部，无单一 `check()` 入口可供一刀切 NOP；
- **开发调试友好**：`_DEBUG` 模式下默认关闭侵入式防护（`MIXR_GUARD_ENABLED=0`），Release 自动开启（也可在 `#include` 前 `#define MIXR_GUARD_ENABLED 1` 手动控制）。

---

## 模块文件一览

既可一键 `#include "guard/mixrguard.hpp"`，也可按需单独引入单个子头文件：

| 文件 | 防御维度 | 核心能力 |
| --- | --- | --- |
| `guard_common.hpp` | 公共底座 | 硬实锤/软告警双层威胁位掩码、FNV-1a、安全擦除、只读 `KUSER_SHARED_DATA` 时钟与熵源 |
| `obf_string.hpp` | 防静态 / AI-IDA MCP | `MIXR_STR` / `MIXR_WSTR` 编译期随机密钥字符串加密 + RAII 栈擦除（`/O2` 下 `.rdata` 零明文） |
| `api_resolver.hpp` | 防静态 / 防 DLL 劫持 | `MIXR_RESOLVE_SYS_API` / `MIXR_LOAD_SYS_API` 隐藏敏感 API 导入 + `System32/SysWOW64` 路径核验 |
| `opaque_mba.hpp` | 防单字节爆破 / 符号执行 | MBA 混合布尔算术 + 环境绑定不透明谓词（`MIXR_OPAQUE_EQ` / `MIXR_OPAQUE_TRUE`） |
| `protected_mem.hpp` | 防 CE 内存扫描 / 改值 | `ProtectedValue<T>` / `ProtectedBytes<N>` 动态随机掩码 + 地址绑定 MAC + `rotate()` + 校验值密钥派生耦合 |
| `process_hardening.hpp` | OS 内核级进程加固 | `harden_process()`：`SetProcessMitigationPolicy` + `SetDllDirectoryW(L"")` + 进程 DACL 收紧 |
| `anti_debug.hpp` | 多维动态反调试 | TLS Callback 启动抢跑、PEB、`KdDebuggerEnabled`、NT 三项查询、`ThreadHideFromDebugger` 反向核验、`DR0–DR3`、`PAGE_GUARD`、SEH 句柄陷阱、时序检测 |
| `anti_hook.hpp` | 防 Hook / 防注入 / 代码完整性 | `QueryWorkingSetEx` CoW 改页检测、磁盘原件只读比对、IAT 核验、防 Speedhack 时钟、`MIXR_VERIFY_CALLER_LEGIT()`、线程入口与 Manual-Map 扫描、`CodeRegionGuard` |
| `anti_tooling.hpp` | 防 AI-MCP / 逆向工具 | 只读枚举 `\\.\pipe\*` 捕获 CE/IDA MCP 与 Frida 管道、已加载注入模块审计、可选强力驱动与进程探针 |
| `mixrguard.hpp` | 一键聚合 + 反试错处置 | `InterlockedGuard` 互锁校验链、`DelayedEnforcer` 延迟静默处置器、`format_threat_reason`（加密标签） |

---

## 快速接入示例（保护业务代码 + 松耦合对接 `mixrauth`）

```cpp
#include "mixrauth.h"
#include "guard/mixrguard.hpp"

using namespace mixr::guard;

/* 可选：在 main() 执行前通过 TLS Callback 抢跑一次反调试探针（Release 生效） */
static volatile uint32_t g_early_flags = THREAT_NONE;
static void on_early_threat(uint32_t f) noexcept { g_early_flags |= f; }
MIXR_GUARD_REGISTER_TLS_CALLBACK(on_early_threat)

/* 命中异常时的静默回调：仅在此处按需桥接 mixrauth_report，模块间零耦合 */
static void on_first_threat(uint32_t flags, void* /*ud*/) {
  char reason[128];
  format_threat_reason(flags, reason, sizeof(reason));
  if (mixrauth_is_logged_in()) {
    /* 硬实锤可直接联动服务端封卡（ban_card = 1），软告警仅留痕（ban_card = 0） */
    mixrauth_report(has_hard_threat(flags) ? "report" : "warn", reason, nullptr, has_hard_threat(flags) ? 1 : 0);
  }
}

static int run_paid_feature(InterlockedGuard& guard, ProtectedValue<int>& licensed, uint64_t live_digest) {
  if (MIXR_VERIFY_CALLER_LEGIT() != THREAT_NONE) return -1;
  bool ok = false;
  /* 校验值密钥派生耦合：若 .text 被改字节或命中硬实锤，此处静默解密失败返回 0 */
  int tier = licensed.get_with_integrity(live_digest, &ok);
  if (!MIXR_OPAQUE_TRUE(ok) || !MIXR_OPAQUE_EQ(tier, 1)) return -1;
  licensed.rotate(live_digest);
  return 0;
}

int main() {
  /* 1. 进程启动最开头启用 OS 内核缓解（默认安全档，对常规原生 C++ 零副作用） */
  harden_process();

  /* 2. 用编译期加密隐藏服务端地址与 P-256 公钥（不在 .rdata 留明文） */
  auto url = MIXR_STR("https://auth.example.com");
  auto pub = MIXR_STR("YOUR_P256_PUBLIC_KEY_BASE64");
  MixrAppInfo app{};
  MixrSession sess{};
  if (mixrauth_init(url.c_str(), "demo", pub.c_str(), "1.0.0", "YOUR-HWID", &app) != MIXRAUTH_OK) {
    return 1;
  }

  /* 3. 建立互锁 Guard 基线与延迟静默处置器（随机延迟 5~15 秒后再在本地生效，打断试错定位） */
  InterlockedGuard guard;
  guard.init();
  DelayedEnforcer enforcer(5000ULL, 15000ULL, THREAT_HARD_MASK | THREAT_MCP_PIPE, on_first_threat, nullptr);
  if (g_early_flags != THREAT_NONE) enforcer.record(g_early_flags);

  /* 4. 登录成功并用动态掩码容器绑定代码完整性摘要（CE 扫不到 0/1） */
  ProtectedValue<int> licensed(0, guard.baseline_digest());
  if (MIXR_OPAQUE_EQ(mixrauth_login("YOUR-CARD-KEY", &sess), MIXRAUTH_OK)) {
    licensed.set(1, guard.baseline_digest());
  }

  /* 5. 在业务循环或心跳回调中周期性触发脉冲巡检 */
  uint32_t flags       = THREAT_NONE;
  uint64_t live_digest = guard.pulse(POLICY_BALANCED, &flags);
  enforcer.record(flags);

  if (!enforcer.should_enforce()) {
    run_paid_feature(guard, licensed, live_digest);
  }

  mixrauth_cleanup();
  return 0;
}
```

---

## 档位选择与防误杀指南

- **`POLICY_BALANCED`（推荐默认）**：启用全套反调试、IAT 校验、`.text` 基线、防 Speedhack、线程入口审计、MCP 管道与注入模块审计。**不拦截被合法杀软/显卡 Overlay Hook 的系统 DLL，也不扫描本机普通软件进程**，适合直接发布给终端用户。
- **`POLICY_STRICT`**：追加核心系统 API 的磁盘原件只读比对（`ntdll` / `kernel32`）与 Manual-Map 扫描。系统 DLL Hook 记为软告警 `THREAT_SYS_API_HOOK`，建议默认仅上报风控日志，不直接封卡。
- **`POLICY_PARANOID`**：追加 CE 驱动设备与本机逆向工具进程扫描（仅建议用于高对抗场景的发布版）。
- **`HardenOptions` 强力选项**：
  - `prohibit_dynamic_code = true`：若你的程序**不含** Lua/JS/.NET 等 JIT 引擎，强烈建议开启，可由 Windows 内核直接封死 RWX 跳板与 Shellcode 分配；
  - `microsoft_signed_only = true`：仅当程序不加载任何第三方未微软签名 DLL 时开启。

---

## 与构建工具链 / MixrAuth 服务端的协同建议

`MixrGuard` 负责纯源码层的运行期与编译期防线；若需进一步对抗有耐心的人工 F5 反编译与脱壳重打包，建议叠加：
1. **编译期混淆**：使用基于 LLVM 的 `Polaris-Obfuscator` / `Hikari`（`clang-cl`）对业务核心文件开启控制流平坦化与线性 MBA；
2. **发布加壳/虚拟化**：对调用授权验证的业务胶水函数配合商业虚拟化保护（如 VMProtect）并开启 MSVC 链接器 `/guard:cf /HIGHENTROPYVA /NXCOMPAT`；
3. **MixrAuth 服务端终极防线**：将最终发布（加壳后）EXE 的 SHA-256 录进后台白名单并开启 `integrity_mode = enforce`，同时把核心算法/关键参数放进服务端**云函数 (`mixrauth_call`)** 与**远程变量 (`mixrauth_var`)**。

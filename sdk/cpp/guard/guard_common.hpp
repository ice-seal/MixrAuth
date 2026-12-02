#ifndef MIXR_GUARD_COMMON_HPP
#define MIXR_GUARD_COMMON_HPP

/**
 * MixrGuard 基础公共头（完全独立于 mixrauth，零第三方库依赖）
 * - 提供威胁分级位掩码（硬实锤 vs 软告警）、编译期/运行期 FNV-1a 哈希、
 *   安全内存擦除、只读内核共享页 KUSER_SHARED_DATA 访问与运行期熵源。
 * - 默认在 Release 构建启用完整防护，Debug (_DEBUG) 自动友好退让；
 *   可通过在包含前定义 #define MIXR_GUARD_ENABLED 1 强制在 Debug 下启用测试。
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <intrin.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#ifndef MIXR_GUARD_ENABLED
#  ifdef _DEBUG
#    define MIXR_GUARD_ENABLED 0
#  else
#    define MIXR_GUARD_ENABLED 1
#  endif
#endif

#if defined(_MSC_VER)
#  define MIXR_GUARD_FORCEINLINE __forceinline
#  define MIXR_GUARD_NOINLINE    __declspec(noinline)
#else
#  define MIXR_GUARD_FORCEINLINE __attribute__((always_inline)) inline
#  define MIXR_GUARD_NOINLINE    __attribute__((noinline))
#endif

namespace mixr {
namespace guard {

/* ==================== 威胁分级位掩码 ==================== */
/* 低 16 位为硬实锤（零/极低误报），高 16 位为软告警（可能与杀软/游戏 Overlay/开发工具重叠） */

enum ThreatFlag : uint32_t {
  THREAT_NONE            = 0u,

  /* 硬实锤标志（0x00000001 ~ 0x00008000） */
  THREAT_DEBUGGER_PEB    = 1u << 0,   /* PEB BeingDebugged / NtGlobalFlag / 堆调试标志 */
  THREAT_DEBUGGER_KERNEL = 1u << 1,   /* KUSER_SHARED_DATA KdDebuggerEnabled */
  THREAT_DEBUGGER_NT     = 1u << 2,   /* NtQueryInformationProcess 调试端口/对象/标志 */
  THREAT_HW_BREAKPOINT   = 1u << 3,   /* CPU 调试寄存器 DR0-DR3 / DR7 硬件断点 */
  THREAT_PAGE_GUARD      = 1u << 4,   /* 代码页被施加 PAGE_GUARD（内存断点 / VEH Hook） */
  THREAT_SEH_TRAP        = 1u << 5,   /* 受保护句柄 CloseHandle SEH 异常陷阱触发 */
  THREAT_TIMING_STEP     = 1u << 6,   /* 单步/慢速模拟时序异常 */
  THREAT_CODE_TAMPER     = 1u << 7,   /* 自身函数或代码段字节篡改 / 0xCC / CoW 改页 */
  THREAT_MEM_TAMPER      = 1u << 8,   /* ProtectedValue / ProtectedBytes 内存完整性被破坏 */
  THREAT_IAT_HOOK        = 1u << 9,   /* 主模块 IAT 指针指向非法地址区间 */
  THREAT_DLL_HIJACK      = 1u << 10,  /* 关键系统 DLL 未从 System32/SysWOW64 加载 */
  THREAT_SPEEDHACK       = 1u << 11,  /* Win32 时钟与内核 KUSER_SHARED_DATA 偏差超限 */
  THREAT_FOREIGN_CALLER  = 1u << 12,  /* 返回地址/线程入口落于未背书内存或 Manual-Map */
  THREAT_THREAD_UNHIDDEN = 1u << 13,  /* ThreadHideFromDebugger 反向核验被 Hook 假吞或工作线程失活 */
  THREAT_NET_HIJACK      = 1u << 14,  /* 远端服务器 IP 被绑定到本机网卡/环回别名或 hosts 劫持 */
  THREAT_HONEY_TRIGGERED = 1u << 15,  /* 主动蜜罐诱饵变量被内存扫描器或静态补丁篡改 */
  THREAT_HARD_MASK       = 0x0000FFFFu,

  /* 软告警 / 启发式标志（0x00010000 ~ 0x80000000） */
  THREAT_SYS_API_HOOK    = 1u << 16,  /* 系统 DLL 导出函数头存在 Inline Hook（兼容杀软/Overlay 区分） */
  THREAT_MCP_PIPE        = 1u << 17,  /* 枚举到 CE/IDA MCP 或 Frida 桥接命名管道 */
  THREAT_INJECTED_MODULE = 1u << 18,  /* 本进程加载了已知分析/插桩模块（如 frida/vehdebug） */
  THREAT_TOOL_DRIVER     = 1u << 19,  /* 检测到 CE/分析器内核驱动设备 */
  THREAT_TOOL_PROCESS    = 1u << 20,  /* 本机检测到逆向分析工具进程或窗口（需显式开启） */
  THREAT_SOFT_MASK       = 0xFFFF0000u
};

using ThreatCallback = void (*)(uint32_t flags, void* userdata);

MIXR_GUARD_FORCEINLINE bool has_hard_threat(uint32_t flags) noexcept {
  return (flags & THREAT_HARD_MASK) != 0u;
}

MIXR_GUARD_FORCEINLINE bool has_soft_threat(uint32_t flags) noexcept {
  return (flags & THREAT_SOFT_MASK) != 0u;
}

/* ==================== 安全擦除与编译期屏障 ==================== */

MIXR_GUARD_FORCEINLINE void secure_zero(void* ptr, size_t len) noexcept {
  if (!ptr || len == 0u) return;
  volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
  while (len--) {
    *p++ = 0u;
  }
}

/* 阻止编译器跨此点做常量折叠（仅做轻量 volatile 透传，无额外开销） */
template <typename T>
MIXR_GUARD_FORCEINLINE T opaque_barrier(T val) noexcept {
  volatile T v = val;
  return v;
}

/* ==================== 编译期 / 运行期 FNV-1a 哈希 ==================== */

namespace hash {

constexpr uint32_t kFnv32Offset = 2166136261u;
constexpr uint32_t kFnv32Prime  = 16777619u;
constexpr uint64_t kFnv64Offset = 14695981039346656037ULL;
constexpr uint64_t kFnv64Prime  = 1099511628211ULL;

constexpr char ascii_lower(char c) noexcept {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

constexpr wchar_t ascii_lower_w(wchar_t c) noexcept {
  return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
}

constexpr uint32_t fnv1a_32(const char* s, uint32_t h = kFnv32Offset) noexcept {
  return (!s || *s == '\0')
             ? h
             : fnv1a_32(s + 1, (h ^ static_cast<uint32_t>(static_cast<unsigned char>(*s))) * kFnv32Prime);
}

constexpr uint32_t fnv1a_32_ci(const char* s, uint32_t h = kFnv32Offset) noexcept {
  return (!s || *s == '\0')
             ? h
             : fnv1a_32_ci(s + 1, (h ^ static_cast<uint32_t>(static_cast<unsigned char>(ascii_lower(*s)))) * kFnv32Prime);
}

constexpr uint64_t fnv1a_64(const char* s, uint64_t h = kFnv64Offset) noexcept {
  return (!s || *s == '\0')
             ? h
             : fnv1a_64(s + 1, (h ^ static_cast<uint64_t>(static_cast<unsigned char>(*s))) * kFnv64Prime);
}

MIXR_GUARD_FORCEINLINE uint32_t fnv1a_32_rt(const char* s) noexcept {
  uint32_t h = kFnv32Offset;
  if (!s) return h;
  while (*s) {
    h ^= static_cast<uint32_t>(static_cast<unsigned char>(*s++));
    h *= kFnv32Prime;
  }
  return h;
}

MIXR_GUARD_FORCEINLINE uint32_t fnv1a_32_ci_w(const wchar_t* s, size_t max_chars) noexcept {
  uint32_t h = kFnv32Offset;
  if (!s) return h;
  for (size_t i = 0; i < max_chars && s[i] != L'\0'; ++i) {
    wchar_t c = ascii_lower_w(s[i]);
    h ^= static_cast<uint32_t>(c & 0xFFu);
    h *= kFnv32Prime;
  }
  return h;
}

MIXR_GUARD_FORCEINLINE uint64_t fnv1a_64_bytes(const void* data, size_t len, uint64_t seed = kFnv64Offset) noexcept {
  uint64_t       h = seed;
  const uint8_t* p = static_cast<const uint8_t*>(data);
  if (!p) return h;
  for (size_t i = 0; i < len; ++i) {
    h ^= static_cast<uint64_t>(p[i]);
    h *= kFnv64Prime;
  }
  return h;
}

constexpr uint64_t splitmix64(uint64_t x) noexcept {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31);
}

} /* namespace hash */

/* ==================== 只读内核共享页 KUSER_SHARED_DATA (0x7FFE0000) ==================== */
/* Windows x86/x64 跨版本固定只读用户态映射，纯内存读指令，不走 Win32 API，无法被 API Hook 拦截 */

namespace kuser {

constexpr uintptr_t kSharedBase             = static_cast<uintptr_t>(0x7FFE0000u);
constexpr size_t    kOffTickCountMultiplier = 0x0004u; /* ULONG */
constexpr size_t    kOffInterruptTime       = 0x0008u; /* KSYSTEM_TIME (Low, High1, High2) */
constexpr size_t    kOffNtMajorVersion      = 0x026Cu; /* ULONG */
constexpr size_t    kOffKdDebuggerEnabled   = 0x02D4u; /* BOOLEAN */
constexpr size_t    kOffTickCount           = 0x0320u; /* KSYSTEM_TIME (64-bit TickCountQuad) */

struct KSystemTimeMini {
  uint32_t low_part;
  int32_t  high1_time;
  int32_t  high2_time;
};

/* 读取 KSYSTEM_TIME（100ns 单位单调中断时间）：x64 下 8 字节对齐单指令原子读，消除固定循环跳转特征 */
MIXR_GUARD_FORCEINLINE uint64_t interrupt_time_100ns() noexcept {
#if defined(_WIN64)
  return *reinterpret_cast<const volatile uint64_t*>(kSharedBase + kOffInterruptTime);
#else
  const volatile KSystemTimeMini* kt =
      reinterpret_cast<const volatile KSystemTimeMini*>(kSharedBase + kOffInterruptTime);
  for (int guard = 0; guard < 16; ++guard) {
    int32_t  h1 = kt->high1_time;
    uint32_t lo = kt->low_part;
    int32_t  h2 = kt->high2_time;
    if (h1 == h2) {
      return (static_cast<uint64_t>(static_cast<uint32_t>(h1)) << 32) | static_cast<uint64_t>(lo);
    }
  }
  return (static_cast<uint64_t>(static_cast<uint32_t>(kt->high1_time)) << 32) | static_cast<uint64_t>(kt->low_part);
#endif
}

/* 内核单调中断时钟（毫秒） */
MIXR_GUARD_FORCEINLINE uint64_t interrupt_time_ms() noexcept {
  return interrupt_time_100ns() / 10000ULL;
}

/* 与 GetTickCount64() 完全同源的内核单调毫秒计数（绕过 GetTickCount64 API Hook，x64 原子单读无循环特征） */
MIXR_GUARD_FORCEINLINE uint64_t tick_count_ms() noexcept {
  const volatile uint32_t* mult_ptr =
      reinterpret_cast<const volatile uint32_t*>(kSharedBase + kOffTickCountMultiplier);
  uint64_t mult  = static_cast<uint64_t>(*mult_ptr);
  uint64_t ticks = 0ULL;
#if defined(_WIN64)
  ticks = *reinterpret_cast<const volatile uint64_t*>(kSharedBase + kOffTickCount);
#else
  const volatile KSystemTimeMini* tc =
      reinterpret_cast<const volatile KSystemTimeMini*>(kSharedBase + kOffTickCount);
  for (int guard = 0; guard < 16; ++guard) {
    int32_t  h1 = tc->high1_time;
    uint32_t lo = tc->low_part;
    int32_t  h2 = tc->high2_time;
    if (h1 == h2) {
      ticks = (static_cast<uint64_t>(static_cast<uint32_t>(h1)) << 32) | static_cast<uint64_t>(lo);
      break;
    }
  }
#endif
  /* 与 Windows kernelbase!GetTickCount64 算法一致：((ticks * mult) >> 24)，拆高低 32 位防 64 位乘法溢出 */
  uint64_t lo_part = (ticks & 0xFFFFFFFFULL) * mult;
  uint64_t hi_part = (ticks >> 32) * mult;
  return (hi_part << 8) + (lo_part >> 24);
}

MIXR_GUARD_FORCEINLINE uint32_t tick_multiplier() noexcept {
  return *reinterpret_cast<const volatile uint32_t*>(kSharedBase + kOffTickCountMultiplier);
}

MIXR_GUARD_FORCEINLINE uint32_t nt_major_version() noexcept {
  return *reinterpret_cast<const volatile uint32_t*>(kSharedBase + kOffNtMajorVersion);
}

MIXR_GUARD_FORCEINLINE uint8_t kd_debugger_enabled() noexcept {
  return *reinterpret_cast<const volatile uint8_t*>(kSharedBase + kOffKdDebuggerEnabled);
}

} /* namespace kuser */

/* ==================== 零外部库依赖的运行期随机熵源 ==================== */

namespace detail {

inline volatile LONG64& entropy_counter() noexcept {
  static volatile LONG64 counter = 0;
  return counter;
}

} /* namespace detail */

MIXR_GUARD_FORCEINLINE uint64_t runtime_random_u64() noexcept {
  uint64_t seq = static_cast<uint64_t>(InterlockedIncrement64(&detail::entropy_counter()));
  uint64_t tsc = static_cast<uint64_t>(__rdtsc());
  uint64_t it  = kuser::interrupt_time_100ns();
  uint64_t stk = reinterpret_cast<uintptr_t>(&seq);
  uint64_t pid = (static_cast<uint64_t>(GetCurrentProcessId()) << 32) ^ static_cast<uint64_t>(GetCurrentThreadId());

  uint64_t x = hash::splitmix64(tsc ^ (seq * 0xD6E8FEB86659FD93ULL));
  x ^= hash::splitmix64(it ^ stk);
  x = hash::splitmix64(x ^ pid);
  /* 保证结果非零且具高汉明熵，避免退化为恒等掩码 */
  return (x == 0ULL) ? 0xA5A5F0F09E3779B9ULL : x;
}

} /* namespace guard */
} /* namespace mixr */

#endif /* MIXR_GUARD_COMMON_HPP */

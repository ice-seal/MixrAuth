#ifndef MIXR_GUARD_ANTI_DEBUG_HPP
#define MIXR_GUARD_ANTI_DEBUG_HPP

/**
 * 维度 3（多维原生反调试，零静态敏感 IAT 导入、零杀软误报）：
 * - Win32 调试检测（动态加密解析 IsDebuggerPresent / CheckRemoteDebuggerPresent，不进 IAT）；
 * - 只读内核共享页 KUSER_SHARED_DATA.KdDebuggerEnabled 检测活跃内核调试器；
 * - NT 原生三项查询（NtQueryInformationProcess: DebugPort / DebugObjectHandle / DebugFlags）；
 * - ThreadHideFromDebugger (0x11) + NtQueryInformationThread 反向核验（抓 Hook 假吞）；
 * - 硬件断点检查（CONTEXT_DEBUG_REGISTERS: DR0-DR3 / DR7，专抓 CE 硬件断点与 VEH Hook）；
 * - PAGE_GUARD 页保护检测（抓内存断点与页保护型 VEH Hook）；
 * - 受保护句柄 CloseHandle SEH 异常陷阱（纯只读无副作用）；
 * - 保守阈值单步时序差检测（防虚拟机/高负载误报）；
 * - 可选 TLS Callback 宏（MIXR_GUARD_TLS_CALLBACK），在 main() 之前完成启动期抢跑探针。
 */

#include "guard_common.hpp"
#include "obf_string.hpp"
#include "api_resolver.hpp"

#include <tlhelp32.h>

namespace mixr {
namespace guard {
namespace debug {

namespace detail {

using PfnIsDebuggerPresent           = BOOL(WINAPI*)(void);
using PfnCheckRemoteDebuggerPresent  = BOOL(WINAPI*)(HANDLE, PBOOL);
using PfnGetThreadContext            = BOOL(WINAPI*)(HANDLE, LPCONTEXT);
using PfnOpenThread                  = HANDLE(WINAPI*)(DWORD, BOOL, DWORD);
using PfnCreateToolhelp32Snapshot    = HANDLE(WINAPI*)(DWORD, DWORD);
using PfnThread32First               = BOOL(WINAPI*)(HANDLE, LPTHREADENTRY32);
using PfnThread32Next                = BOOL(WINAPI*)(HANDLE, LPTHREADENTRY32);
using PfnSetHandleInformation        = BOOL(WINAPI*)(HANDLE, DWORD, DWORD);
using PfnCloseHandle                 = BOOL(WINAPI*)(HANDLE);
using PfnNtQueryInformationProcess   = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
using PfnNtSetInformationThread      = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG);
using PfnNtQueryInformationThread    = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);

constexpr ULONG kProcessDebugPort         = 7u;
constexpr ULONG kProcessDebugObjectHandle = 30u;
constexpr ULONG kProcessDebugFlags        = 31u;
constexpr ULONG kThreadHideFromDebugger   = 17u; /* 0x11 */
constexpr LONG  kStatusSuccess            = 0;

/* 纯 POD 参数无 C++ 析构对象的 SEH 隔离函数，兼容 MSVC /EHsc 编译 */
MIXR_GUARD_NOINLINE inline int seh_close_protected_handle_trapped(PfnCloseHandle pClose, HANDLE h) noexcept {
  int trapped = 0;
  __try {
    (void)pClose(h);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    trapped = 1;
  }
  return trapped;
}

/* 直接内联读取 PEB.BeingDebugged / NtGlobalFlag / ProcessHeap 调试标志（零 Win32 API 调用，抗 API Hook） */
MIXR_GUARD_NOINLINE inline uint32_t seh_check_peb_inline(uint32_t nt_major) noexcept {
  uint32_t hit = 0u;
  __try {
#if defined(_M_X64) || defined(_WIN64)
    const uint8_t* peb = reinterpret_cast<const uint8_t*>(__readgsqword(0x60));
    if (peb) {
      if (peb[0x02] != 0u) hit |= 1u;
      uint32_t nt_global = *reinterpret_cast<const uint32_t*>(peb + 0xBC);
      if ((nt_global & 0x70u) != 0u) hit |= 2u;
      if (nt_major >= 6u) {
        const uint8_t* heap = *reinterpret_cast<const uint8_t* const*>(peb + 0x30);
        if (heap) {
          uint32_t heap_flags = *reinterpret_cast<const uint32_t*>(heap + 0x70);
          uint32_t force_flags = *reinterpret_cast<const uint32_t*>(heap + 0x74);
          if ((heap_flags & 0x40000060u) != 0u || force_flags != 0u) hit |= 4u;
        }
      }
    }
#elif defined(_M_IX86)
    const uint8_t* peb = reinterpret_cast<const uint8_t*>(__readfsdword(0x30));
    if (peb) {
      if (peb[0x02] != 0u) hit |= 1u;
      uint32_t nt_global = *reinterpret_cast<const uint32_t*>(peb + 0x68);
      if ((nt_global & 0x70u) != 0u) hit |= 2u;
      if (nt_major >= 6u) {
        const uint8_t* heap = *reinterpret_cast<const uint8_t* const*>(peb + 0x18);
        if (heap) {
          uint32_t heap_flags = *reinterpret_cast<const uint32_t*>(heap + 0x40);
          uint32_t force_flags = *reinterpret_cast<const uint32_t*>(heap + 0x44);
          if ((heap_flags & 0x40000060u) != 0u || force_flags != 0u) hit |= 4u;
        }
      }
    }
#else
    (void)nt_major;
#endif
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    hit = 0u;
  }
  return hit;
}

MIXR_GUARD_NOINLINE inline const void* probe_code_anchor() noexcept {
  return reinterpret_cast<const void*>(&probe_code_anchor);
}

} /* namespace detail */

/** 1. 基础用户态调试器（直接内联 PEB + 动态 API 双重核验）+ 活跃内核调试器检测 */
MIXR_GUARD_FORCEINLINE uint32_t check_basic() noexcept {
  uint32_t flags = THREAT_NONE;

  /* 零 API 调用直读 PEB（BeingDebugged / NtGlobalFlag / ProcessHeap 调试标志），免疫 IsDebuggerPresent Hook */
  if (detail::seh_check_peb_inline(kuser::nt_major_version()) != 0u) {
    flags |= THREAT_DEBUGGER_PEB;
  }

  auto pIsDbg = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "IsDebuggerPresent", detail::PfnIsDebuggerPresent);
  if (pIsDbg && pIsDbg()) {
    flags |= THREAT_DEBUGGER_PEB;
  }

  auto pRemote = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CheckRemoteDebuggerPresent", detail::PfnCheckRemoteDebuggerPresent);
  if (pRemote) {
    BOOL remote = FALSE;
    if (pRemote(GetCurrentProcess(), &remote) && remote) {
      flags |= THREAT_DEBUGGER_NT;
    }
  }

  /* KdDebuggerEnabled: bit0=启用内核调试，bit1=调试器未连接；仅当启用且已连接时判定 */
  uint8_t kd = kuser::kd_debugger_enabled();
  if ((kd & 0x01u) != 0u && (kd & 0x02u) == 0u) {
    flags |= THREAT_DEBUGGER_KERNEL;
  }

  return flags;
}

/** 2. NT 原生三项调试查询（ProcessDebugPort / ProcessDebugObjectHandle / ProcessDebugFlags） */
MIXR_GUARD_FORCEINLINE uint32_t check_nt_process() noexcept {
  uint32_t flags = THREAT_NONE;
  auto     pNtQip = MIXR_RESOLVE_SYS_API(L"ntdll.dll", "NtQueryInformationProcess", detail::PfnNtQueryInformationProcess);
  if (!pNtQip) return flags;

  HANDLE self = GetCurrentProcess();

  DWORD_PTR debug_port = 0;
  if (pNtQip(self, detail::kProcessDebugPort, &debug_port, static_cast<ULONG>(sizeof(debug_port)), nullptr) ==
          detail::kStatusSuccess &&
      debug_port != 0) {
    flags |= THREAT_DEBUGGER_NT;
  }

  HANDLE debug_obj = nullptr;
  if (pNtQip(self, detail::kProcessDebugObjectHandle, &debug_obj, static_cast<ULONG>(sizeof(debug_obj)), nullptr) ==
          detail::kStatusSuccess &&
      debug_obj != nullptr) {
    flags |= THREAT_DEBUGGER_NT;
    CloseHandle(debug_obj);
  }

  ULONG debug_flags = 1u; /* NoDebugInherit: 正常进程为 1，被调试为 0 */
  if (pNtQip(self, detail::kProcessDebugFlags, &debug_flags, static_cast<ULONG>(sizeof(debug_flags)), nullptr) ==
          detail::kStatusSuccess &&
      debug_flags == 0u) {
    flags |= THREAT_DEBUGGER_NT;
  }

  return flags;
}

/** 3. CPU 调试寄存器（DR0-DR3 / DR7）硬件断点检测（单线程） */
MIXR_GUARD_FORCEINLINE uint32_t check_hardware_breakpoints(HANDLE thread = GetCurrentThread()) noexcept {
  auto pGetCtx = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "GetThreadContext", detail::PfnGetThreadContext);
  if (!pGetCtx) return THREAT_NONE;

  CONTEXT ctx{};
  ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
  if (!pGetCtx(thread, &ctx)) return THREAT_NONE;

  if (ctx.Dr0 != 0 || ctx.Dr1 != 0 || ctx.Dr2 != 0 || ctx.Dr3 != 0 || (ctx.Dr7 & 0xFFu) != 0) {
    return THREAT_HW_BREAKPOINT;
  }
  return THREAT_NONE;
}

/** 3b. 全进程线程硬件断点扫描（捕获挂在主线程/心跳线程/守护线程任意线程上的 DR0-DR3，无需挂起线程防死锁） */
MIXR_GUARD_NOINLINE inline uint32_t check_all_threads_hardware_breakpoints() noexcept {
  if (check_hardware_breakpoints(GetCurrentThread()) != THREAT_NONE) {
    return THREAT_HW_BREAKPOINT;
  }

  auto pSnap  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CreateToolhelp32Snapshot", detail::PfnCreateToolhelp32Snapshot);
  auto pFirst = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "Thread32First", detail::PfnThread32First);
  auto pNext  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "Thread32Next", detail::PfnThread32Next);
  auto pOpen  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "OpenThread", detail::PfnOpenThread);
  auto pClose = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CloseHandle", detail::PfnCloseHandle);
  if (!pSnap || !pFirst || !pNext || !pOpen || !pClose) return THREAT_NONE;

  HANDLE snap = pSnap(TH32CS_SNAPTHREAD, 0u);
  if (snap == INVALID_HANDLE_VALUE || !snap) return THREAT_NONE;

  DWORD self_pid = GetCurrentProcessId();
  DWORD self_tid = GetCurrentThreadId();
  THREADENTRY32 te{};
  te.dwSize = sizeof(te);
  uint32_t found = THREAT_NONE;

  if (pFirst(snap, &te)) {
    do {
      if (te.dwSize >= offsetof(THREADENTRY32, th32OwnerProcessID) + sizeof(te.th32OwnerProcessID) &&
          te.th32OwnerProcessID == self_pid && te.th32ThreadID != self_tid) {
        HANDLE ht = pOpen(THREAD_GET_CONTEXT, FALSE, te.th32ThreadID);
        if (ht) {
          if (check_hardware_breakpoints(ht) != THREAT_NONE) {
            found = THREAT_HW_BREAKPOINT;
          }
          pClose(ht);
          if (found != THREAT_NONE) break;
        }
      }
      te.dwSize = sizeof(te);
    } while (pNext(snap, &te));
  }

  pClose(snap);
  return found;
}

/** 4. 代码页 PAGE_GUARD 检测（抓内存断点与页保护型 VEH Hook） */
MIXR_GUARD_FORCEINLINE uint32_t check_page_guard(const void* addr = nullptr) noexcept {
  const void* target = addr ? addr : detail::probe_code_anchor();
  MEMORY_BASIC_INFORMATION mbi{};
  if (VirtualQuery(target, &mbi, sizeof(mbi)) == 0u) {
    return THREAT_NONE;
  }
  if ((mbi.Protect & PAGE_GUARD) != 0u) {
    return THREAT_PAGE_GUARD;
  }
  return THREAT_NONE;
}

/** 5. 受保护句柄 CloseHandle SEH 异常陷阱（正常无异常，调试器附加下抛 STATUS_HANDLE_NOT_CLOSABLE） */
MIXR_GUARD_FORCEINLINE uint32_t check_protected_handle_trap() noexcept {
  auto pSetInfo = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "SetHandleInformation", detail::PfnSetHandleInformation);
  auto pClose   = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CloseHandle", detail::PfnCloseHandle);
  if (!pSetInfo || !pClose) return THREAT_NONE;

  HANDLE hEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (!hEvt) return THREAT_NONE;

  uint32_t flags = THREAT_NONE;
  if (pSetInfo(hEvt, HANDLE_FLAG_PROTECT_FROM_CLOSE, HANDLE_FLAG_PROTECT_FROM_CLOSE)) {
    if (detail::seh_close_protected_handle_trapped(pClose, hEvt) != 0) {
      flags |= THREAT_SEH_TRAP;
    }
    pSetInfo(hEvt, HANDLE_FLAG_PROTECT_FROM_CLOSE, 0u);
  }
  pClose(hEvt);
  return flags;
}

/**
 * 6. 对指定线程施加 ThreadHideFromDebugger 并反向查询核验是否被 Hook 假吞。
 * 注意：仅在 MIXR_GUARD_ENABLED==1 时默认执行（避免 Debug 下使 VS 无法调试该线程）。
 * 返回 THREAT_NONE 表示正常或跳过，返回 THREAT_THREAD_UNHIDDEN 表示隐藏请求被拦截假吞。
 */
MIXR_GUARD_FORCEINLINE uint32_t hide_thread_from_debugger(
    HANDLE thread         = GetCurrentThread(),
    bool*  out_hidden     = nullptr,
    bool   force_in_debug = false) noexcept {
  if (out_hidden) *out_hidden = false;

#if !MIXR_GUARD_ENABLED
  if (!force_in_debug) {
    return THREAT_NONE;
  }
#else
  (void)force_in_debug;
#endif

  auto pNtSet = MIXR_RESOLVE_SYS_API(L"ntdll.dll", "NtSetInformationThread", detail::PfnNtSetInformationThread);
  if (!pNtSet) return THREAT_NONE;

  LONG st = pNtSet(thread, detail::kThreadHideFromDebugger, nullptr, 0u);
  if (st != detail::kStatusSuccess) {
    return THREAT_NONE;
  }

  /* 反向查询确认内核隐藏标志确实置位（防范 User-mode Hook 伪造 STATUS_SUCCESS） */
  auto pNtQuery = MIXR_RESOLVE_SYS_API(L"ntdll.dll", "NtQueryInformationThread", detail::PfnNtQueryInformationThread);
  if (pNtQuery) {
    BOOLEAN is_hidden = FALSE;
    LONG    qst       = pNtQuery(
        thread,
        detail::kThreadHideFromDebugger,
        &is_hidden,
        static_cast<ULONG>(sizeof(is_hidden)),
        nullptr);
    if (qst == detail::kStatusSuccess) {
      if (is_hidden) {
        if (out_hidden) *out_hidden = true;
        return THREAT_NONE;
      }
      return THREAT_THREAD_UNHIDDEN;
    }
  }

  if (out_hidden) *out_hidden = true;
  return THREAT_NONE;
}

/**
 * 7. 保守阈值单步时序差检测（纯无分支位算术，消除固定 jnz/jz/ja 跳转特征）。
 * 纯算术短循环正常耗时 < 1ms，默认阈值 250ms 以杜绝虚拟机与高 CPU 负载误报，
 * 仅捕获人工单步跟踪或极慢指令级模拟。
 */
MIXR_GUARD_FORCEINLINE uint32_t check_timing_step(uint64_t max_ms = 250ULL) noexcept {
  uint64_t t0   = kuser::interrupt_time_100ns();
  uint64_t tsc0 = static_cast<uint64_t>(__rdtsc());
  uint64_t acc  = opaque_barrier(t0 ^ tsc0 ^ 0x9E3779B97F4A7C15ULL);
  for (int i = 0; i < 1024; ++i) {
    acc = hash::splitmix64(acc ^ static_cast<uint64_t>(i));
  }
  volatile uint64_t sink = acc;
  (void)sink;
  uint64_t tsc1      = static_cast<uint64_t>(__rdtsc());
  uint64_t t1        = kuser::interrupt_time_100ns();
  uint64_t dt_100ns  = t1 - t0;
  uint64_t dt_tsc    = tsc1 - tsc0;
  uint64_t max_100ns = max_ms * 10000ULL;
  /* 纯无分支溢出/超限检测：任一项倒退或超限均使对应差值最高位（bit 63）置 1 */
  uint64_t bad_bit = (dt_100ns >> 63) | (dt_tsc >> 63) |
                     ((max_100ns - dt_100ns) >> 63) |
                     ((800000000ULL - dt_tsc) >> 63);
  uint32_t mask    = 0u - static_cast<uint32_t>(bad_bit & 1ULL);
  return mask & THREAT_TIMING_STEP;
}

/** 聚合执行全部反调试检测，返回命中的 ThreatFlag 位掩码 */
MIXR_GUARD_FORCEINLINE uint32_t scan_all(
    const void* guarded_code_addr = nullptr,
    bool        include_timing    = true,
    bool        force_in_debug    = false,
    bool        scan_all_threads  = true) noexcept {
#if !MIXR_GUARD_ENABLED
  if (!force_in_debug) {
    (void)guarded_code_addr;
    (void)include_timing;
    (void)scan_all_threads;
    return THREAT_NONE;
  }
#else
  (void)force_in_debug;
#endif

  uint32_t flags = THREAT_NONE;
  flags |= check_basic();
  flags |= check_nt_process();
  flags |= scan_all_threads ? check_all_threads_hardware_breakpoints() : check_hardware_breakpoints();
  flags |= check_page_guard(guarded_code_addr);
  flags |= check_protected_handle_trap();
  if (include_timing) {
    flags |= check_timing_step();
  }
  return flags;
}

} /* namespace debug */
} /* namespace guard */
} /* namespace mixr */

/*
 * 可选 TLS Callback 启动抢跑注册宏（仅 MSVC x64/x86，放进主程序单个 .cpp 文件的全局作用域）：
 * - MIXR_GUARD_REGISTER_TLS_CALLBACK(handler_fn)：在 main() 之前于 DLL_PROCESS_ATTACH 阶段执行反调试扫描，
 *   命中威胁时调用 void handler_fn(uint32_t flags)；
 * - MIXR_GUARD_REGISTER_TLS_PROBE(probe_fn)：在 main() 之前总是回调 void probe_fn(uint32_t flags)（含 0 表示正常）。
 */
#if defined(_MSC_VER)
#  if defined(_WIN64)
#    define MIXR_GUARD_TLS_PRAGMAS(slot_name)                                                                          \
      __pragma(comment(linker, "/INCLUDE:_tls_used"))                                                                  \
      __pragma(comment(linker, "/INCLUDE:" #slot_name))
#  else
#    define MIXR_GUARD_TLS_PRAGMAS(slot_name)                                                                          \
      __pragma(comment(linker, "/INCLUDE:__tls_used"))                                                                 \
      __pragma(comment(linker, "/INCLUDE:_" #slot_name))
#  endif

#  define MIXR_GUARD_REGISTER_TLS_PROBE(probe_fn)                                                                      \
    MIXR_GUARD_TLS_PRAGMAS(_mixr_guard_tls_slot)                                                                       \
    static void NTAPI _mixr_guard_tls_entry(PVOID /*h*/, DWORD reason, PVOID /*res*/) noexcept {                       \
      if (reason == DLL_PROCESS_ATTACH) {                                                                              \
        uint32_t _f = ::mixr::guard::debug::scan_all(nullptr, false, false, false);                                    \
        probe_fn(_f);                                                                                                  \
      }                                                                                                                \
    }                                                                                                                  \
    __pragma(section(".CRT$XLB", long, read))                                                                          \
    extern "C" __declspec(allocate(".CRT$XLB")) const PIMAGE_TLS_CALLBACK _mixr_guard_tls_slot =                       \
        _mixr_guard_tls_entry;

#  define MIXR_GUARD_REGISTER_TLS_CALLBACK(handler_fn)                                                                 \
    MIXR_GUARD_TLS_PRAGMAS(_mixr_guard_tls_slot)                                                                       \
    static void NTAPI _mixr_guard_tls_entry(PVOID /*h*/, DWORD reason, PVOID /*res*/) noexcept {                       \
      if (reason == DLL_PROCESS_ATTACH) {                                                                              \
        uint32_t _f = ::mixr::guard::debug::scan_all(nullptr, false, false, false);                                    \
        if (_f != ::mixr::guard::THREAT_NONE) {                                                                        \
          handler_fn(_f);                                                                                              \
        }                                                                                                              \
      }                                                                                                                \
    }                                                                                                                  \
    __pragma(section(".CRT$XLB", long, read))                                                                          \
    extern "C" __declspec(allocate(".CRT$XLB")) const PIMAGE_TLS_CALLBACK _mixr_guard_tls_slot =                       \
        _mixr_guard_tls_entry;
#endif

#endif /* MIXR_GUARD_ANTI_DEBUG_HPP */

#ifndef MIXR_GUARD_ANTI_TOOLING_HPP
#define MIXR_GUARD_ANTI_TOOLING_HPP

/**
 * 维度 7（AI-MCP 自动化逆向桥接与逆向工具环境探针，全特征串编译期加密、分级防误杀）：
 * - 默认安全档（零阻塞、无需管理员权限、低误报）：
 *     1. scan_mcp_pipes()：只读枚举 \\.\pipe\* 目录项，捕获 ce_mcp / ida_mcp / cheatengine / frida 等桥接命名管道；
 *     2. scan_loaded_modules()：审计当前进程已加载模块名，捕获 frida-agent / vehdebug / scyllahide / titanhide 等注入 DLL；
 * - 可选强力档（默认关闭，接入方按产品场景显式开启，避免开发机误杀）：
 *     3. scan_tool_drivers()：零权限探测常见 CE/内核调试驱动设备对象；
 *     4. scan_tool_processes()：扫描本机运行中的常见逆向/抓包分析进程。
 */

#include "guard_common.hpp"
#include "obf_string.hpp"
#include "api_resolver.hpp"

#include <tlhelp32.h>

namespace mixr {
namespace guard {
namespace tooling {

namespace detail {

using PfnCreateToolhelp32Snapshot = HANDLE(WINAPI*)(DWORD, DWORD);
using PfnModule32FirstW           = BOOL(WINAPI*)(HANDLE, LPMODULEENTRY32W);
using PfnModule32NextW            = BOOL(WINAPI*)(HANDLE, LPMODULEENTRY32W);
using PfnProcess32FirstW          = BOOL(WINAPI*)(HANDLE, LPPROCESSENTRY32W);
using PfnProcess32NextW           = BOOL(WINAPI*)(HANDLE, LPPROCESSENTRY32W);

MIXR_GUARD_FORCEINLINE bool contains_ci_w(const wchar_t* haystack, const wchar_t* needle) noexcept {
  if (!haystack || !needle || needle[0] == L'\0') return false;
  for (const wchar_t* p = haystack; *p != L'\0'; ++p) {
    const wchar_t* h = p;
    const wchar_t* n = needle;
    while (*h != L'\0' && *n != L'\0' && hash::ascii_lower_w(*h) == hash::ascii_lower_w(*n)) {
      ++h;
      ++n;
    }
    if (*n == L'\0') return true;
  }
  return false;
}

MIXR_GUARD_FORCEINLINE bool equals_ci_w(const wchar_t* a, const wchar_t* b) noexcept {
  if (!a || !b) return false;
  while (*a != L'\0' && *b != L'\0') {
    if (hash::ascii_lower_w(*a) != hash::ascii_lower_w(*b)) return false;
    ++a;
    ++b;
  }
  return *a == L'\0' && *b == L'\0';
}

MIXR_GUARD_FORCEINLINE bool device_exists_readonly(const wchar_t* dev_path) noexcept {
  if (!dev_path || !dev_path[0]) return false;
  /* dwDesiredAccess = 0 仅探测内核设备对象是否存在，不请求读写权限 */
  HANDLE h = CreateFileW(dev_path, 0u, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0u, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    CloseHandle(h);
    return true;
  }
  /* 若返回 ERROR_ACCESS_DENIED 也说明设备对象真实存在（只是需要管理员访问） */
  return (GetLastError() == ERROR_ACCESS_DENIED);
}

} /* namespace detail */

/**
 * 1. 只读枚举本机命名管道（\\.\pipe\*），识别 CE MCP / IDA MCP / Frida / 调试桥接管道。
 * 注意：仅调用 FindFirstFileW/FindNextFileW 只读遍历管道名，绝不连接或阻塞任何管道。
 */
inline uint32_t scan_mcp_pipes() noexcept {
  auto            pattern = MIXR_WSTR(L"\\\\.\\pipe\\*");
  WIN32_FIND_DATAW fd{};
  HANDLE          hFind = FindFirstFileW(pattern.c_str(), &fd);
  if (hFind == INVALID_HANDLE_VALUE) return THREAT_NONE;

  auto sig_ce_mcp     = MIXR_WSTR(L"ce_mcp");
  auto sig_ce_mcp2    = MIXR_WSTR(L"cheatengine");
  auto sig_ce_dbg     = MIXR_WSTR(L"cedebug");
  auto sig_ida_mcp    = MIXR_WSTR(L"ida_mcp");
  auto sig_ida_mcp2   = MIXR_WSTR(L"ida-pro-mcp");
  auto sig_frida      = MIXR_WSTR(L"frida");
  auto sig_x64dbg     = MIXR_WSTR(L"x64dbg");

  uint32_t flags = THREAT_NONE;
  do {
    const wchar_t* name = fd.cFileName;
    if (detail::contains_ci_w(name, sig_ce_mcp.c_str()) ||
        detail::contains_ci_w(name, sig_ce_mcp2.c_str()) ||
        detail::contains_ci_w(name, sig_ce_dbg.c_str()) ||
        detail::contains_ci_w(name, sig_ida_mcp.c_str()) ||
        detail::contains_ci_w(name, sig_ida_mcp2.c_str()) ||
        detail::contains_ci_w(name, sig_frida.c_str()) ||
        detail::contains_ci_w(name, sig_x64dbg.c_str())) {
      flags |= THREAT_MCP_PIPE;
      break;
    }
  } while (FindNextFileW(hFind, &fd));

  FindClose(hFind);
  return flags;
}

/**
 * 2. 审计当前进程已加载模块列表，捕获注入的插桩/隐藏调试器/CE 组件 DLL。
 */
inline uint32_t scan_loaded_modules() noexcept {
  auto pSnap  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CreateToolhelp32Snapshot", detail::PfnCreateToolhelp32Snapshot);
  auto pFirst = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "Module32FirstW", detail::PfnModule32FirstW);
  auto pNext  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "Module32NextW", detail::PfnModule32NextW);
  if (!pSnap || !pFirst || !pNext) return THREAT_NONE;

  HANDLE snap = pSnap(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
  if (snap == INVALID_HANDLE_VALUE) return THREAT_NONE;

  auto sig_frida_agent  = MIXR_WSTR(L"frida-agent");
  auto sig_frida_gadget = MIXR_WSTR(L"frida-gadget");
  auto sig_vehdebug     = MIXR_WSTR(L"vehdebug");
  auto sig_scylla       = MIXR_WSTR(L"scyllahide");
  auto sig_titan        = MIXR_WSTR(L"titanhide");
  auto sig_speedhack    = MIXR_WSTR(L"speedhack-");
  auto sig_luaclient    = MIXR_WSTR(L"luaclient-");
  auto sig_dbk          = MIXR_WSTR(L"dbk64");

  MODULEENTRY32W me{};
  me.dwSize      = static_cast<DWORD>(sizeof(me));
  uint32_t flags = THREAT_NONE;

  if (pFirst(snap, &me)) {
    do {
      const wchar_t* m = me.szModule;
      if (detail::contains_ci_w(m, sig_frida_agent.c_str()) ||
          detail::contains_ci_w(m, sig_frida_gadget.c_str()) ||
          detail::contains_ci_w(m, sig_vehdebug.c_str()) ||
          detail::contains_ci_w(m, sig_scylla.c_str()) ||
          detail::contains_ci_w(m, sig_titan.c_str()) ||
          detail::contains_ci_w(m, sig_speedhack.c_str()) ||
          detail::contains_ci_w(m, sig_luaclient.c_str()) ||
          detail::contains_ci_w(m, sig_dbk.c_str())) {
        flags |= THREAT_INJECTED_MODULE;
        break;
      }
      me.dwSize = static_cast<DWORD>(sizeof(me));
    } while (pNext(snap, &me));
  }

  CloseHandle(snap);
  return flags;
}

/**
 * 3. [可选强力档] 检测常见 CE / 调试隐藏器内核驱动设备对象。
 */
inline uint32_t scan_tool_drivers() noexcept {
  auto d1 = MIXR_WSTR(L"\\\\.\\CEDRIVER73");
  auto d2 = MIXR_WSTR(L"\\\\.\\CEDRIVER74");
  auto d3 = MIXR_WSTR(L"\\\\.\\CEDRIVER75");
  auto d4 = MIXR_WSTR(L"\\\\.\\DBKProcList60");
  auto d5 = MIXR_WSTR(L"\\\\.\\TitanHide");

  if (detail::device_exists_readonly(d1.c_str()) ||
      detail::device_exists_readonly(d2.c_str()) ||
      detail::device_exists_readonly(d3.c_str()) ||
      detail::device_exists_readonly(d4.c_str()) ||
      detail::device_exists_readonly(d5.c_str())) {
    return THREAT_TOOL_DRIVER;
  }
  return THREAT_NONE;
}

/**
 * 4. [可选强力档] 扫描本机运行中的常见逆向分析与抓包工具进程（默认不开启，防开发机误杀）。
 */
inline uint32_t scan_tool_processes() noexcept {
  auto pSnap  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CreateToolhelp32Snapshot", detail::PfnCreateToolhelp32Snapshot);
  auto pFirst = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "Process32FirstW", detail::PfnProcess32FirstW);
  auto pNext  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "Process32NextW", detail::PfnProcess32NextW);
  if (!pSnap || !pFirst || !pNext) return THREAT_NONE;

  HANDLE snap = pSnap(TH32CS_SNAPPROCESS, 0u);
  if (snap == INVALID_HANDLE_VALUE) return THREAT_NONE;

  auto p_ce     = MIXR_WSTR(L"cheatengine");
  auto p_ida64  = MIXR_WSTR(L"ida64.exe");
  auto p_ida    = MIXR_WSTR(L"ida.exe");
  auto p_x64dbg = MIXR_WSTR(L"x64dbg.exe");
  auto p_x32dbg = MIXR_WSTR(L"x32dbg.exe");
  auto p_olly   = MIXR_WSTR(L"ollydbg.exe");
  auto p_http   = MIXR_WSTR(L"httpdebugger");
  auto p_fid    = MIXR_WSTR(L"fiddler.exe");
  auto p_cha    = MIXR_WSTR(L"charles.exe");

  PROCESSENTRY32W pe{};
  pe.dwSize      = static_cast<DWORD>(sizeof(pe));
  uint32_t flags = THREAT_NONE;

  if (pFirst(snap, &pe)) {
    do {
      const wchar_t* exe = pe.szExeFile;
      if (detail::contains_ci_w(exe, p_ce.c_str()) ||
          detail::equals_ci_w(exe, p_ida64.c_str()) ||
          detail::equals_ci_w(exe, p_ida.c_str()) ||
          detail::equals_ci_w(exe, p_x64dbg.c_str()) ||
          detail::equals_ci_w(exe, p_x32dbg.c_str()) ||
          detail::equals_ci_w(exe, p_olly.c_str()) ||
          detail::contains_ci_w(exe, p_http.c_str()) ||
          detail::equals_ci_w(exe, p_fid.c_str()) ||
          detail::equals_ci_w(exe, p_cha.c_str())) {
        flags |= THREAT_TOOL_PROCESS;
        break;
      }
      pe.dwSize = static_cast<DWORD>(sizeof(pe));
    } while (pNext(snap, &pe));
  }

  CloseHandle(snap);
  return flags;
}

/** 聚合工具探针：默认仅查安全档（MCP 管道 + 已加载注入模块），include_strong=true 时追加驱动与进程扫描 */
MIXR_GUARD_FORCEINLINE uint32_t scan_all(bool include_strong = false, bool force_in_debug = false) noexcept {
#if !MIXR_GUARD_ENABLED
  if (!force_in_debug) {
    (void)include_strong;
    return THREAT_NONE;
  }
#else
  (void)force_in_debug;
#endif

  uint32_t flags = THREAT_NONE;
  flags |= scan_mcp_pipes();
  flags |= scan_loaded_modules();
  if (include_strong) {
    flags |= scan_tool_drivers();
    flags |= scan_tool_processes();
  }
  return flags;
}

} /* namespace tooling */
} /* namespace guard */
} /* namespace mixr */

#endif /* MIXR_GUARD_ANTI_TOOLING_HPP */

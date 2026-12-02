#ifndef MIXR_GUARD_API_RESOLVER_HPP
#define MIXR_GUARD_API_RESOLVER_HPP

/**
 * 维度 2 / 4（动态延迟解析与防 DLL 劫持校验）：
 * - 通过编译期加密字符串配合标准 Win32 API 动态获取函数指针，
 *   避免敏感目标函数进入静态导入表（IAT）并在 .rdata 中暴露明文名称；
 * - 校验已加载系统 DLL 的真实磁盘路径是否位于系统目录（System32 / SysWOW64），
 *   防范同目录代理 DLL 劫持；
 * - 全程仅使用微软官方公开 Win32 API，兼容 x86 / x64 / ARM64 且杀软友好。
 */

#include "guard_common.hpp"
#include "obf_string.hpp"

namespace mixr {
namespace guard {
namespace api {

namespace detail {

MIXR_GUARD_FORCEINLINE bool starts_with_ci_w(const wchar_t* str, const wchar_t* prefix) noexcept {
  if (!str || !prefix) return false;
  while (*prefix != L'\0') {
    if (*str == L'\0') return false;
    if (hash::ascii_lower_w(*str) != hash::ascii_lower_w(*prefix)) return false;
    ++str;
    ++prefix;
  }
  return true;
}

MIXR_GUARD_FORCEINLINE bool is_path_under_dir_ci(const wchar_t* full_path, const wchar_t* dir) noexcept {
  if (!full_path || !dir || dir[0] == L'\0') return false;
  size_t dir_len = 0;
  while (dir[dir_len] != L'\0') ++dir_len;
  if (!starts_with_ci_w(full_path, dir)) return false;
  if (dir[dir_len - 1] == L'\\' || dir[dir_len - 1] == L'/') return true;
  return full_path[dir_len] == L'\\' || full_path[dir_len] == L'/';
}

/* 兼容 \\?\ 长路径前缀与 \??\ NT 路径前缀的归一化比较 */
MIXR_GUARD_FORCEINLINE const wchar_t* strip_device_prefix(const wchar_t* path) noexcept {
  if (!path) return path;
  if (path[0] == L'\\' && (path[1] == L'\\' || path[1] == L'?') && path[2] == L'?' && path[3] == L'\\') {
    return path + 4;
  }
  return path;
}

} /* namespace detail */

/**
 * 校验指定模块句柄的真实加载路径是否位于系统目录（System32 / SysWOW64）。
 * 若模块尚未加载返回 true（不误报）；若从非系统目录（如程序同目录）加载则返回 false。
 */
MIXR_GUARD_FORCEINLINE bool verify_module_in_system_dir(HMODULE mod) noexcept {
  if (!mod) return true;
  wchar_t mod_path[MAX_PATH * 2];
  DWORD   mod_len = GetModuleFileNameW(mod, mod_path, static_cast<DWORD>(sizeof(mod_path) / sizeof(mod_path[0])));
  if (mod_len == 0u || mod_len >= sizeof(mod_path) / sizeof(mod_path[0])) {
    return false;
  }
  mod_path[mod_len] = L'\0';
  const wchar_t* clean_mod = detail::strip_device_prefix(mod_path);

  wchar_t sys_dir[MAX_PATH];
  UINT    sys_len = GetSystemDirectoryW(sys_dir, MAX_PATH);
  if (sys_len > 0u && sys_len < MAX_PATH) {
    sys_dir[sys_len] = L'\0';
    if (detail::is_path_under_dir_ci(clean_mod, sys_dir)) {
      return true;
    }
  }

  wchar_t wow_dir[MAX_PATH];
  UINT    wow_len = GetSystemWow64DirectoryW(wow_dir, MAX_PATH);
  if (wow_len > 0u && wow_len < MAX_PATH) {
    wow_dir[wow_len] = L'\0';
    if (detail::is_path_under_dir_ci(clean_mod, wow_dir)) {
      return true;
    }
  }

  return false;
}

/**
 * 按模块名校验已加载系统 DLL 的目录归属（若未加载则跳过）。
 */
MIXR_GUARD_FORCEINLINE bool verify_system_dll_path(const wchar_t* dll_name) noexcept {
  if (!dll_name || !dll_name[0]) return true;
  HMODULE mod = GetModuleHandleW(dll_name);
  if (!mod) return true;
  return verify_module_in_system_dir(mod);
}

/**
 * 仅从当前已加载的系统目录模块中解析函数地址（拒绝非系统目录劫持 DLL）。
 */
template <typename FnPtr>
MIXR_GUARD_FORCEINLINE FnPtr resolve_loaded_system_api(
    const wchar_t* dll_name,
    const char*    proc_name,
    bool*          out_hijacked = nullptr) noexcept {
  if (out_hijacked) *out_hijacked = false;
  if (!dll_name || !proc_name) return nullptr;
  HMODULE mod = GetModuleHandleW(dll_name);
  if (!mod) return nullptr;
  if (!verify_module_in_system_dir(mod)) {
    if (out_hijacked) *out_hijacked = true;
    return nullptr;
  }
  FARPROC fp = GetProcAddress(mod, proc_name);
  return reinterpret_cast<FnPtr>(fp);
}

/**
 * 安全加载系统目录下的 DLL（使用 LOAD_LIBRARY_SEARCH_SYSTEM32 防止当前目录劫持）并解析导出函数。
 */
template <typename FnPtr>
MIXR_GUARD_FORCEINLINE FnPtr resolve_system_api(
    const wchar_t* dll_name,
    const char*    proc_name,
    bool*          out_hijacked = nullptr) noexcept {
  if (out_hijacked) *out_hijacked = false;
  if (!dll_name || !proc_name) return nullptr;
  HMODULE mod = GetModuleHandleW(dll_name);
  if (!mod) {
    mod = LoadLibraryExW(dll_name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  }
  if (!mod) return nullptr;
  if (!verify_module_in_system_dir(mod)) {
    if (out_hijacked) *out_hijacked = true;
    return nullptr;
  }
  FARPROC fp = GetProcAddress(mod, proc_name);
  return reinterpret_cast<FnPtr>(fp);
}

} /* namespace api */
} /* namespace guard */
} /* namespace mixr */

/* 便捷宏：模块名与函数名均经编译期加密，既不进 IAT 也不在 .rdata 留明文 */
#define MIXR_RESOLVE_SYS_API(dll_wlit, proc_lit, FnType)                                                               \
  (::mixr::guard::api::resolve_loaded_system_api<FnType>(MIXR_WSTR(dll_wlit).c_str(), MIXR_STR(proc_lit).c_str()))

#define MIXR_LOAD_SYS_API(dll_wlit, proc_lit, FnType)                                                                  \
  (::mixr::guard::api::resolve_system_api<FnType>(MIXR_WSTR(dll_wlit).c_str(), MIXR_STR(proc_lit).c_str()))

#endif /* MIXR_GUARD_API_RESOLVER_HPP */

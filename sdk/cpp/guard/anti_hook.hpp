#ifndef MIXR_GUARD_ANTI_HOOK_HPP
#define MIXR_GUARD_ANTI_HOOK_HPP

/**
 * 维度 4（防 API Hook、防注入与代码完整性，全程纯只读、杀软零误报、零额外 .lib 依赖）：
 * - 函数头 Inline Hook / 0xCC 软断点检测（智能跳过 MSVC 增量链接 ILT 同模块跳板与 ret 后对齐填充）；
 * - 只读映射磁盘原始系统 DLL（SEC_IMAGE + BaseReloc 感知）逐字节比对前 16 字节，绝不覆写 ntdll；
 * - QueryWorkingSetEx 写时复制（CoW）物理页属性检测（抓改页、软断点与 Inline Hook）；
 * - 主模块 IAT 导入表合法区间核验 + 核心系统 DLL 路径防劫持；
 * - ClockWatchdog：直读 KUSER_SHARED_DATA 交叉核验 GetTickCount64()，专克 CE Speedhack；
 * - _ReturnAddress() 调用者来源校验 + 进程线程起始地址审计 + MEM_PRIVATE 隐藏 Manual-Map PE 扫描；
 * - CodeRegionGuard：支持任意函数区间或主模块 .text 代码段运行期哈希基线自检，
 *   并提供 current_digest() 直接对接 ProtectedValue::get_with_integrity 实现校验值密钥派生耦合。
 */

#include "guard_common.hpp"
#include "obf_string.hpp"
#include "api_resolver.hpp"

#include <psapi.h>
#include <tlhelp32.h>

namespace mixr {
namespace guard {
namespace hook {

namespace detail {

using PfnQueryWorkingSetEx         = BOOL(WINAPI*)(HANDLE, PVOID, DWORD);
using PfnCreateToolhelp32Snapshot  = HANDLE(WINAPI*)(DWORD, DWORD);
using PfnThread32First             = BOOL(WINAPI*)(HANDLE, LPTHREADENTRY32);
using PfnThread32Next              = BOOL(WINAPI*)(HANDLE, LPTHREADENTRY32);
using PfnOpenThread                = HANDLE(WINAPI*)(DWORD, BOOL, DWORD);
using PfnNtQueryInformationThread  = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);

constexpr ULONG kThreadQuerySetWin32StartAddress = 9u;
constexpr LONG  kStatusSuccess                   = 0;

MIXR_GUARD_FORCEINLINE bool is_exec_protect(DWORD prot) noexcept {
  DWORD base = prot & 0xFFu;
  return base == PAGE_EXECUTE || base == PAGE_EXECUTE_READ || base == PAGE_EXECUTE_READWRITE ||
         base == PAGE_EXECUTE_WRITECOPY;
}

MIXR_GUARD_FORCEINLINE bool is_readable_protect(DWORD prot) noexcept {
  if ((prot & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) return false;
  DWORD base = prot & 0xFFu;
  return base == PAGE_READONLY || base == PAGE_READWRITE || base == PAGE_WRITECOPY ||
         base == PAGE_EXECUTE_READ || base == PAGE_EXECUTE_READWRITE || base == PAGE_EXECUTE_WRITECOPY;
}

MIXR_GUARD_FORCEINLINE const IMAGE_NT_HEADERS* get_nt_headers(const void* base) noexcept {
  if (!base) return nullptr;
  const auto* dos = static_cast<const IMAGE_DOS_HEADER*>(base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
  if (dos->e_lfanew <= 0 || dos->e_lfanew > 0x100000) return nullptr;
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
      static_cast<const uint8_t*>(base) + static_cast<size_t>(dos->e_lfanew));
  if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
  return nt;
}

MIXR_GUARD_FORCEINLINE bool get_module_range(HMODULE mod, uintptr_t* out_start, uintptr_t* out_end) noexcept {
  const IMAGE_NT_HEADERS* nt = get_nt_headers(mod);
  if (!nt) return false;
  uintptr_t base = reinterpret_cast<uintptr_t>(mod);
  *out_start     = base;
  *out_end       = base + static_cast<uintptr_t>(nt->OptionalHeader.SizeOfImage);
  return (*out_end > *out_start);
}

MIXR_GUARD_FORCEINLINE bool is_addr_in_module_exec_section(HMODULE mod, const void* addr) noexcept {
  const IMAGE_NT_HEADERS* nt = get_nt_headers(mod);
  if (!nt || !addr) return false;
  uintptr_t base = reinterpret_cast<uintptr_t>(mod);
  uintptr_t p    = reinterpret_cast<uintptr_t>(addr);
  if (p < base) return false;
  uintptr_t rva = p - base;

  const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
  for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
    DWORD vsize = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
    if (rva >= sec[i].VirtualAddress && rva < static_cast<uintptr_t>(sec[i].VirtualAddress) + vsize) {
      return (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0u;
    }
  }
  return false;
}

MIXR_GUARD_FORCEINLINE bool is_rva_relocated(const void* img_base, const IMAGE_NT_HEADERS* nt, uintptr_t target_rva) noexcept {
  const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
  if (dir.VirtualAddress == 0u || dir.Size == 0u) return false;
  size_t img_size = nt->OptionalHeader.SizeOfImage;
  if (static_cast<size_t>(dir.VirtualAddress) + dir.Size > img_size) return false;

  const uint8_t* base_bytes = static_cast<const uint8_t*>(img_base);
  size_t         off        = 0u;
  while (off + sizeof(IMAGE_BASE_RELOCATION) <= dir.Size) {
    const auto* blk = reinterpret_cast<const IMAGE_BASE_RELOCATION*>(base_bytes + dir.VirtualAddress + off);
    if (blk->SizeOfBlock < sizeof(IMAGE_BASE_RELOCATION) || off + blk->SizeOfBlock > dir.Size) break;
    size_t          count   = (blk->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(uint16_t);
    const uint16_t* entries = reinterpret_cast<const uint16_t*>(blk + 1);
    for (size_t i = 0; i < count; ++i) {
      uint16_t  type  = static_cast<uint16_t>(entries[i] >> 12);
      uintptr_t r_rva = static_cast<uintptr_t>(blk->VirtualAddress) + (entries[i] & 0x0FFFu);
      if (type == IMAGE_REL_BASED_DIR64) {
        if (target_rva >= r_rva && target_rva < r_rva + 8u) return true;
      } else if (type == IMAGE_REL_BASED_HIGHLOW) {
        if (target_rva >= r_rva && target_rva < r_rva + 4u) return true;
      }
    }
    off += blk->SizeOfBlock;
  }
  return false;
}

MIXR_GUARD_FORCEINLINE bool is_page_relocated(const void* img_base, const IMAGE_NT_HEADERS* nt, uintptr_t page_rva) noexcept {
  const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
  if (dir.VirtualAddress == 0u || dir.Size == 0u) return false;
  size_t img_size = nt->OptionalHeader.SizeOfImage;
  if (static_cast<size_t>(dir.VirtualAddress) + dir.Size > img_size) return false;

  const uint8_t* base_bytes = static_cast<const uint8_t*>(img_base);
  size_t         off        = 0u;
  while (off + sizeof(IMAGE_BASE_RELOCATION) <= dir.Size) {
    const auto* blk = reinterpret_cast<const IMAGE_BASE_RELOCATION*>(base_bytes + dir.VirtualAddress + off);
    if (blk->SizeOfBlock < sizeof(IMAGE_BASE_RELOCATION) || off + blk->SizeOfBlock > dir.Size) break;
    if (static_cast<uintptr_t>(blk->VirtualAddress) == (page_rva & ~static_cast<uintptr_t>(0xFFFu))) {
      size_t          count   = (blk->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(uint16_t);
      const uint16_t* entries = reinterpret_cast<const uint16_t*>(blk + 1);
      for (size_t i = 0; i < count; ++i) {
        uint16_t type = static_cast<uint16_t>(entries[i] >> 12);
        if (type == IMAGE_REL_BASED_DIR64 || type == IMAGE_REL_BASED_HIGHLOW) {
          return true;
        }
      }
    }
    off += blk->SizeOfBlock;
  }
  return false;
}

MIXR_GUARD_FORCEINLINE bool is_core_system_dll_name_ci(const char* name) noexcept {
  if (!name) return false;
  constexpr uint32_t kH1 = hash::fnv1a_32_ci("ntdll.dll");
  constexpr uint32_t kH2 = hash::fnv1a_32_ci("kernel32.dll");
  constexpr uint32_t kH3 = hash::fnv1a_32_ci("kernelbase.dll");
  constexpr uint32_t kH4 = hash::fnv1a_32_ci("winhttp.dll");
  constexpr uint32_t kH5 = hash::fnv1a_32_ci("bcrypt.dll");
  constexpr uint32_t kH6 = hash::fnv1a_32_ci("advapi32.dll");
  constexpr uint32_t kH7 = hash::fnv1a_32_ci("user32.dll");
  uint32_t h = hash::fnv1a_32_ci(name);
  return h == kH1 || h == kH2 || h == kH3 || h == kH4 || h == kH5 || h == kH6 || h == kH7;
}

} /* namespace detail */

/* ==================== 1. 合法磁盘背书映像地址核验 ==================== */

/** 校验地址是否落于合法注册且磁盘背书（MEM_IMAGE）的可执行模块区间内 */
MIXR_GUARD_FORCEINLINE bool is_address_in_legit_image(const void* addr, HMODULE* out_mod = nullptr) noexcept {
  if (out_mod) *out_mod = nullptr;
  if (!addr) return false;

  MEMORY_BASIC_INFORMATION mbi{};
  if (VirtualQuery(addr, &mbi, sizeof(mbi)) == 0u) return false;
  if (mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE || !detail::is_exec_protect(mbi.Protect)) {
    return false;
  }

  HMODULE mod = nullptr;
  if (!GetModuleHandleExW(
          GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
          static_cast<LPCWSTR>(addr),
          &mod) ||
      !mod) {
    return false;
  }
  if (!detail::is_addr_in_module_exec_section(mod, addr)) return false;
  if (out_mod) *out_mod = mod;
  return true;
}

/* ==================== 2. 函数头 Inline Hook 与 0xCC 软断点检测 ==================== */

/**
 * 检查任意函数（业务函数 / mixrauth_* / 系统 API）头部是否被注入 Inline Hook 或 0xCC 软断点。
 * - 自动跟随同模块内相对 JMP（兼容 MSVC 增量链接 ILT 跳板，零误报）；
 * - 遇到 ret (0xC3) 停止扫描后续字节，避免误判函数尾部编译器 0xCC 对齐填充；
 * - 若跳转目标跳出所属模块或落入未背书内存，则判定为 Inline Hook。
 */
MIXR_GUARD_FORCEINLINE uint32_t check_function_prologue(
    const void* fn_addr,
    bool        is_system_api = false,
    size_t      scan_bytes    = 16u) noexcept {
  if (!fn_addr) return THREAT_NONE;

  const uint32_t hit_flag = is_system_api ? THREAT_SYS_API_HOOK : THREAT_CODE_TAMPER;
  HMODULE        owner    = nullptr;
  if (!is_address_in_legit_image(fn_addr, &owner)) {
    return hit_flag;
  }
  uintptr_t mod_start = 0;
  uintptr_t mod_end   = 0;
  if (!detail::get_module_range(owner, &mod_start, &mod_end)) {
    return hit_flag;
  }

  const uint8_t* p = static_cast<const uint8_t*>(fn_addr);

  /* 最多追踪 2 跳同模块内部跳板（例如 ILT thunk） */
  for (int hop = 0; hop < 2; ++hop) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0u || !detail::is_readable_protect(mbi.Protect)) {
      return hit_flag;
    }

    /* 首字节 INT3 软断点 */
    if (p[0] == 0xCCu) return hit_flag;

    /* 5 字节相对 JMP (0xE9 rel32) */
    if (p[0] == 0xE9u) {
      int32_t rel = 0;
      std::memcpy(&rel, p + 1, sizeof(rel));
      uintptr_t target = reinterpret_cast<uintptr_t>(p + 5) + static_cast<uintptr_t>(static_cast<intptr_t>(rel));
      if (target < mod_start || target >= mod_end) {
        return hit_flag;
      }
      p = reinterpret_cast<const uint8_t*>(target);
      continue;
    }

    /* 2 字节短 JMP (0xEB rel8) */
    if (p[0] == 0xEBu) {
      int8_t    rel    = static_cast<int8_t>(p[1]);
      uintptr_t target = reinterpret_cast<uintptr_t>(p + 2) + static_cast<uintptr_t>(static_cast<intptr_t>(rel));
      if (target < mod_start || target >= mod_end) {
        return hit_flag;
      }
      p = reinterpret_cast<const uint8_t*>(target);
      continue;
    }

    /* 间接绝对跳转：x64 FF 25 [rip+disp32] (6B) 或 Windows 10/11 REX.W 48 FF 25 [rip+disp32] (7B) */
    if ((p[0] == 0xFFu && p[1] == 0x25u) || (p[0] == 0x48u && p[1] == 0xFFu && p[2] == 0x25u)) {
#if defined(_WIN64)
      size_t  disp_off = (p[0] == 0x48u) ? 3u : 2u;
      size_t  ins_len  = disp_off + 4u;
      int32_t disp     = 0;
      std::memcpy(&disp, p + disp_off, sizeof(disp));
      uintptr_t slot = reinterpret_cast<uintptr_t>(p + ins_len) + static_cast<uintptr_t>(static_cast<intptr_t>(disp));
      if (slot < mod_start || slot + sizeof(uintptr_t) > mod_end) {
        return hit_flag;
      }
      uintptr_t target = *reinterpret_cast<const uintptr_t*>(slot);
      if (target < mod_start || target >= mod_end) {
        /* 兼容 Windows 10/11 官方 kernel32 -> kernelbase ApiSet 转发桩：若目标落于另一合法 System32 模块则继续跟随核验 */
        HMODULE target_mod = nullptr;
        if (is_system_api &&
            is_address_in_legit_image(reinterpret_cast<const void*>(target), &target_mod) &&
            target_mod &&
            api::verify_module_in_system_dir(target_mod) &&
            detail::get_module_range(target_mod, &mod_start, &mod_end)) {
          owner = target_mod;
          p     = reinterpret_cast<const uint8_t*>(target);
          continue;
        }
        return hit_flag;
      }
      p = reinterpret_cast<const uint8_t*>(target);
      continue;
#else
      return hit_flag;
#endif
    }

    /* mov rax, imm64; jmp rax (48 B8 <8B> FF E0) — MinHook/Frida 经典 12 字节绝对跳板 */
    if (p[0] == 0x48u && p[1] == 0xB8u && p[10] == 0xFFu && p[11] == 0xE0u) {
      return hit_flag;
    }
    /* push imm32; ret (68 <4B> C3) */
    if (p[0] == 0x68u && p[5] == 0xC3u) {
      return hit_flag;
    }

    /* 注：仅在入口确定指令边界 p[0] 检测 0xCC，避免把尾调用(jmp)后对齐填充或指令操作数中的 0xCC 字节误判；
       函数体内部任意位置的 0xCC 软断点由 CodeRegionGuard (.text 哈希) 与 QueryWorkingSetEx CoW 零误报兜底。 */
    (void)scan_bytes;
    break;
  }

  return THREAT_NONE;
}

/* ==================== 3. QueryWorkingSetEx 写时复制（CoW）物理页完整性检测 ==================== */

/**
 * 检测给定映像代码页是否发生写时复制（Shared 变为 0）。
 * 说明：Windows 对共享磁盘映像（如 ntdll.dll / kernelbase.dll / 自身 .text）默认按共享只读页映射；
 * 一旦调试器写入 0xCC 或 Hook 框架改写代码页，内核立即触发 CoW 并将该页标记为非共享（Shared == 0）。
 */
MIXR_GUARD_FORCEINLINE bool is_page_cow_modified(const void* code_addr, bool* out_checked = nullptr) noexcept {
  if (out_checked) *out_checked = false;
  if (!code_addr) return false;

  auto pQueryWs = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "K32QueryWorkingSetEx", detail::PfnQueryWorkingSetEx);
  if (!pQueryWs) return false;

  MEMORY_BASIC_INFORMATION mbi{};
  if (VirtualQuery(code_addr, &mbi, sizeof(mbi)) == 0u || mbi.Type != MEM_IMAGE || !detail::is_readable_protect(mbi.Protect)) {
    return false;
  }

  /* 轻触读取 1 字节确保目标页驻留在工作集内（Valid == 1） */
  volatile uint8_t touch = *static_cast<const volatile uint8_t*>(code_addr);
  (void)touch;

  PSAPI_WORKING_SET_EX_INFORMATION wsi{};
  wsi.VirtualAddress = reinterpret_cast<PVOID>(reinterpret_cast<uintptr_t>(code_addr) & ~static_cast<uintptr_t>(0xFFFu));
  if (!pQueryWs(GetCurrentProcess(), &wsi, static_cast<DWORD>(sizeof(wsi)))) {
    return false;
  }
  if (!wsi.VirtualAttributes.Valid) {
    return false;
  }
  if (out_checked) *out_checked = true;
  return (wsi.VirtualAttributes.Shared == 0u);
}

/**
 * 批量扫描整个主模块（或指定模块）可执行只读 .text 段的全部 4KB 页面是否发生写时复制（CoW）。
 * - 自动跳过含基址重定位项的页面以保证零误报；
 * - 捕获运行期（甚至早于 main() 的加载后调试器改页）对 .text 任意字节的 Patch / 0xCC 软断点。
 */
inline uint32_t scan_text_section_cow(HMODULE target_mod = nullptr) noexcept {
  HMODULE mod = target_mod ? target_mod : GetModuleHandleW(nullptr);
  if (!mod) return THREAT_NONE;

  auto pQueryWs = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "K32QueryWorkingSetEx", detail::PfnQueryWorkingSetEx);
  if (!pQueryWs) return THREAT_NONE;

  const IMAGE_NT_HEADERS* nt = detail::get_nt_headers(mod);
  if (!nt) return THREAT_NONE;

  const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
  for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
    if ((sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0u ||
        (sec[i].Characteristics & IMAGE_SCN_MEM_WRITE) != 0u) {
      continue;
    }
    DWORD vsize = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
    if (vsize == 0u) continue;

    uintptr_t mod_base  = reinterpret_cast<uintptr_t>(mod);
    uintptr_t sec_start = mod_base + static_cast<uintptr_t>(sec[i].VirtualAddress);
    uintptr_t sec_end   = sec_start + static_cast<uintptr_t>(vsize);
    uintptr_t page_cur  = sec_start & ~static_cast<uintptr_t>(0xFFFu);

    PSAPI_WORKING_SET_EX_INFORMATION batch[64];
    while (page_cur < sec_end) {
      size_t count = 0u;
      while (count < 64u && page_cur < sec_end) {
        uintptr_t touch_addr = (page_cur < sec_start) ? sec_start : page_cur;
        volatile uint8_t b = *reinterpret_cast<const volatile uint8_t*>(touch_addr);
        (void)b;
        batch[count].VirtualAddress = reinterpret_cast<PVOID>(page_cur);
        batch[count].VirtualAttributes.Flags = 0;
        count++;
        page_cur += 0x1000u;
      }
      if (count == 0u) break;
      if (pQueryWs(GetCurrentProcess(), batch, static_cast<DWORD>(count * sizeof(PSAPI_WORKING_SET_EX_INFORMATION)))) {
        for (size_t k = 0; k < count; ++k) {
          if (batch[k].VirtualAttributes.Valid && batch[k].VirtualAttributes.Shared == 0u) {
            uintptr_t page_rva = reinterpret_cast<uintptr_t>(batch[k].VirtualAddress) - mod_base;
            if (!detail::is_page_relocated(mod, nt, page_rva)) {
              return THREAT_CODE_TAMPER;
            }
          }
        }
      }
    }
    break;
  }
  return THREAT_NONE;
}

/* ==================== 4. 只读磁盘原始系统 DLL 比对（绝不覆写 ntdll，杀软零误报） ==================== */

/**
 * 对已加载的系统 API 执行只读完整性核验：
 * 1. 验证所属真实模块（含转发导出目标如 kernelbase.dll）位于 System32 / SysWOW64（防 DLL 劫持）；
 * 2. 只读映射磁盘原始 DLL（PAGE_READONLY | SEC_IMAGE），跳过重定位字节比对前 compare_bytes 字节；
 * 3. 若字节被改写，返回 THREAT_SYS_API_HOOK（软告警，便于与合法安全软件/Overlay 区分处置）。
 */
inline uint32_t verify_system_api_clean(
    const wchar_t* dll_name,
    const char*    proc_name,
    size_t         compare_bytes = 16u) noexcept {
  if (!dll_name || !proc_name) return THREAT_NONE;

  bool  hijacked = false;
  void* live_fn  = api::resolve_loaded_system_api<void*>(dll_name, proc_name, &hijacked);
  if (hijacked) return THREAT_DLL_HIJACK;
  if (!live_fn) return THREAT_NONE;

  /* 定位真实承载该导出的模块（兼容 kernel32 -> kernelbase 转发导出） */
  HMODULE actual_mod = nullptr;
  if (!is_address_in_legit_image(live_fn, &actual_mod) || !actual_mod) {
    return THREAT_SYS_API_HOOK;
  }
  if (!api::verify_module_in_system_dir(actual_mod)) {
    return THREAT_DLL_HIJACK;
  }

  /* 头部跳转快速检测 */
  if (check_function_prologue(live_fn, true, compare_bytes) != THREAT_NONE) {
    return THREAT_SYS_API_HOOK;
  }

  /* 只读映射磁盘原件逐字节核对 */
  wchar_t path_buf[MAX_PATH * 2];
  DWORD   path_len = GetModuleFileNameW(actual_mod, path_buf, static_cast<DWORD>(sizeof(path_buf) / sizeof(path_buf[0])));
  if (path_len == 0u || path_len >= sizeof(path_buf) / sizeof(path_buf[0])) {
    return THREAT_NONE;
  }
  path_buf[path_len] = L'\0';

  HANDLE hf = CreateFileW(path_buf, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0u, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return THREAT_NONE;

  HANDLE hmap = CreateFileMappingW(hf, nullptr, PAGE_READONLY | SEC_IMAGE, 0u, 0u, nullptr);
  if (!hmap) {
    CloseHandle(hf);
    return THREAT_NONE;
  }
  const void* clean_base = MapViewOfFile(hmap, FILE_MAP_READ, 0u, 0u, 0u);
  if (!clean_base) {
    CloseHandle(hmap);
    CloseHandle(hf);
    return THREAT_NONE;
  }

  uint32_t                flags   = THREAT_NONE;
  const IMAGE_NT_HEADERS* clean_nt = detail::get_nt_headers(clean_base);
  uintptr_t               rva     = reinterpret_cast<uintptr_t>(live_fn) - reinterpret_cast<uintptr_t>(actual_mod);
  if (clean_nt && rva + compare_bytes <= clean_nt->OptionalHeader.SizeOfImage) {
    const uint8_t* live_b  = static_cast<const uint8_t*>(live_fn);
    const uint8_t* clean_b = static_cast<const uint8_t*>(clean_base) + rva;
    for (size_t i = 0; i < compare_bytes; ++i) {
      if (live_b[i] != clean_b[i]) {
        if (!detail::is_rva_relocated(clean_base, clean_nt, rva + i)) {
          flags |= THREAT_SYS_API_HOOK;
          break;
        }
      }
    }
  }

  UnmapViewOfFile(clean_base);
  CloseHandle(hmap);
  CloseHandle(hf);
  return flags;
}

/* ==================== 5. 主模块 IAT 导入表合法区间核验 ==================== */

/**
 * 遍历模块 IAT，验证每一条已解析导入函数指针均落于合法磁盘背书模块的可执行段内，
 * 且核心系统 DLL 均源自 System32 / SysWOW64。
 */
MIXR_GUARD_FORCEINLINE uint32_t check_iat_integrity(HMODULE target_mod = nullptr) noexcept {
  HMODULE mod = target_mod ? target_mod : GetModuleHandleW(nullptr);
  if (!mod) return THREAT_NONE;

  const IMAGE_NT_HEADERS* nt = detail::get_nt_headers(mod);
  if (!nt) return THREAT_NONE;

  const IMAGE_DATA_DIRECTORY& imp_dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if (imp_dir.VirtualAddress == 0u || imp_dir.Size == 0u) return THREAT_NONE;

  const uint8_t* base  = reinterpret_cast<const uint8_t*>(mod);
  const auto*    desc  = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imp_dir.VirtualAddress);
  uint32_t       flags = THREAT_NONE;

  for (; desc->Name != 0u; ++desc) {
    if (desc->FirstThunk == 0u) continue;
    const char* dll_name  = reinterpret_cast<const char*>(base + desc->Name);
    bool        must_sys  = detail::is_core_system_dll_name_ci(dll_name);
    const auto* first_thk = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + desc->FirstThunk);

    for (; first_thk->u1.Function != 0u; ++first_thk) {
      const void* fn_ptr = reinterpret_cast<const void*>(static_cast<uintptr_t>(first_thk->u1.Function));
      HMODULE     owner  = nullptr;
      if (!is_address_in_legit_image(fn_ptr, &owner)) {
        flags |= THREAT_IAT_HOOK;
        continue;
      }
      if (must_sys && !api::verify_module_in_system_dir(owner)) {
        flags |= THREAT_DLL_HIJACK;
      }
    }
  }
  return flags;
}

/* ==================== 6. ClockWatchdog（防 CE Speedhack / 时钟 API Hook） ==================== */

class ClockWatchdog {
 public:
  MIXR_GUARD_FORCEINLINE ClockWatchdog() noexcept {
    reset();
  }

  MIXR_GUARD_FORCEINLINE void reset() noexcept {
    base_api_ms_   = GetTickCount64();
    base_kuser_ms_ = kuser::tick_count_ms();
    last_api_ms_   = base_api_ms_;
  }

  /** 纯数值漂移判定辅助（便于单元测试直接注入模拟变速参数） */
  MIXR_GUARD_FORCEINLINE static uint32_t evaluate_drift(
      uint64_t api_delta_ms,
      uint64_t kuser_delta_ms,
      uint64_t tolerance_ms = 500ULL) noexcept {
    uint64_t diff = (api_delta_ms >= kuser_delta_ms) ? (api_delta_ms - kuser_delta_ms) : (kuser_delta_ms - api_delta_ms);
    return (diff > tolerance_ms) ? THREAT_SPEEDHACK : THREAT_NONE;
  }

  MIXR_GUARD_FORCEINLINE uint32_t check(uint64_t tolerance_ms = 500ULL) noexcept {
    uint64_t now_api   = GetTickCount64();
    uint64_t now_kuser = kuser::tick_count_ms();
    if (now_api < last_api_ms_ || now_api < base_api_ms_ || now_kuser < base_kuser_ms_) {
      return THREAT_SPEEDHACK;
    }
    last_api_ms_ = now_api;
    return evaluate_drift(now_api - base_api_ms_, now_kuser - base_kuser_ms_, tolerance_ms);
  }

 private:
  uint64_t base_api_ms_;
  uint64_t base_kuser_ms_;
  uint64_t last_api_ms_;
};

/* ==================== 7. 线程起始地址审计与 Manual-Map 隐藏 PE 扫描 ==================== */

/** 校验当前进程所有线程的 Win32 起始地址均落于合法磁盘背书映像中（抓远程线程 / Manual-Map 线程注入） */
inline uint32_t audit_process_threads() noexcept {
  auto pSnap  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CreateToolhelp32Snapshot", detail::PfnCreateToolhelp32Snapshot);
  auto pFirst = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "Thread32First", detail::PfnThread32First);
  auto pNext  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "Thread32Next", detail::PfnThread32Next);
  auto pOpen  = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "OpenThread", detail::PfnOpenThread);
  auto pNtQit = MIXR_RESOLVE_SYS_API(L"ntdll.dll", "NtQueryInformationThread", detail::PfnNtQueryInformationThread);
  if (!pSnap || !pFirst || !pNext || !pOpen || !pNtQit) return THREAT_NONE;

  HANDLE snap = pSnap(TH32CS_SNAPTHREAD, 0u);
  if (snap == INVALID_HANDLE_VALUE) return THREAT_NONE;

  DWORD         self_pid = GetCurrentProcessId();
  THREADENTRY32 te{};
  te.dwSize      = static_cast<DWORD>(sizeof(te));
  uint32_t flags = THREAT_NONE;

  if (pFirst(snap, &te)) {
    do {
      if (te.dwSize >= FIELD_OFFSET(THREADENTRY32, th32OwnerProcessID) + sizeof(te.th32OwnerProcessID) &&
          te.th32OwnerProcessID == self_pid) {
        HANDLE ht = pOpen(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
        if (ht) {
          PVOID start_addr = nullptr;
          if (pNtQit(
                  ht,
                  detail::kThreadQuerySetWin32StartAddress,
                  &start_addr,
                  static_cast<ULONG>(sizeof(start_addr)),
                  nullptr) == detail::kStatusSuccess &&
              start_addr != nullptr) {
            if (!is_address_in_legit_image(start_addr)) {
              flags |= THREAT_FOREIGN_CALLER;
            }
          }
          CloseHandle(ht);
        }
      }
      te.dwSize = static_cast<DWORD>(sizeof(te));
    } while (pNext(snap, &te));
  }

  CloseHandle(snap);
  return flags;
}

/** 扫描用户态 MEM_PRIVATE 可执行区域中是否藏有反射注入 / Manual-Map 的 MZ+PE 映像头 */
inline uint32_t scan_manual_mapped_images() noexcept {
  SYSTEM_INFO si{};
  GetSystemInfo(&si);
  uintptr_t cur = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
  uintptr_t max = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

  MEMORY_BASIC_INFORMATION mbi{};
  while (cur < max && VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) != 0u) {
    uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    if (next <= cur) break;

    if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE &&
        detail::is_exec_protect(mbi.Protect) && detail::is_readable_protect(mbi.Protect) &&
        mbi.RegionSize >= 0x200u) {
      const auto* dos = static_cast<const IMAGE_DOS_HEADER*>(mbi.BaseAddress);
      if (dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew >= static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) &&
          static_cast<size_t>(dos->e_lfanew) + sizeof(DWORD) <= mbi.RegionSize) {
        const auto* sig = reinterpret_cast<const DWORD*>(
            static_cast<const uint8_t*>(mbi.BaseAddress) + static_cast<size_t>(dos->e_lfanew));
        if (*sig == IMAGE_NT_SIGNATURE) {
          return THREAT_FOREIGN_CALLER;
        }
      }
    }
    cur = next;
  }
  return THREAT_NONE;
}

/* ==================== 8. CodeRegionGuard（代码区哈希基线 + 密钥派生摘要源） ==================== */

class CodeRegionGuard {
 public:
  MIXR_GUARD_FORCEINLINE CodeRegionGuard() noexcept
      : base_(nullptr), size_(0u), seed_(0ULL), baseline_(0ULL) {}

  /** 对指定函数或字节区间建立完整性基线 */
  MIXR_GUARD_FORCEINLINE bool init_range(const void* addr, size_t len) noexcept {
    if (!addr || len == 0u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(addr, &mbi, sizeof(mbi)) == 0u || !detail::is_readable_protect(mbi.Protect)) {
      return false;
    }
    base_     = static_cast<const uint8_t*>(addr);
    size_     = len;
    seed_     = runtime_random_u64();
    baseline_ = compute_digest_raw();
    return true;
  }

  /** 对指定模块（默认当前主 EXE）的首个可执行代码段（.text）建立完整性基线 */
  MIXR_GUARD_FORCEINLINE bool init_module_text(HMODULE target_mod = nullptr) noexcept {
    HMODULE mod = target_mod ? target_mod : GetModuleHandleW(nullptr);
    if (!mod) return false;
    const IMAGE_NT_HEADERS* nt = detail::get_nt_headers(mod);
    if (!nt) return false;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
      if ((sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0u &&
          (sec[i].Characteristics & IMAGE_SCN_MEM_WRITE) == 0u) {
        DWORD vsize = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        if (vsize > 0u) {
          const uint8_t* start = reinterpret_cast<const uint8_t*>(mod) + sec[i].VirtualAddress;
          return init_range(start, static_cast<size_t>(vsize));
        }
      }
    }
    return false;
  }

  /* 实时重算当前代码摘要（可直接传给 ProtectedValue::bind_integrity / get_with_integrity） */
  MIXR_GUARD_FORCEINLINE uint64_t current_digest() const noexcept {
    if (!base_ || size_ == 0u) return 0ULL;
    return compute_digest_raw();
  }

  MIXR_GUARD_FORCEINLINE uint64_t baseline_digest() const noexcept { return baseline_; }

  MIXR_GUARD_FORCEINLINE bool is_intact() const noexcept {
    if (!base_ || size_ == 0u) return true;
    return opaque_barrier(compute_digest_raw()) == opaque_barrier(baseline_);
  }

  MIXR_GUARD_FORCEINLINE uint32_t check() const noexcept {
    return is_intact() ? THREAT_NONE : THREAT_CODE_TAMPER;
  }

 private:
  MIXR_GUARD_FORCEINLINE uint64_t compute_digest_raw() const noexcept {
    uint64_t h = hash::fnv1a_64_bytes(base_, size_, seed_);
    return hash::splitmix64(h ^ static_cast<uint64_t>(size_));
  }

  const uint8_t* base_;
  size_t         size_;
  uint64_t       seed_;
  uint64_t       baseline_;
};

} /* namespace hook */
} /* namespace guard */
} /* namespace mixr */

/* 便捷宏：在业务关键函数入口校验调用方返回地址必须来自合法磁盘背书映像 */
#define MIXR_VERIFY_CALLER_LEGIT()                                                                                     \
  (::mixr::guard::hook::is_address_in_legit_image(_ReturnAddress()) ? ::mixr::guard::THREAT_NONE                       \
                                                                    : ::mixr::guard::THREAT_FOREIGN_CALLER)

#define MIXR_VERIFY_SYS_API_CLEAN(dll_wlit, proc_lit)                                                                  \
  (::mixr::guard::hook::verify_system_api_clean(MIXR_WSTR(dll_wlit).c_str(), MIXR_STR(proc_lit).c_str()))

#endif /* MIXR_GUARD_ANTI_HOOK_HPP */

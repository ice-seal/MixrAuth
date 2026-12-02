#ifndef MIXR_GUARD_PROCESS_HARDENING_HPP
#define MIXR_GUARD_PROCESS_HARDENING_HPP

/**
 * 维度 1（Windows OS 内核级进程加固，零驱动、零额外 .lib 链接、杀软零误报）：
 * - 通过微软官方 SetProcessMitigationPolicy 启用内核强制防护：
 *     1. ProcessImageLoadPolicy (PreferSystem32Images / NoRemoteImages / NoLowMandatoryLabelImages)：内核级防 DLL 劫持；
 *     2. ProcessExtensionPointDisablePolicy (DisableExtensionPoints)：阻断 AppInit_DLLs 与旧式全局钩子注入；
 *     3. 可选强力档 ProcessDynamicCodePolicy (ProhibitDynamicCode)：内核级禁止 RWX 动态代码与跳板；
 *     4. 可选强力档 ProcessSignaturePolicy (MicrosoftSignedOnly)：内核级拦截未签名 DLL 注入。
 * - 调用 SetDllDirectoryW(L"") 剔除当前目录 DLL 搜索路径；
 * - 收紧当前进程内核对象 DACL，阻断普通权限外部进程 OpenProcess(PROCESS_VM_READ/WRITE/CREATE_THREAD)。
 *
 * 建议在 main() / WinMain() 最开头、加载任何业务第三方库之前调用。
 */

#include "guard_common.hpp"
#include "obf_string.hpp"
#include "api_resolver.hpp"

namespace mixr {
namespace guard {

struct HardenOptions {
  /* 默认安全档（对常规原生 C++ 桌面应用零副作用） */
  bool disable_cwd_dll_search   = true;
  bool prefer_system32_images   = true;
  bool disable_extension_points = true;
  bool restrict_process_dacl    = true;

  /* 可选强力档（按宿主特性显式开启） */
  bool prohibit_dynamic_code    = false; /* 若应用含 JS/Lua/.NET JIT 引擎请勿开启 */
  bool microsoft_signed_only    = false; /* 若应用需加载自有未微软签名 DLL 请勿开启 */

  /* Debug 构建控制：默认在 MIXR_GUARD_ENABLED==0 时跳过，避免影响 VS 本地调试 */
  bool force_in_debug           = false;
};

struct HardenReport {
  bool skipped_in_debug          = false;
  bool cwd_dll_search_disabled   = false;
  bool image_load_policy_applied = false;
  bool extension_points_disabled = false;
  bool dacl_restricted           = false;
  bool dynamic_code_prohibited   = false;
  bool ms_signed_only_applied    = false;
};

namespace detail {

using PfnSetProcessMitigationPolicy = BOOL(WINAPI*)(PROCESS_MITIGATION_POLICY, PVOID, SIZE_T);
using PfnSetDllDirectoryW           = BOOL(WINAPI*)(LPCWSTR);
using PfnConvertStringSDToSDW       = BOOL(WINAPI*)(LPCWSTR, DWORD, PSECURITY_DESCRIPTOR*, PULONG);
using PfnGetSecurityDescriptorDacl  = BOOL(WINAPI*)(PSECURITY_DESCRIPTOR, LPBOOL, PACL*, LPBOOL);
using PfnSetSecurityInfo            = DWORD(WINAPI*)(HANDLE, DWORD, SECURITY_INFORMATION, PSID, PSID, PACL, PACL);

constexpr DWORD kSeKernelObject = 6u; /* SE_KERNEL_OBJECT */
constexpr DWORD kSddlRevision1  = 1u; /* SDDL_REVISION_1 */

MIXR_GUARD_FORCEINLINE bool apply_restrictive_process_dacl() noexcept {
  auto pConvert = MIXR_LOAD_SYS_API(L"advapi32.dll", "ConvertStringSecurityDescriptorToSecurityDescriptorW", PfnConvertStringSDToSDW);
  auto pGetDacl = MIXR_LOAD_SYS_API(L"advapi32.dll", "GetSecurityDescriptorDacl", PfnGetSecurityDescriptorDacl);
  auto pSetInfo = MIXR_LOAD_SYS_API(L"advapi32.dll", "SetSecurityInfo", PfnSetSecurityInfo);
  if (!pConvert || !pGetDacl || !pSetInfo) return false;

  /*
   * 保护型 DACL（D:P）：
   * - LocalSystem (SY)：完全权限（兼容系统服务与错误报告）；
   * - Everyone (WD)：仅允许 SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE (0x00101001)，
   *   剥离 PROCESS_VM_READ / PROCESS_VM_WRITE / PROCESS_VM_OPERATION / PROCESS_CREATE_THREAD / PROCESS_DUP_HANDLE。
   */
  auto                 sddl = MIXR_WSTR(L"D:P(A;;GA;;;SY)(A;;0x00101001;;;WD)");
  PSECURITY_DESCRIPTOR pSd  = nullptr;
  if (!pConvert(sddl.c_str(), kSddlRevision1, &pSd, nullptr) || !pSd) {
    return false;
  }

  BOOL present = FALSE;
  BOOL def_acl = FALSE;
  PACL pDacl   = nullptr;
  bool ok      = false;
  if (pGetDacl(pSd, &present, &pDacl, &def_acl) && present && pDacl) {
    DWORD err = pSetInfo(
        GetCurrentProcess(),
        kSeKernelObject,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
        nullptr,
        nullptr,
        pDacl,
        nullptr);
    ok = (err == ERROR_SUCCESS);
  }
  LocalFree(pSd);
  return ok;
}

} /* namespace detail */

/**
 * 执行进程级内核缓解与权限加固。
 */
MIXR_GUARD_FORCEINLINE HardenReport harden_process(const HardenOptions& opts = HardenOptions{}) noexcept {
  HardenReport rep{};

#if !MIXR_GUARD_ENABLED
  if (!opts.force_in_debug) {
    rep.skipped_in_debug = true;
    return rep;
  }
#endif

  /* 1. 封堵当前目录 DLL 预加载 */
  if (opts.disable_cwd_dll_search) {
    auto pSetDllDir = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "SetDllDirectoryW", detail::PfnSetDllDirectoryW);
    if (pSetDllDir && pSetDllDir(L"")) {
      rep.cwd_dll_search_disabled = true;
    }
  }

  /* 2. Windows 10/11 内核缓解策略（SetProcessMitigationPolicy） */
  auto pSetMitigation = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "SetProcessMitigationPolicy", detail::PfnSetProcessMitigationPolicy);
  if (pSetMitigation) {
    if (opts.prefer_system32_images) {
      PROCESS_MITIGATION_IMAGE_LOAD_POLICY img{};
      img.PreferSystem32Images      = 1;
      img.NoRemoteImages            = 1;
      img.NoLowMandatoryLabelImages = 1;
      if (pSetMitigation(ProcessImageLoadPolicy, &img, sizeof(img))) {
        rep.image_load_policy_applied = true;
      } else {
        /* 兼容部分旧版系统：退化仅开启 PreferSystem32Images */
        PROCESS_MITIGATION_IMAGE_LOAD_POLICY img_min{};
        img_min.PreferSystem32Images = 1;
        if (pSetMitigation(ProcessImageLoadPolicy, &img_min, sizeof(img_min))) {
          rep.image_load_policy_applied = true;
        }
      }
    }

    if (opts.disable_extension_points) {
      PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY ext{};
      ext.DisableExtensionPoints = 1;
      if (pSetMitigation(ProcessExtensionPointDisablePolicy, &ext, sizeof(ext))) {
        rep.extension_points_disabled = true;
      }
    }

    if (opts.prohibit_dynamic_code) {
      PROCESS_MITIGATION_DYNAMIC_CODE_POLICY dyn{};
      dyn.ProhibitDynamicCode = 1;
      if (pSetMitigation(ProcessDynamicCodePolicy, &dyn, sizeof(dyn))) {
        rep.dynamic_code_prohibited = true;
      }
    }

    if (opts.microsoft_signed_only) {
      PROCESS_MITIGATION_BINARY_SIGNATURE_POLICY sig{};
      sig.MicrosoftSignedOnly = 1;
      if (pSetMitigation(ProcessSignaturePolicy, &sig, sizeof(sig))) {
        rep.ms_signed_only_applied = true;
      }
    }
  }

  /* 3. 收紧当前进程 DACL，阻断普通权限内存读写句柄 */
  if (opts.restrict_process_dacl) {
    rep.dacl_restricted = detail::apply_restrictive_process_dacl();
  }

  return rep;
}

} /* namespace guard */
} /* namespace mixr */

#endif /* MIXR_GUARD_PROCESS_HARDENING_HPP */

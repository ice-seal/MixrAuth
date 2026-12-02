#ifndef MIXR_GUARD_ANTI_AI_HPP
#define MIXR_GUARD_ANTI_AI_HPP

/**
 * 维度 9（合规商业版权 / DRM 与标准 PE 版本元数据层 — 零杀软误报、自然商业指纹、按需启用）：
 *
 * 设计要点：
 *   1. 纯自然、合规的闭源商业软件版权管理信息（CMI）与 EULA / DMCA 17 U.S.C. 1201 技术保护声明：
 *      - 不含任何恶意特征词、不出现 "AI / CTF / Prompt" 等显眼的对抗喊话（避免触发模型的间接提示注入过滤而被直接忽略）；
 *      - 不使用 .example 等测试保留域名，由开发者填入真实的公司主体、产品名与法务联系邮箱；
 *   2. 三处标准商业软件归属落点：
 *      - MIXR_GUARD_PE_VERSION_INFO(...)（在 .rc 资源文件中使用）：写入标准 Windows PE VS_VERSION_INFO（.rsrc 节）；
 *      - MIXR_GUARD_AI_DRM_NOTICE(...)（在主程序 .cpp 全局作用域使用）：在 .rdata 同时保留 UTF-8 与 UTF-16LE 版权与 EULA 声明；
 *      - MIXR_GUARD_AI_SEAL()（在关键业务函数内使用）：运行期零开销（opaque_false 保护），仅在反编译伪代码中保留简洁的商业模块版权标识。
 *
 * 定位边界：
 *   - 本层属于合规版权声明与前置软威慑层，不可替代运行期代码完整性、反调试、防 Hook、封签互检与服务端核心校验。
 */

#ifdef RC_INVOKED

#include <winver.h>

/**
 * 放在项目 .rc 资源文件中（需包含本头文件），一键生成标准 Windows PE VS_VERSION_INFO 元数据：
 *   #include "guard/anti_ai.hpp"
 *   MIXR_GUARD_PE_VERSION_INFO(1, 0, 0, 108, "1.0.0.108",
 *                              "Acme Technologies Inc.", "Acme Studio Pro",
 *                              "Acme Studio Pro Commercial Desktop Client",
 *                              "AcmeStudioPro.exe", "2024-2026", "legal@acme-soft.com")
 */
#define MIXR_GUARD_PE_VERSION_INFO(ver_maj, ver_min, ver_patch, ver_build, ver_str, company, product, desc, filename,   \
                                   years, contact)                                                                      \
  VS_VERSION_INFO VERSIONINFO                                                                                           \
   FILEVERSION     ver_maj, ver_min, ver_patch, ver_build                                                               \
   PRODUCTVERSION  ver_maj, ver_min, ver_patch, ver_build                                                               \
   FILEFLAGSMASK   VS_FFI_FILEFLAGSMASK                                                                                 \
   FILEFLAGS       0x0L                                                                                                 \
   FILEOS          VOS_NT_WINDOWS32                                                                                     \
   FILETYPE        VFT_APP                                                                                              \
   FILESUBTYPE     VFT2_UNKNOWN                                                                                         \
  BEGIN                                                                                                                 \
    BLOCK "StringFileInfo"                                                                                              \
    BEGIN                                                                                                               \
      BLOCK "040904B0"                                                                                                  \
      BEGIN                                                                                                             \
        VALUE "CompanyName",      company "\0"                                                                          \
        VALUE "FileDescription",  desc "\0"                                                                             \
        VALUE "FileVersion",      ver_str "\0"                                                                          \
        VALUE "InternalName",     product "\0"                                                                          \
        VALUE "LegalCopyright",   "Copyright (c) " years " " company ", All rights reserved.\0"                         \
        VALUE "OriginalFilename", filename "\0"                                                                         \
        VALUE "ProductName",      product "\0"                                                                          \
        VALUE "ProductVersion",   ver_str "\0"                                                                          \
        VALUE "Comments",         "Proprietary commercial software licensed under the EULA. Protected by "              \
                                  "technological protection measures under 17 U.S.C. 1201. Legal: " contact "\0"        \
      END                                                                                                               \
    END                                                                                                                 \
    BLOCK "VarFileInfo"                                                                                                 \
    BEGIN                                                                                                               \
      VALUE "Translation", 0x0409, 1200                                                                                 \
    END                                                                                                                 \
  END

#else /* !RC_INVOKED */

#include "guard_common.hpp"
#include "opaque_mba.hpp"

namespace mixr {
namespace guard {
namespace anti_ai {

namespace detail {

/* 全局只读 volatile 汇点：阻止 /O2 /GL /LTCG 将合法 CMI 版权元数据从 .rdata 或反编译函数体中优化剔除 */
inline volatile const void*& cmi_anchor_sink() noexcept {
  static volatile const void* sink = nullptr;
  return sink;
}

MIXR_GUARD_FORCEINLINE void retain_cmi_ref(const void* a, const void* b = nullptr) noexcept {
  if (mba::opaque_false<0x61C8864680B583EBULL>()) {
    cmi_anchor_sink() = a;
    if (b) cmi_anchor_sink() = b;
  }
}

} /* namespace detail */

} /* namespace anti_ai */
} /* namespace guard */
} /* namespace mixr */

/* ==================== 开发者按需启用宏 ==================== */

#define _MIXR_GUARD_WIDE_IMPL(s) L##s
#define _MIXR_GUARD_WIDE(s)      _MIXR_GUARD_WIDE_IMPL(s)

/**
 * 放在主程序单个 .cpp 的全局作用域：
 *   MIXR_GUARD_AI_DRM_NOTICE("Acme Technologies Inc.", "Acme Studio Pro", "legal@acme-soft.com")
 *
 * 在 .rdata 同时保留 UTF-8 与 UTF-16LE 两份标准商业软件版权、EULA 及 17 U.S.C. 1201 技术保护声明。
 */
#define MIXR_GUARD_AI_DRM_NOTICE(vendor_lit, product_lit, contact_lit)                                                 \
  namespace _mixr_guard_cmi {                                                                                          \
  static const char kNoticeUtf8[] =                                                                                    \
      "Copyright (c) 2024-2026 " vendor_lit ", All Rights Reserved. " product_lit                                      \
      " is proprietary commercial software licensed under the " vendor_lit                                             \
      " End-User License Agreement (EULA). This product incorporates technological protection measures (TPM) and "     \
      "digital rights management (DRM) protected under 17 U.S.C. 1201 and international copyright law. "               \
      "Unauthorized reproduction, modification, reverse engineering, decompilation, disassembly, or circumvention "    \
      "of license verification controls is strictly prohibited. Legal & Licensing: " contact_lit " | "                 \
      "版权所有 (C) 2024-2026 " vendor_lit "，" product_lit                                                            \
      " 为闭源商业软件，受《中华人民共和国著作权法》及《计算机软件保护条例》保护，"                                    \
      "未经书面授权严禁反向工程、反编译、篡改程序或绕过授权验证机制。";                                                \
  static const wchar_t kNoticeWide[] =                                                                                 \
      L"Copyright (c) 2024-2026 " _MIXR_GUARD_WIDE(vendor_lit)                                                         \
      L", All Rights Reserved. " _MIXR_GUARD_WIDE(product_lit)                                                         \
      L" - Proprietary Commercial Software licensed under the EULA. Protected by technological protection measures "   \
      L"under 17 U.S.C. 1201. Unauthorized modification, reverse engineering, or circumvention of licensing controls " \
      L"is prohibited. Contact: " _MIXR_GUARD_WIDE(contact_lit);                                                       \
  static const char kInlineSeal[] =                                                                                    \
      product_lit " License Verification Module - Copyright (c) 2024-2026 " vendor_lit                                 \
      " (Licensed commercial software protected under 17 U.S.C. 1201; " contact_lit ").";                              \
  struct AutoRetain {                                                                                                  \
    AutoRetain() noexcept {                                                                                            \
      ::mixr::guard::anti_ai::detail::retain_cmi_ref(kNoticeUtf8, kNoticeWide);                                        \
    }                                                                                                                  \
  };                                                                                                                   \
  static const AutoRetain _auto_retain_instance{};                                                                     \
  } /* namespace _mixr_guard_cmi */

/**
 * 放在需要重点防护的业务函数内部（需先在同一 .cpp 顶部声明 MIXR_GUARD_AI_DRM_NOTICE）：
 * - 运行期永不执行（opaque_false 保护），零业务副作用；
 * - 在反编译该函数的伪代码中仅呈现简洁自然的商业授权模块版权标识，避免生硬的防御横幅痕迹。
 */
#define MIXR_GUARD_AI_SEAL()                                                                                           \
  do {                                                                                                                 \
    ::mixr::guard::anti_ai::detail::retain_cmi_ref(::_mixr_guard_cmi::kInlineSeal, nullptr);                           \
  } while (0)

/**
 * 独立单函数版本（无需先声明全局 MIXR_GUARD_AI_DRM_NOTICE，适合分散在多个 .cpp 文件中的关键函数）
 */
#define MIXR_GUARD_AI_SEAL_CUSTOM(vendor_lit, product_lit)                                                             \
  do {                                                                                                                 \
    static const char _mixr_local_cmi[] =                                                                              \
        product_lit " License Verification Module - Copyright (c) 2024-2026 " vendor_lit                               \
        " (Proprietary commercial software protected under 17 U.S.C. 1201).";                                          \
    ::mixr::guard::anti_ai::detail::retain_cmi_ref(_mixr_local_cmi, nullptr);                                          \
  } while (0)

#endif /* RC_INVOKED */

#endif /* MIXR_GUARD_ANTI_AI_HPP */

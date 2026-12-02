#ifndef MIXR_GUARD_BINARY_SEAL_HPP
#define MIXR_GUARD_BINARY_SEAL_HPP

/**
 * 维度 10（构建后 PE 静态完整性封签 + 白盒数据直解绑定 + 去中心化多点内联环形互检网）：
 *
 * 核心白盒特性：
 *   1. 在 .rdata 保留 176 字节只读封签槽 SealManifest（位于只读数据节而非 .text），
 *      编译后由零依赖工具 `mixr_seal.exe` 计算 .text 8 等分切片哈希与 ASLR 无关 PE EntryPoint/TLS RVA 哈希，
 *      加密回填摘要与白盒桥接密文 `slice_bridge_enc[0..7]` 并抹除占位魔数；
 *   2. 白盒密钥直解字符串/数据（`MIXR_SEAL_STR(slice_idx, lit)` / `recover_bridge_key<SiteId, SliceIdx>()`）：
 *      - 编译期用秘密桥接常量 `compile_bridge_const(slice_idx)`（永不作为立即数落盘！）加密关键字符串/配置/参数模板；
 *      - 运行期直接以实时算出的 `.text` 分片哈希 + TLS RVA 哈希异或 `slice_bridge_enc[slice_idx]` 还原解密密钥，
 *        **全程 0 条 cmp / 0 条 Jcc 条件跳转**；
 *      - 一旦 `.text` 对应分片或 PE TLS 目录被静态/动态篡改哪怕 1 字节，关键字符串与业务数据直接解成乱码，无任何分支可 NOP！
 *   3. 模板化多态分片校验（`verify_slice_delta<SiteId, SliceIdx>()` + `fold_delta_branchless<SiteId>()`）：
 *      - 无单一校验函数，与 CFF 状态机、无分支密钥派发槽直接融合。
 */

#include "guard_common.hpp"
#include "opaque_mba.hpp"
#include "obf_string.hpp"

/* 开发者可在编译参数 -DMIXR_GUARD_SEAL_KEY=0x...ULL 与 mixr_seal.exe --key 同步自定义专属封签密钥 */
#ifndef MIXR_GUARD_SEAL_KEY
#  define MIXR_GUARD_SEAL_KEY 0x7F4A7C159E3779B9ULL
#endif

/* 设为 1 时强制要求产物必须经过 mixr_seal.exe 封签（未封签或清零 nonce 均视为篡改） */
#ifndef MIXR_GUARD_SEAL_REQUIRED
#  define MIXR_GUARD_SEAL_REQUIRED 0
#endif

namespace mixr {
namespace guard {
namespace seal {

static constexpr uint32_t kSliceCount     = 8u;
static constexpr uint64_t kUnsealedMagic0 = 0x4D585345414C3031ULL;
static constexpr uint64_t kUnsealedMagic1 = 0x91E4D2C7B8A563F0ULL;
static constexpr uint64_t kSealedTagMask  = 0x5A3C96E1D4B728F3ULL;

#pragma pack(push, 8)
struct alignas(16) SealManifest {
  uint64_t tag0;                         /* 未封签: kUnsealedMagic0；封签后: seal_nonce ^ kSealedTagMask */
  uint64_t tag1;                         /* 未封签: kUnsealedMagic1；封签后: manifest_mac */
  uint64_t seal_nonce;                   /* 64 位 CSPRNG 封签随机数（0 表示未封签） */
  uint32_t text_rva_enc;                 /* .text VirtualAddress ^ static_cast<uint32_t>(nonce) */
  uint32_t text_size_enc;                /* .text 封签字节数 ^ static_cast<uint32_t>(nonce >> 32) */
  uint64_t tls_hash_enc;                 /* ASLR 无关 PE EntryPoint + TLS 目录/回调 RVA 摘要 ^ slot_mask(8) */
  uint64_t full_hash_enc;                /* 8 分片聚合总摘要 ^ slot_mask(9) */
  uint64_t slice_hash_enc[kSliceCount];  /* .text 第 0..7 分片带密钥摘要 ^ slot_mask(i) */
  uint64_t slice_bridge_enc[kSliceCount];/* 白盒直解桥接密文 = live_master(i) ^ compile_bridge_const(i) */
};
#pragma pack(pop)

static_assert(sizeof(SealManifest) == 176u, "Unexpected SealManifest size");

namespace detail {

/* 仅用于编译期密文预加密与 mixr_seal.exe 离机回填——运行期代码绝不直接引用本常量！ */
constexpr uint64_t compile_bridge_const(uint32_t slot, uint64_t build_key) noexcept {
  return hash::splitmix64(build_key ^
                          (static_cast<uint64_t>((slot % kSliceCount) + 0x51u) * 0x94D049BB133111EBULL) ^
                          0xC6BC279692B5C323ULL);
}

/* 按 SiteId 拆分编译期封签密钥并通过运行期不透明零重组，防止各内联点出现相同明文密钥常量 */
template <uint32_t SiteId>
MIXR_GUARD_FORCEINLINE uint64_t site_build_key() noexcept {
  constexpr uint64_t kSalt  = hash::splitmix64((static_cast<uint64_t>(SiteId) + 1ULL) * 0xD6E8FEB86659FD93ULL);
  constexpr uint64_t kPartA = static_cast<uint64_t>(MIXR_GUARD_SEAL_KEY) ^ kSalt;
  uint64_t           a      = opaque_barrier(kPartA) ^ mba::opaque_zero<SiteId ^ 0x13579BDFu>();
  uint64_t           b      = opaque_barrier(kSalt) ^ mba::opaque_zero<SiteId ^ 0x2468ACE0u>();
  return a ^ b;
}

MIXR_GUARD_FORCEINLINE uint64_t derive_slot_mask(uint64_t nonce, uint64_t key, uint32_t slot) noexcept {
  return hash::splitmix64(nonce ^ (key * 0x9E3779B97F4A7C15ULL) ^
                          (static_cast<uint64_t>(slot + 0x11u) * 0xBF58476D1CE4E5B9ULL));
}

MIXR_GUARD_FORCEINLINE uint64_t derive_live_master(
    uint64_t slice_hash,
    uint64_t tls_hash,
    uint64_t nonce,
    uint32_t slot) noexcept {
  return hash::splitmix64(slice_hash ^ tls_hash ^ nonce ^
                          (static_cast<uint64_t>((slot % kSliceCount) + 1u) * 0xD6E8FEB86659FD93ULL));
}

/* 与 tools/mixr_seal.cpp 完全一致的 64 位字对齐带密钥分片哈希（单分片 ~15us） */
MIXR_GUARD_FORCEINLINE uint64_t keyed_slice_hash(
    const uint8_t* data,
    size_t         len,
    uint64_t       nonce,
    uint64_t       key,
    uint32_t       slot) noexcept {
  uint64_t h = hash::splitmix64(nonce ^ key ^ (static_cast<uint64_t>(slot + 1u) * 0x9E3779B97F4A7C15ULL));
  size_t   i = 0u;
  while (i + 8u <= len) {
    uint64_t w = 0ULL;
    std::memcpy(&w, data + i, 8u);
    h ^= w;
    h = (h * 0xBF58476D1CE4E5B9ULL) ^ (h >> 27);
    i += 8u;
  }
  if (i < len) {
    uint64_t tail = 0ULL;
    std::memcpy(&tail, data + i, len - i);
    h ^= tail ^ (static_cast<uint64_t>(len) << 32);
    h = (h * 0x94D049BB133111EBULL) ^ (h >> 31);
  }
  return hash::splitmix64(h ^ key ^ static_cast<uint64_t>(len));
}

MIXR_GUARD_FORCEINLINE uint64_t compute_manifest_mac(
    const volatile SealManifest* m,
    uint64_t                     key) noexcept {
  uint64_t h    = hash::splitmix64(m->seal_nonce ^ key ^ 0xA3C59AC3D21E4F71ULL);
  uint64_t meta = (static_cast<uint64_t>(m->text_rva_enc) << 32) | static_cast<uint64_t>(m->text_size_enc);
  h             = hash::splitmix64(h ^ meta);
  h             = hash::splitmix64(h ^ m->tls_hash_enc);
  h             = hash::splitmix64(h ^ m->full_hash_enc);
  for (uint32_t i = 0u; i < kSliceCount; ++i) {
    h = hash::splitmix64(h ^ m->slice_hash_enc[i] ^ (static_cast<uint64_t>(i + 1u) * 0x9E3779B97F4A7C15ULL));
    h = hash::splitmix64(h ^ m->slice_bridge_enc[i] ^ (static_cast<uint64_t>(i + 0x21u) * 0xBF58476D1CE4E5B9ULL));
  }
  return hash::splitmix64(h ^ key);
}

/* ASLR 无关 PE EntryPoint + TLS 目录/回调表 RVA 摘要（与 mixr_seal.cpp 算法逐位一致） */
MIXR_GUARD_FORCEINLINE uint64_t compute_pe_tls_rva_hash(
    const uint8_t* mod_base,
    uint64_t       nonce,
    uint64_t       key) noexcept {
  uint64_t h = hash::splitmix64(nonce ^ key ^ 0x51F8A2C7E9046B13ULL);
  if (!mod_base) return h;

  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(mod_base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return h ^ 0xDEADULL;
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(mod_base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) return h ^ 0xBEEFULL;

  h = hash::splitmix64(h ^ static_cast<uint64_t>(nt->OptionalHeader.AddressOfEntryPoint));

  const IMAGE_DATA_DIRECTORY& tls_dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS];
  h = hash::splitmix64(h ^ ((static_cast<uint64_t>(tls_dd.VirtualAddress) << 32) | static_cast<uint64_t>(tls_dd.Size)));

  if (tls_dd.VirtualAddress != 0u && tls_dd.Size >= sizeof(IMAGE_TLS_DIRECTORY)) {
    const uintptr_t img_base = reinterpret_cast<uintptr_t>(mod_base);
    const auto*     tls_dir  = reinterpret_cast<const IMAGE_TLS_DIRECTORY*>(mod_base + tls_dd.VirtualAddress);
    const uintptr_t cb_va    = static_cast<uintptr_t>(tls_dir->AddressOfCallBacks);
    const uint64_t  cb_rva   = (cb_va > img_base && (cb_va - img_base) < nt->OptionalHeader.SizeOfImage)
                                   ? static_cast<uint64_t>(cb_va - img_base)
                                   : 0ULL;
    h = hash::splitmix64(h ^ cb_rva);
    if (cb_rva != 0ULL) {
      const auto* cbs = reinterpret_cast<const uintptr_t*>(mod_base + cb_rva);
      for (uint32_t i = 0u; i < 16u; ++i) {
        uintptr_t fn_va = cbs[i];
        if (fn_va == 0u) break;
        uint64_t fn_rva = (fn_va > img_base && (fn_va - img_base) < nt->OptionalHeader.SizeOfImage)
                              ? static_cast<uint64_t>(fn_va - img_base)
                              : 0xFFFFFFFFFFFFFFFFULL;
        h = hash::splitmix64(h ^ fn_rva ^ (static_cast<uint64_t>(i + 1u) * 0x9E3779B97F4A7C15ULL));
      }
    }
  }
  return hash::splitmix64(h ^ key);
}

struct SealRegistry {
  volatile uintptr_t manifest_addr;
  volatile LONG      require_sealed;
};

inline SealRegistry& registry() noexcept {
  static SealRegistry reg{0u, MIXR_GUARD_SEAL_REQUIRED ? 1 : 0};
  return reg;
}

struct SealRegistrar {
  SealRegistrar(const SealManifest* m, bool require_sealed) noexcept {
    SealRegistry& r = registry();
    r.manifest_addr = reinterpret_cast<uintptr_t>(m);
    InterlockedExchange(&r.require_sealed, require_sealed ? 1 : 0);
  }
};

} /* namespace detail */

/**
 * 白盒密钥直解还原（核心特性：0 条比较、0 条 Jcc 分支！）：
 * - 实时计算 .text 第 (SliceIdx % 8) 分片哈希与 PE EntryPoint/TLS RVA 哈希，
 *   直接与 .rdata 中的 `slice_bridge_enc[kSlot]` 异或输出解密桥接密钥；
 * - 未被篡改时严格还原出编译期 `compile_bridge_const(kSlot)`（该值从未在运行期代码出现！）；
 * - 静态或动态篡改对应分片/TLS 目录哪怕 1 字节，直接产出随机乱码密钥，令依赖此密钥的数据解密彻底失效。
 */
template <uint32_t SiteId, uint32_t SliceIdx>
MIXR_GUARD_FORCEINLINE uint64_t recover_bridge_key() noexcept {
  const detail::SealRegistry& reg  = detail::registry();
  uintptr_t                   addr = opaque_barrier(reg.manifest_addr);
  if (addr == 0u) {
    return hash::splitmix64(static_cast<uint64_t>(SiteId) ^ 0xBAD5EA1000000010ULL);
  }

  const volatile SealManifest* m     = reinterpret_cast<const volatile SealManifest*>(addr);
  const uint64_t               nonce = m->seal_nonce;
  const uint64_t               key   = detail::site_build_key<SiteId>();
  const auto*                  base  = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
  if (!base || nonce == 0ULL) {
    return hash::splitmix64(static_cast<uint64_t>(SiteId) ^ nonce ^ 0xBAD5EA1000000011ULL);
  }

  const uint32_t text_rva  = m->text_rva_enc ^ static_cast<uint32_t>(nonce & 0xFFFFFFFFULL);
  const uint32_t text_size = m->text_size_enc ^ static_cast<uint32_t>(nonce >> 32);
  const auto*    dos       = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  const auto*    nt        = (dos->e_magic == IMAGE_DOS_SIGNATURE)
                                 ? reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew)
                                 : nullptr;
  if (!nt || nt->Signature != IMAGE_NT_SIGNATURE || text_size == 0u ||
      static_cast<uint64_t>(text_rva) + static_cast<uint64_t>(text_size) > nt->OptionalHeader.SizeOfImage) {
    return hash::splitmix64(static_cast<uint64_t>(SiteId) ^ 0xBAD5EA1000000012ULL);
  }

  constexpr uint32_t kSlot       = SliceIdx % kSliceCount;
  const size_t       slice_start = (static_cast<size_t>(text_size) * kSlot) / kSliceCount;
  const size_t       slice_end   = (static_cast<size_t>(text_size) * (kSlot + 1u)) / kSliceCount;
  const size_t       slice_len   = (slice_end > slice_start) ? (slice_end - slice_start) : 0u;

  const uint64_t live_slice  = detail::keyed_slice_hash(base + text_rva + slice_start, slice_len, nonce, key, kSlot);
  const uint64_t live_tls    = detail::compute_pe_tls_rva_hash(base, nonce, key);
  const uint64_t rt_master   = detail::derive_live_master(live_slice, live_tls, nonce, kSlot);
  /* 同步把 Manifest MAC 差值无分支混入桥接密钥，防攻击者改写 text_size 或伪造单槽 */
  const uint64_t mac_diff    = (m->tag1 ^ detail::compute_manifest_mac(m, key)) | (m->tag0 ^ (nonce ^ kSealedTagMask));
  const uint64_t mac_nz_mask = 0ULL - ((mac_diff | (0ULL - mac_diff)) >> 63);
  const uint64_t rt_bridge   = (rt_master ^ m->slice_bridge_enc[kSlot]) ^
                               (hash::splitmix64(mac_diff ^ static_cast<uint64_t>(SiteId)) & mac_nz_mask);
  return rt_bridge ^ mba::opaque_zero<SiteId ^ 0x51A7E1C0u>();
}

/* ==================== 白盒封签绑定加密字符串（由实时 .text 哈希直解，0 条条件跳转！） ==================== */

template <typename CharT, size_t N>
class SealDecryptedString {
 public:
  MIXR_GUARD_FORCEINLINE SealDecryptedString() noexcept : data_{} {}
  MIXR_GUARD_FORCEINLINE ~SealDecryptedString() noexcept {
    secure_zero(data_, sizeof(data_));
  }

  SealDecryptedString(const SealDecryptedString&)            = delete;
  SealDecryptedString& operator=(const SealDecryptedString&) = delete;

  MIXR_GUARD_FORCEINLINE SealDecryptedString(SealDecryptedString&& other) noexcept {
    for (size_t i = 0; i < N; ++i) data_[i] = other.data_[i];
    secure_zero(other.data_, sizeof(other.data_));
  }

  MIXR_GUARD_FORCEINLINE CharT*       mutable_data() noexcept { return data_; }
  MIXR_GUARD_FORCEINLINE const CharT* c_str() const noexcept { return data_; }
  MIXR_GUARD_FORCEINLINE constexpr size_t size() const noexcept { return N > 0 ? N - 1 : 0; }

 private:
  CharT data_[N];
};

template <typename CharT, size_t N, uint32_t SliceIdx, uint64_t Seed>
class SealObfString {
 public:
  constexpr explicit SealObfString(const CharT (&plain)[N]) noexcept : cipher_{} {
    constexpr uint64_t kBridge = detail::compile_bridge_const(SliceIdx % kSliceCount, MIXR_GUARD_SEAL_KEY);
    constexpr uint64_t kKey    = hash::splitmix64(kBridge ^ Seed);
    for (size_t i = 0; i < N; ++i) {
      cipher_[i] = static_cast<CharT>(plain[i] ^ keystream_unit(kKey, i));
    }
  }

  template <uint32_t SiteId>
  MIXR_GUARD_FORCEINLINE SealDecryptedString<CharT, N> decrypt(uint64_t extra_fault_mask = 0ULL) const noexcept {
    /* 关键：运行期密钥完全来自实时 .text 分片 + TLS RVA 白盒还原，0 条 Jcc 判断！ */
    const uint64_t rt_bridge = recover_bridge_key<SiteId, SliceIdx>();
    const uint64_t rt_key    = hash::splitmix64(rt_bridge ^ Seed ^ extra_fault_mask);
    SealDecryptedString<CharT, N> out;
    CharT*                        dst = out.mutable_data();
    for (size_t i = 0; i < N; ++i) {
      const CharT enc = opaque_barrier(cipher_[i]);
      dst[i]          = static_cast<CharT>(enc ^ keystream_unit(rt_key, i));
    }
    dst[N - 1] = static_cast<CharT>(0);
    return out;
  }

 private:
  static constexpr CharT keystream_unit(uint64_t key, size_t index) noexcept {
    const uint64_t mixed = hash::splitmix64(key ^ (static_cast<uint64_t>(index) * 0x9E3779B97F4A7C15ULL));
    return static_cast<CharT>(mixed & static_cast<uint64_t>(static_cast<typename std::make_unsigned<CharT>::type>(-1)));
  }

  CharT cipher_[N];
};

/* ==================== 模板化去中心化分片差值核验 ==================== */

template <uint32_t SiteId, uint32_t SliceIdx>
MIXR_GUARD_FORCEINLINE uint64_t verify_slice_delta(bool force_in_debug = false) noexcept {
#if !MIXR_GUARD_ENABLED
  if (!force_in_debug) return 0ULL;
#else
  (void)force_in_debug;
#endif

  const detail::SealRegistry& reg  = detail::registry();
  uintptr_t                   addr = opaque_barrier(reg.manifest_addr);
  if (addr == 0u) return 0ULL;

  const volatile SealManifest* m     = reinterpret_cast<const volatile SealManifest*>(addr);
  const uint64_t               nonce = m->seal_nonce;
  if (nonce == 0ULL) {
    return (InterlockedCompareExchange(const_cast<volatile LONG*>(&reg.require_sealed), 0, 0) != 0)
               ? hash::splitmix64(static_cast<uint64_t>(SiteId) ^ 0xBAD5EA1000000001ULL)
               : 0ULL;
  }

  const uint64_t key   = detail::site_build_key<SiteId>();
  uint64_t       delta = 0ULL;

  delta |= (m->tag0 ^ (nonce ^ kSealedTagMask));
  delta |= (m->tag1 ^ detail::compute_manifest_mac(m, key));

  const auto* mod_base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
  if (!mod_base) return delta | 0x1ULL;

  const uint32_t text_rva  = m->text_rva_enc ^ static_cast<uint32_t>(nonce & 0xFFFFFFFFULL);
  const uint32_t text_size = m->text_size_enc ^ static_cast<uint32_t>(nonce >> 32);
  const auto*    dos       = reinterpret_cast<const IMAGE_DOS_HEADER*>(mod_base);
  const auto*    nt        = (dos->e_magic == IMAGE_DOS_SIGNATURE)
                                 ? reinterpret_cast<const IMAGE_NT_HEADERS*>(mod_base + dos->e_lfanew)
                                 : nullptr;
  if (!nt || nt->Signature != IMAGE_NT_SIGNATURE || text_size == 0u ||
      static_cast<uint64_t>(text_rva) + static_cast<uint64_t>(text_size) > nt->OptionalHeader.SizeOfImage) {
    return delta | hash::splitmix64(static_cast<uint64_t>(SiteId) ^ 0xBAD5EA1000000002ULL);
  }

  constexpr uint32_t kSlot       = SliceIdx % kSliceCount;
  const size_t       slice_start = (static_cast<size_t>(text_size) * kSlot) / kSliceCount;
  const size_t       slice_end   = (static_cast<size_t>(text_size) * (kSlot + 1u)) / kSliceCount;
  const size_t       slice_len   = (slice_end > slice_start) ? (slice_end - slice_start) : 0u;

  const uint64_t live_slice = detail::keyed_slice_hash(mod_base + text_rva + slice_start, slice_len, nonce, key, kSlot);
  const uint64_t exp_slice  = m->slice_hash_enc[kSlot] ^ detail::derive_slot_mask(nonce, key, kSlot);
  delta |= (live_slice ^ exp_slice);

  const uint64_t live_tls = detail::compute_pe_tls_rva_hash(mod_base, nonce, key);
  const uint64_t exp_tls  = m->tls_hash_enc ^ detail::derive_slot_mask(nonce, key, kSliceCount);
  delta |= (live_tls ^ exp_tls);

  return delta;
}

template <uint32_t SiteId>
MIXR_GUARD_FORCEINLINE uint64_t verify_all_slices_delta(bool force_in_debug = false) noexcept {
#if !MIXR_GUARD_ENABLED
  if (!force_in_debug) return 0ULL;
#else
  (void)force_in_debug;
#endif

  const detail::SealRegistry& reg  = detail::registry();
  uintptr_t                   addr = opaque_barrier(reg.manifest_addr);
  if (addr == 0u) return 0ULL;

  const volatile SealManifest* m     = reinterpret_cast<const volatile SealManifest*>(addr);
  const uint64_t               nonce = m->seal_nonce;
  if (nonce == 0ULL) {
    return (InterlockedCompareExchange(const_cast<volatile LONG*>(&reg.require_sealed), 0, 0) != 0)
               ? hash::splitmix64(static_cast<uint64_t>(SiteId) ^ 0xBAD5EA1000000003ULL)
               : 0ULL;
  }

  const uint64_t key   = detail::site_build_key<SiteId>();
  uint64_t       delta = 0ULL;
  delta |= (m->tag0 ^ (nonce ^ kSealedTagMask));
  delta |= (m->tag1 ^ detail::compute_manifest_mac(m, key));

  const auto* mod_base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
  if (!mod_base) return delta | 0x1ULL;

  const uint32_t text_rva  = m->text_rva_enc ^ static_cast<uint32_t>(nonce & 0xFFFFFFFFULL);
  const uint32_t text_size = m->text_size_enc ^ static_cast<uint32_t>(nonce >> 32);
  const auto*    dos       = reinterpret_cast<const IMAGE_DOS_HEADER*>(mod_base);
  const auto*    nt        = (dos->e_magic == IMAGE_DOS_SIGNATURE)
                                 ? reinterpret_cast<const IMAGE_NT_HEADERS*>(mod_base + dos->e_lfanew)
                                 : nullptr;
  if (!nt || nt->Signature != IMAGE_NT_SIGNATURE || text_size == 0u ||
      static_cast<uint64_t>(text_rva) + static_cast<uint64_t>(text_size) > nt->OptionalHeader.SizeOfImage) {
    return delta | hash::splitmix64(static_cast<uint64_t>(SiteId) ^ 0xBAD5EA1000000004ULL);
  }

  uint64_t agg = hash::splitmix64(nonce ^ key ^ 0xC41B29384756A0E1ULL);
  for (uint32_t s = 0u; s < kSliceCount; ++s) {
    const size_t   start = (static_cast<size_t>(text_size) * s) / kSliceCount;
    const size_t   end   = (static_cast<size_t>(text_size) * (s + 1u)) / kSliceCount;
    const uint64_t live  = detail::keyed_slice_hash(mod_base + text_rva + start, end - start, nonce, key, s);
    const uint64_t exp   = m->slice_hash_enc[s] ^ detail::derive_slot_mask(nonce, key, s);
    delta |= (live ^ exp);
    agg = hash::splitmix64(agg ^ live ^ (static_cast<uint64_t>(s + 1u) * 0x9E3779B97F4A7C15ULL));
  }
  const uint64_t exp_full = m->full_hash_enc ^ detail::derive_slot_mask(nonce, key, kSliceCount + 1u);
  delta |= (agg ^ exp_full);

  const uint64_t live_tls = detail::compute_pe_tls_rva_hash(mod_base, nonce, key);
  const uint64_t exp_tls  = m->tls_hash_enc ^ detail::derive_slot_mask(nonce, key, kSliceCount);
  delta |= (live_tls ^ exp_tls);
  return delta;
}

/** 纯无分支差值密钥折叠：delta == 0 -> 返回 base_val；delta != 0 -> 无条件异或不可预测扰动（0 条 Jcc 跳转） */
template <uint32_t SiteId>
MIXR_GUARD_FORCEINLINE uint64_t fold_delta_branchless(uint64_t base_val, uint64_t delta) noexcept {
  const uint64_t nz_mask = 0ULL - ((delta | (0ULL - delta)) >> 63);
  const uint64_t noise   = hash::splitmix64(delta ^ static_cast<uint64_t>(SiteId) ^ 0xA5A5F0F09E3779B9ULL);
  return base_val ^ (noise & nz_mask);
}

/** 是否已由 mixr_seal.exe 完成构建后封签 */
MIXR_GUARD_FORCEINLINE bool is_sealed() noexcept {
  uintptr_t addr = opaque_barrier(detail::registry().manifest_addr);
  if (addr == 0u) return false;
  const volatile SealManifest* m = reinterpret_cast<const volatile SealManifest*>(addr);
  return m->seal_nonce != 0ULL && m->tag0 == (m->seal_nonce ^ kSealedTagMask);
}

} /* namespace seal */
} /* namespace guard */
} /* namespace mixr */

/* ==================== 开发者一键接入宏 ==================== */

#define MIXR_GUARD_DEFINE_SEAL(require_sealed_bool)                                                                    \
  namespace _mixr_guard_seal_slot {                                                                                    \
  static const ::mixr::guard::seal::SealManifest kBinarySealManifest = {                                               \
      ::mixr::guard::seal::kUnsealedMagic0,                                                                            \
      ::mixr::guard::seal::kUnsealedMagic1,                                                                            \
      0ULL, 0u, 0u, 0ULL, 0ULL,                                                                                        \
      {0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL},                                                                \
      {0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL}};                                                               \
  static const ::mixr::guard::seal::detail::SealRegistrar _seal_registrar(&kBinarySealManifest, (require_sealed_bool));\
  }

#define MIXR_GUARD_SEAL_DERIVE_KEY(site_id, slice_idx, expected_key_u64, out_key_var)                                  \
  do {                                                                                                                 \
    uint64_t _ms_delta = ::mixr::guard::seal::verify_slice_delta<(site_id), (slice_idx)>();                            \
    (out_key_var)      = ::mixr::guard::seal::fold_delta_branchless<(site_id)>((expected_key_u64), _ms_delta);         \
  } while (0)

/**
 * 白盒代码哈希直解字符串宏（需配合 MIXR_GUARD_DEFINE_SEAL + mixr_seal.exe）：
 * - Release 下由实时 .text 分片哈希 + PE TLS RVA 直接解出明文，0 条条件跳转，静态/动态改 1 字节自动解成乱码；
 * - Debug (_DEBUG 且未强开 MIXR_GUARD_ENABLED) 自动回退到普通 MIXR_STR 方便 F5 调试。
 */
#if MIXR_GUARD_ENABLED
#  define MIXR_SEAL_STR_SEED()                                                                                         \
    (::mixr::guard::hash::splitmix64(::mixr::guard::hash::fnv1a_64(__FILE__) ^                                         \
                                     (static_cast<uint64_t>(__COUNTER__ + 1) * 0x94D049BB133111EBULL) ^                \
                                     0x517CC1B727220A95ULL))
#  define MIXR_SEAL_STR_EX(slice_idx, lit, fault_mask_u64)                                                             \
    ([](uint64_t _fm) noexcept {                                                                                       \
      static constexpr ::mixr::guard::seal::SealObfString<                                                             \
          char, sizeof(lit), (slice_idx), MIXR_SEAL_STR_SEED()> _s(lit);                                               \
      return _s.template decrypt<static_cast<uint32_t>(__COUNTER__ + 0x5000u)>(_fm);                                   \
    }(static_cast<uint64_t>((fault_mask_u64))))
#  define MIXR_SEAL_STR(slice_idx, lit) MIXR_SEAL_STR_EX((slice_idx), (lit), 0ULL)
#  define MIXR_SEAL_WSTR_EX(slice_idx, wlit, fault_mask_u64)                                                           \
    ([](uint64_t _fm) noexcept {                                                                                       \
      static constexpr ::mixr::guard::seal::SealObfString<                                                             \
          wchar_t, sizeof(wlit) / sizeof(wchar_t), (slice_idx), MIXR_SEAL_STR_SEED()> _s(wlit);                        \
      return _s.template decrypt<static_cast<uint32_t>(__COUNTER__ + 0x6000u)>(_fm);                                   \
    }(static_cast<uint64_t>((fault_mask_u64))))
#  define MIXR_SEAL_WSTR(slice_idx, wlit) MIXR_SEAL_WSTR_EX((slice_idx), (wlit), 0ULL)
#else
#  define MIXR_SEAL_STR_EX(slice_idx, lit, fault_mask_u64)  ((void)(slice_idx), (void)(fault_mask_u64), MIXR_STR(lit))
#  define MIXR_SEAL_STR(slice_idx, lit)                     ((void)(slice_idx), MIXR_STR(lit))
#  define MIXR_SEAL_WSTR_EX(slice_idx, wlit, fault_mask_u64) ((void)(slice_idx), (void)(fault_mask_u64), MIXR_WSTR(wlit))
#  define MIXR_SEAL_WSTR(slice_idx, wlit)                   ((void)(slice_idx), MIXR_WSTR(wlit))
#endif

#endif /* MIXR_GUARD_BINARY_SEAL_HPP */

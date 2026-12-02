#ifndef MIXR_GUARD_BINARY_SEAL_HPP
#define MIXR_GUARD_BINARY_SEAL_HPP

/**
 * 维度 10（构建后 PE 静态完整性封签 + 去中心化多点内联环形互检网 — 封死静态 Patch 导出新 EXE）：
 *
 * 解决的根问题：
 *   - 纯运行期基线（启动后现场采样 .text 哈希）与 CoW 扫描只能捕获运行期改内存/Hook，
 *     无法发现攻击者用 IDA / patch.py 直接静态修改磁盘 EXE 后重新导出的破解版；
 *   - 单一完整性校验函数可被一刀 patch 返回真值而绕过全部检查。
 *
 * 核心设计：
 *   1. 在 .rdata 保留 128 字节只读封签槽 SealManifest（位于只读数据节而非 .text，不干扰代码哈希），
 *      编译后由零依赖工具 `mixr_seal.exe` 自动扫描 PE 的 .text（8 等分切片）、EntryPoint 与 ASLR 无关的
 *      PE TLS 目录/回调 RVA，以随机 nonce + 项目专属构建密钥加密回填，并立即抹除定位魔数；
 *   2. 提供模板化强制内联校验器 `verify_slice_inline<SiteId, SliceIdx>()`：
 *      - 不存在单一的集中校验函数！每个业务/守护/门控调用点都展开为不同 SiteId、不同 MBA 常量、
 *        校验不同 .text 分片 + TLS RVA + Manifest MAC 的独立机器码片段；
 *      - 采用无分支差值密钥折叠：分片完好时输出精确的派生密钥解锁下游逻辑，静态或动态改动哪怕 1 字节
 *        （包括 NOP 任意跳转、清零 PE TLS 目录、改任意校验点），差值直接静默污染下游密钥。
 */

#include "guard_common.hpp"
#include "opaque_mba.hpp"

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
  uint64_t tag0;                        /* 未封签: kUnsealedMagic0；封签后: seal_nonce ^ kSealedTagMask */
  uint64_t tag1;                        /* 未封签: kUnsealedMagic1；封签后: manifest_mac */
  uint64_t seal_nonce;                  /* 64 位 CSPRNG 封签随机数（0 表示未封签） */
  uint32_t text_rva_enc;                /* .text VirtualAddress ^ static_cast<uint32_t>(nonce) */
  uint32_t text_size_enc;               /* .text 封签字节数 ^ static_cast<uint32_t>(nonce >> 32) */
  uint64_t tls_hash_enc;                /* ASLR 无关 PE EntryPoint + TLS 目录/回调 RVA 摘要 ^ slot_mask(8) */
  uint64_t full_hash_enc;               /* 8 分片聚合总摘要 ^ slot_mask(9) */
  uint64_t slice_hash_enc[kSliceCount]; /* .text 第 0..7 分片带密钥摘要 ^ slot_mask(i) */
};
#pragma pack(pop)

static_assert(sizeof(SealManifest) == 112u || sizeof(SealManifest) == 128u, "Unexpected SealManifest size");

namespace detail {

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
  uint64_t h = hash::splitmix64(m->seal_nonce ^ key ^ 0xA3C59AC3D21E4F71ULL);
  uint64_t meta = (static_cast<uint64_t>(m->text_rva_enc) << 32) | static_cast<uint64_t>(m->text_size_enc);
  h = hash::splitmix64(h ^ meta);
  h = hash::splitmix64(h ^ m->tls_hash_enc);
  h = hash::splitmix64(h ^ m->full_hash_enc);
  for (uint32_t i = 0u; i < kSliceCount; ++i) {
    h = hash::splitmix64(h ^ m->slice_hash_enc[i] ^ (static_cast<uint64_t>(i + 1u) * 0x9E3779B97F4A7C15ULL));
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

/* 进程内只读封签槽位绑定（由 MIXR_GUARD_DEFINE_SEAL 写入 .rdata 地址；未定义时为空表示未启用静态封签） */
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
 * 模板化强制内联分片校验（去中心化，无单一校验函数）：
 * - 检查：Manifest MAC + 封签标志 + .text 第 (SliceIdx % 8) 分片实算哈希 + PE EntryPoint/TLS 目录 RVA 摘要；
 * - 返回 64 位无分支差值 delta：
 *     - delta == 0ULL 表示静态封签与当前内存代码 100% 完好；
 *     - delta != 0ULL 表示静态 EXE 或运行期内存被篡改（哪怕仅 1 字节）或产物未封签（启用强制封签时）。
 */
template <uint32_t SiteId, uint32_t SliceIdx>
MIXR_GUARD_FORCEINLINE uint64_t verify_slice_delta(bool force_in_debug = false) noexcept {
#if !MIXR_GUARD_ENABLED
  if (!force_in_debug) return 0ULL;
#else
  (void)force_in_debug;
#endif

  const detail::SealRegistry& reg  = detail::registry();
  uintptr_t                   addr = opaque_barrier(reg.manifest_addr);
  if (addr == 0u) {
    /* 接入方未调用 MIXR_GUARD_DEFINE_SEAL() 时，默认兼容不误报 */
    return 0ULL;
  }

  const volatile SealManifest* m     = reinterpret_cast<const volatile SealManifest*>(addr);
  const uint64_t               nonce = m->seal_nonce;
  if (nonce == 0ULL) {
    /* 尚未执行 mixr_seal.exe：若启用强制封签则立即返回非零篡改差值 */
    return (InterlockedCompareExchange(const_cast<volatile LONG*>(&reg.require_sealed), 0, 0) != 0)
               ? hash::splitmix64(static_cast<uint64_t>(SiteId) ^ 0xBAD5EA1000000001ULL)
               : 0ULL;
  }

  const uint64_t key   = detail::site_build_key<SiteId>();
  uint64_t       delta = 0ULL;

  /* 1. 校验封签头标志与 Manifest MAC（防篡改 text_size/text_rva 或清空切片） */
  delta |= (m->tag0 ^ (nonce ^ kSealedTagMask));
  delta |= (m->tag1 ^ detail::compute_manifest_mac(m, key));

  /* 2. 定位主模块 .text 切片并实时计算带密钥哈希 */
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

  /* 3. 同步校验 ASLR 无关的 PE EntryPoint + TLS 目录/回调表 RVA 摘要 */
  const uint64_t live_tls = detail::compute_pe_tls_rva_hash(mod_base, nonce, key);
  const uint64_t exp_tls  = m->tls_hash_enc ^ detail::derive_slot_mask(nonce, key, kSliceCount);
  delta |= (live_tls ^ exp_tls);

  return delta;
}

/**
 * 全量 8 分片扫描（供后台守护线程或深度校验轮转使用），返回 0ULL 表示全部 8 分片 + 总摘要 + TLS 完好。
 */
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

/**
 * 放在主程序单个 .cpp 的全局作用域：
 * - 在 .rdata 保留 128 字节只读封签槽供 `mixr_seal.exe` 编译后回填；
 * - require_sealed = true 时（推荐 Release 生产构建），若产物未经封签或被清零封签槽，校验立即判定篡改。
 */
#define MIXR_GUARD_DEFINE_SEAL(require_sealed_bool)                                                                    \
  namespace _mixr_guard_seal_slot {                                                                                    \
  static const ::mixr::guard::seal::SealManifest kBinarySealManifest = {                                               \
      ::mixr::guard::seal::kUnsealedMagic0,                                                                            \
      ::mixr::guard::seal::kUnsealedMagic1,                                                                            \
      0ULL, 0u, 0u, 0ULL, 0ULL,                                                                                        \
      {0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL}};                                                               \
  static const ::mixr::guard::seal::detail::SealRegistrar _seal_registrar(&kBinarySealManifest, (require_sealed_bool));\
  }

/**
 * 去中心化内联分片校验并派生运行期密钥（无分支差值折叠）：
 * - 完好时 out_key_var == expected_key_u64；
 * - 静态/动态篡改任意 1 字节时 out_key_var 静默失真为随机乱码。
 */
#define MIXR_GUARD_SEAL_DERIVE_KEY(site_id, slice_idx, expected_key_u64, out_key_var)                                  \
  do {                                                                                                                 \
    uint64_t _ms_delta = ::mixr::guard::seal::verify_slice_delta<(site_id), (slice_idx)>();                            \
    (out_key_var)      = ::mixr::guard::seal::fold_delta_branchless<(site_id)>((expected_key_u64), _ms_delta);         \
  } while (0)

#endif /* MIXR_GUARD_BINARY_SEAL_HPP */

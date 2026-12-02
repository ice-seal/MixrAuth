#ifndef MIXR_GUARD_OBF_FLOW_HPP
#define MIXR_GUARD_OBF_FLOW_HPP

/**
 * 维度 12（抗静态反汇编 / 抗 AI 结构混淆、无分支密钥派发、控制流平坦化与主动蜜罐 — 100% 兼容 /guard:cf）：
 *
 * 针对自动化静态反汇编（dump.py / IDA-MCP / 函数调用索引）与单点门控 NOP 的 4 个通用原语：
 *   1. ObfCall / MIXR_OBF_CALL(fn, salt)：
 *      以编译期盐 + KUSER_SHARED_DATA 运行期不变量 MBA 拆解函数指针后间接调用，
 *      斩断静态 call rel32 交叉引用图，同时保持对 MSVC /guard:cf (CFG) 的 100% 合法兼容；
 *   2. KeyedDispatchEntry<FnPtr>（无分支密钥解锁派发槽）：
 *      将真实业务函数指针与静默毒化/诱饵桩指针绑定到一个运行期派生密钥上；
 *      调用时通过无分支位掩码选择目标——密钥完好进入真实逻辑，若上游门控被 NOP 或静态封签失真，
 *      不走任何可被 NOP 的 if/jnz 分支，直接无缝滑入静默毒化桩；
 *   3. MIXR_CFF_*（MBA 编码控制流平坦化状态机）：
 *      打散 main() 或核心流程中的线性条件跳转集群，使静态补丁无法通过区间 NOP 直接滑入核心循环；
 *   4. HoneyTrap<T>（主动蜜罐诱饵变量）：
 *      在 .data/.bss 中暴露看似普通的明文授权/缓存标志，后台绑定加密影子校验；
 *      一旦攻击者用 memscan.py / CE / 静态补丁修改诱饵值，立刻触发 THREAT_HONEY_TRIGGERED。
 */

#include "guard_common.hpp"
#include "opaque_mba.hpp"
#include "protected_mem.hpp"
#include "binary_seal.hpp"

namespace mixr {
namespace guard {
namespace flow {

/* ==================== 1. CFG 兼容的间接加密函数调用 ==================== */

template <typename FnPtr, uint64_t Salt>
class ObfCall {
 public:
  static_assert(std::is_pointer<FnPtr>::value, "ObfCall requires a function pointer type");

  MIXR_GUARD_FORCEINLINE explicit ObfCall(FnPtr fn) noexcept {
    const uintptr_t raw = reinterpret_cast<uintptr_t>(fn);
    const uintptr_t m   = static_cast<uintptr_t>(hash::splitmix64(Salt ^ 0xA24BAED4963EE407ULL));
    enc_lo_             = (raw ^ m) ^ static_cast<uintptr_t>(mba::opaque_zero<static_cast<uint32_t>(Salt & 0xFFFFFFFFu)>());
    mask_               = m ^ static_cast<uintptr_t>(mba::opaque_zero<static_cast<uint32_t>(Salt >> 32)>());
  }

  MIXR_GUARD_FORCEINLINE FnPtr get() const noexcept {
    uintptr_t a = opaque_barrier(enc_lo_);
    uintptr_t b = opaque_barrier(mask_);
    return reinterpret_cast<FnPtr>(a ^ b);
  }

 private:
  uintptr_t enc_lo_;
  uintptr_t mask_;
};

template <uint64_t Salt, typename FnPtr>
MIXR_GUARD_FORCEINLINE FnPtr obf_fn_ptr(FnPtr fn) noexcept {
  ObfCall<FnPtr, Salt> w(fn);
  return w.get();
}

/* ==================== 2. 无分支密钥耦合函数派发槽（消灭 if(ok) call real else fail） ==================== */

template <typename FnPtr>
class KeyedDispatchEntry {
 public:
  static_assert(std::is_pointer<FnPtr>::value, "KeyedDispatchEntry requires a function pointer type");

  MIXR_GUARD_FORCEINLINE KeyedDispatchEntry() noexcept
      : mask_(0u),
        real_enc_(0u),
        poison_enc_(0u),
        expected_key_enc_(0ULL) {}

  MIXR_GUARD_FORCEINLINE void bind(FnPtr real_fn, FnPtr poison_fn, uint64_t expected_key) noexcept {
    const uint64_t  rnd = runtime_random_u64();
    const uintptr_t m   = static_cast<uintptr_t>(hash::splitmix64(rnd ^ 0x517CC1B727220A95ULL));
    mask_               = m;
    real_enc_           = reinterpret_cast<uintptr_t>(real_fn) ^ m;
    poison_enc_         = reinterpret_cast<uintptr_t>(poison_fn) ^ m;
    expected_key_enc_   = expected_key ^ hash::splitmix64(static_cast<uint64_t>(m) ^ 0x9E3779B97F4A7C15ULL);
  }

  /* 无分支解析：仅当 live_key 严格等于 expected_key 时返回 real_fn，否则静默落入 poison_fn（100% CFG 合法） */
  MIXR_GUARD_FORCEINLINE FnPtr resolve(uint64_t live_key) const noexcept {
    const uintptr_t m       = opaque_barrier(mask_);
    const uint64_t  exp_key = opaque_barrier(expected_key_enc_) ^
                              hash::splitmix64(static_cast<uint64_t>(m) ^ 0x9E3779B97F4A7C15ULL);
    const uint64_t  diff    = opaque_barrier(live_key ^ exp_key);
    /* diff == 0 -> all_ones = ~0；diff != 0 -> all_ones = 0（纯位运算，无条件跳转） */
    const uint64_t  nz      = (diff | (0ULL - diff)) >> 63; /* 0 if diff==0, 1 if diff!=0 */
    const uintptr_t use_bad = static_cast<uintptr_t>(0ULL - nz);
    const uintptr_t use_ok  = ~use_bad;
    const uintptr_t real_p  = opaque_barrier(real_enc_) ^ m;
    const uintptr_t bad_p   = opaque_barrier(poison_enc_) ^ m;
    return reinterpret_cast<FnPtr>((real_p & use_ok) | (bad_p & use_bad));
  }

  MIXR_GUARD_FORCEINLINE void clear() noexcept {
    mask_             = 0u;
    real_enc_         = 0u;
    poison_enc_       = 0u;
    expected_key_enc_ = 0ULL;
  }

 private:
  uintptr_t mask_;
  uintptr_t real_enc_;
  uintptr_t poison_enc_;
  uint64_t  expected_key_enc_;
};

/* ==================== 3. 控制流平坦化状态编码器（防折叠为线性跳转） ==================== */

namespace detail {

static constexpr uint32_t kCffMul = 0x9E3779B1u;
static constexpr uint32_t kCffInv = 0x0E8B2F51u;
static_assert(static_cast<uint32_t>(kCffMul * kCffInv) == 1u, "kCffMul and kCffInv must be multiplicative inverses mod 2^32");

template <uint32_t Key>
MIXR_GUARD_FORCEINLINE uint32_t cff_encode(uint32_t logical_state) noexcept {
  uint32_t k = Key ^ static_cast<uint32_t>(mba::opaque_zero<Key>());
  return opaque_barrier((logical_state * kCffMul) ^ k);
}

template <uint32_t Key>
MIXR_GUARD_FORCEINLINE uint32_t cff_decode(uint32_t encoded_state) noexcept {
  uint32_t k = Key ^ static_cast<uint32_t>(mba::opaque_zero<Key ^ 0x5A5A5A5Au>());
  return (opaque_barrier(encoded_state) ^ k) * kCffInv;
}

} /* namespace detail */

/* ==================== 4. 主动蜜罐诱饵（捕获 memscan.py / CE / 静态补丁修改假标志） ==================== */

class HoneyTrapU64 {
 public:
  MIXR_GUARD_FORCEINLINE explicit HoneyTrapU64(uint64_t decoy_initial = 0ULL) noexcept
      : decoy_visible_(decoy_initial),
        shadow_expected_(decoy_initial ^ kShadowBias) {}

  /* 供外部读取诱饵明文地址（看似正常被引用，防被链接器优化剔除） */
  MIXR_GUARD_FORCEINLINE uint64_t peek_decoy() const noexcept {
    return decoy_visible_;
  }

  /* 校验诱饵明文是否被外部工具或静态补丁篡改；完好返回 THREAT_NONE，遭改返回 THREAT_HONEY_TRIGGERED */
  MIXR_GUARD_FORCEINLINE uint32_t check() const noexcept {
    bool     ok  = false;
    uint64_t exp = shadow_expected_.get(&ok) ^ kShadowBias;
    if (!ok) return THREAT_HONEY_TRIGGERED | THREAT_MEM_TAMPER;
    uint64_t cur = decoy_visible_;
    return (opaque_barrier(cur) == opaque_barrier(exp)) ? THREAT_NONE : THREAT_HONEY_TRIGGERED;
  }

  /* 合法程序内部若需刷新诱饵值（仅用于测试模拟合法更新） */
  MIXR_GUARD_FORCEINLINE void reset(uint64_t new_decoy) noexcept {
    decoy_visible_ = new_decoy;
    shadow_expected_.set(new_decoy ^ kShadowBias);
  }

 private:
  static constexpr uint64_t kShadowBias = 0xC6BC279692B5C323ULL;
  volatile uint64_t         decoy_visible_;
  ProtectedValue<uint64_t>  shadow_expected_;
};

/* ==================== 5. 函数入口动态解密凭据（彻底击碎 patch 入口为 mov eax, 1; ret） ==================== */

/**
 * 通用函数入口/输出动态解包凭据：
 * - 调用方调用 prepare(expected_secret) 生成带运行期随机挑战的加密载体（初始 unlocked_ 为随机垃圾）；
 * - 被调函数必须真实执行入口解密与核心业务，并调用 fulfill(work_proof, seal_delta) 在内部原位解出 secret；
 * - 若攻击者把被调函数入口直接 patch 为 `mov eax, 1; ret`，unlocked_ 永远不会解密，
 *   调用方直接拿 unlocked_ 当后续密钥/状态机输入时自动崩溃或落入毒化桩（0 条 `if (ret == 1)` 门控可 NOP）。
 */
class EntryReceipt {
 public:
  MIXR_GUARD_FORCEINLINE EntryReceipt() noexcept
      : challenge_(0ULL),
        nonce_(0ULL),
        enc_secret_(0ULL),
        unlocked_(0ULL),
        entry_mask_(0ULL) {}

  MIXR_GUARD_FORCEINLINE void prepare(uint64_t expected_secret) noexcept {
    challenge_  = runtime_random_u64();
    nonce_      = runtime_random_u64();
    entry_mask_ = hash::splitmix64(challenge_ ^ nonce_ ^ 0x4E8D219A5C73B601ULL);
    enc_secret_ = expected_secret ^ entry_mask_;
    unlocked_   = runtime_random_u64() | 1ULL; /* 未被被调函数真实解开前必为随机垃圾 */
  }

  /* 放在被调函数入口：动态计算运行期入口掩码（破坏标准函数入口模式并绑定 .text 分片差值） */
  template <uint32_t SiteId, uint32_t SliceIdx>
  MIXR_GUARD_FORCEINLINE uint64_t begin_callee(bool force_in_debug = false) noexcept {
    const uint64_t sd   = seal::verify_slice_delta<SiteId, SliceIdx>(force_in_debug);
    const uint64_t mask = hash::splitmix64(opaque_barrier(challenge_) ^ opaque_barrier(nonce_) ^ 0x4E8D219A5C73B601ULL);
    return seal::fold_delta_branchless<SiteId>(mask, sd);
  }

  /* 被调函数核心逻辑真实完成后调用：用入口解出的 mask 与真实业务证明 work_proof 解开载体 */
  MIXR_GUARD_FORCEINLINE void fulfill(uint64_t callee_mask, uint64_t work_proof) noexcept {
    const uint64_t wp_mix = hash::splitmix64(work_proof ^ opaque_barrier(challenge_));
    unlocked_             = (opaque_barrier(enc_secret_) ^ callee_mask) ^ wp_mix;
  }

  /* 调用方取回：用预期业务证明反演还原 secret（仅当被调函数真实执行且未篡改时严格等于 expected_secret） */
  MIXR_GUARD_FORCEINLINE uint64_t consume(uint64_t expected_work_proof) const noexcept {
    const uint64_t wp_mix = hash::splitmix64(expected_work_proof ^ opaque_barrier(challenge_));
    return opaque_barrier(unlocked_) ^ wp_mix;
  }

  MIXR_GUARD_FORCEINLINE void clear() noexcept {
    challenge_  = 0ULL;
    nonce_      = 0ULL;
    enc_secret_ = 0ULL;
    unlocked_   = 0ULL;
    entry_mask_ = 0ULL;
  }

 private:
  uint64_t          challenge_;
  uint64_t          nonce_;
  uint64_t          enc_secret_;
  volatile uint64_t unlocked_;
  uint64_t          entry_mask_;
};

} /* namespace flow */
} /* namespace guard */
} /* namespace mixr */

/* ==================== 开发者一键宏 ==================== */

/** CFG 兼容间接加密调用：MIXR_OBF_CALL(my_func, 0x12345678ULL)(arg1, arg2) */
#define MIXR_OBF_CALL(fn, salt_u64) (::mixr::guard::flow::obf_fn_ptr<(salt_u64)>((fn)))

/**
 * MBA 编码控制流平坦化状态机：
 *   MIXR_CFF_BEGIN(0x41F29C13u, 1u)
 *     MIXR_CFF_CASE(1u) { ... MIXR_CFF_NEXT(0x41F29C13u, 2u); }
 *     MIXR_CFF_CASE(2u) { ... MIXR_CFF_BREAK(0x41F29C13u); }
 *   MIXR_CFF_END()
 */
#define MIXR_CFF_BEGIN(cff_key, init_state)                                                                            \
  for (uint32_t _mixr_cff_enc = ::mixr::guard::flow::detail::cff_encode<(cff_key)>((init_state)),                      \
                _mixr_cff_run = 1u;                                                                                    \
       _mixr_cff_run != 0u && ::mixr::guard::flow::detail::cff_decode<(cff_key)>(_mixr_cff_enc) != 0u;) {              \
    switch (::mixr::guard::flow::detail::cff_decode<(cff_key)>(_mixr_cff_enc)) {

#define MIXR_CFF_CASE(state_num)                                                                                       \
    case (state_num):

#define MIXR_CFF_NEXT(cff_key, next_state)                                                                             \
      _mixr_cff_enc = ::mixr::guard::flow::detail::cff_encode<(cff_key)>((next_state));                                \
      break

/* 无分支状态切换：cond_zero_is_ok_u64 == 0 切到 ok_state，非 0 切到 bad_state（纯位运算，0 条 0F 8x 远跳） */
#define MIXR_CFF_SELECT(cff_key, cond_zero_is_ok_u64, ok_state, bad_state)                                             \
      do {                                                                                                             \
        const uint64_t _mc_c  = static_cast<uint64_t>((cond_zero_is_ok_u64));                                          \
        const uint64_t _mc_nz = (_mc_c | (0ULL - _mc_c)) >> 63;                                                        \
        const uint32_t _mc_m  = 0u - static_cast<uint32_t>(_mc_nz);                                                    \
        const uint32_t _mc_st = (static_cast<uint32_t>((ok_state)) & ~_mc_m) |                                         \
                                (static_cast<uint32_t>((bad_state)) & _mc_m);                                          \
        _mixr_cff_enc         = ::mixr::guard::flow::detail::cff_encode<(cff_key)>(_mc_st);                            \
      } while (0);                                                                                                     \
      break

/* 封签耦合无分支切态：同时把实时 .text 分片封签差值无分支折入状态选择，静态补丁自动导向 bad_state（0 条 Jcc） */
#define MIXR_CFF_SEAL_SELECT(cff_key, site_id, slice_idx, cond_zero_is_ok_u64, ok_state, bad_state)                    \
      do {                                                                                                             \
        const uint64_t _ms_sd = ::mixr::guard::seal::verify_slice_delta<(site_id), (slice_idx)>();                     \
        const uint64_t _ms_c  = static_cast<uint64_t>((cond_zero_is_ok_u64)) | _ms_sd;                                 \
        const uint64_t _ms_nz = (_ms_c | (0ULL - _ms_c)) >> 63;                                                        \
        const uint32_t _ms_m  = 0u - static_cast<uint32_t>(_ms_nz);                                                    \
        const uint32_t _ms_st = (static_cast<uint32_t>((ok_state)) & ~_ms_m) |                                         \
                                (static_cast<uint32_t>((bad_state)) & _ms_m);                                          \
        _mixr_cff_enc         = ::mixr::guard::flow::detail::cff_encode<(cff_key)>(_ms_st);                            \
      } while (0);                                                                                                     \
      break

#define MIXR_CFF_BREAK(cff_key)                                                                                        \
      _mixr_cff_enc = ::mixr::guard::flow::detail::cff_encode<(cff_key)>(0u);                                          \
      _mixr_cff_run = 0u;                                                                                              \
      break

#define MIXR_CFF_END()                                                                                                 \
    default:                                                                                                           \
      _mixr_cff_run = 0u;                                                                                              \
      break;                                                                                                           \
    }                                                                                                                  \
  }

#endif /* MIXR_GUARD_OBF_FLOW_HPP */

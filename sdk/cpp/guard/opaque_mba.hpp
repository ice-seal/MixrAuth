#ifndef MIXR_GUARD_OPAQUE_MBA_HPP
#define MIXR_GUARD_OPAQUE_MBA_HPP

/**
 * 维度 2 / 6（防单字节爆破 / 防符号求解）：
 * - MBA（Mixed Boolean-Arithmetic）混合布尔算术恒等变换；
 * - 环境绑定不透明谓词（结合数论恒等式与 KUSER_SHARED_DATA 运行期输入），
 *   使编译器优化与静态反编译难以将其直接坍缩为单一 test/jz 指令。
 *
 * 用法：
 *   if (MIXR_OPAQUE_EQ(rc, 0)) { ... }
 *   if (MIXR_OPAQUE_TRUE(is_authorized)) { ... }
 */

#include "guard_common.hpp"

namespace mixr {
namespace guard {
namespace mba {

/* ==================== MBA 混合布尔算术等价原语 ==================== */

/* 两层 MBA 加法：x + y == (x ^ y) + 2*(x & y) */
MIXR_GUARD_FORCEINLINE uint64_t add64(uint64_t x, uint64_t y) noexcept {
  uint64_t bx = opaque_barrier(x);
  uint64_t by = opaque_barrier(y);
  uint64_t x_xor_y = (bx | by) - (bx & by);
  uint64_t x_and_y = bx & by;
  return x_xor_y + (x_and_y << 1);
}

/* MBA 减法：x - y == (x ^ y) - 2*((~x) & y) */
MIXR_GUARD_FORCEINLINE uint64_t sub64(uint64_t x, uint64_t y) noexcept {
  uint64_t bx = opaque_barrier(x);
  uint64_t by = opaque_barrier(y);
  uint64_t x_xor_y = (bx | by) - (bx & by);
  uint64_t borrow  = (~bx) & by;
  return x_xor_y - (borrow << 1);
}

/* MBA 异或：x ^ y == (x + y) - 2*(x & y) */
MIXR_GUARD_FORCEINLINE uint64_t xor64(uint64_t x, uint64_t y) noexcept {
  uint64_t bx = opaque_barrier(x);
  uint64_t by = opaque_barrier(y);
  return (bx + by) - ((bx & by) << 1);
}

/* ==================== 环境绑定不透明谓词 ==================== */

/* 基于运行期内核共享页熵与数论恒等式的恒真谓词（防止静态折叠与轻量模拟器脱离环境） */
template <uint64_t Seed>
MIXR_GUARD_FORCEINLINE bool opaque_true() noexcept {
  uint64_t env_tick = kuser::interrupt_time_100ns();
  uint32_t mult     = kuser::tick_multiplier();
  uint64_t x        = opaque_barrier(env_tick ^ Seed ^ static_cast<uint64_t>(mult));

  /* 恒等式 1：任意整数 x 满足 x * (x + 1) 必为偶数 */
  uint64_t c1 = ((x * (x + 1ULL)) & 1ULL);

  /* 恒等式 2：任意整数平方 mod 4 只能为 0 或 1，绝不等于 2 或 3（无分支取 bit 1） */
  uint64_t sq_mod4 = (x * x) & 3ULL;
  uint64_t c2      = (sq_mod4 >> 1) & 1ULL;

  /* 恒等式 3：Windows 真实运行环境中 KUSER_SHARED_DATA.TickCountMultiplier 恒非零（无分支） */
  uint64_t m64 = static_cast<uint64_t>(mult);
  uint64_t c3  = 1ULL - ((m64 | (0ULL - m64)) >> 63);

  /* 恒等式 4：MBA 双向逆运算恒等 sub(add(x, Seed), Seed) == x */
  uint64_t roundtrip = sub64(add64(x, Seed), Seed);
  uint64_t c4        = xor64(roundtrip, x);

  return (c1 | c2 | c3 | c4) == 0ULL;
}

template <uint64_t Seed>
MIXR_GUARD_FORCEINLINE bool opaque_false() noexcept {
  return !opaque_true<Seed>();
}

/* 轻量环境绑定恒零值（纯无分支位算术，0 条条件跳转，阻止编译器折叠与跨调用点 COMDAT 合并） */
template <uint64_t Seed>
MIXR_GUARD_FORCEINLINE uint64_t opaque_zero() noexcept {
  uint64_t maj = static_cast<uint64_t>(kuser::nt_major_version());
  uint64_t x   = opaque_barrier(maj ^ Seed);
  uint64_t z1  = (x * (x + 1ULL)) & 1ULL;
  /* maj != 0 -> is_zero = 0 -> mask = 0；maj == 0 -> mask = ~0 */
  uint64_t is_zero = 1ULL - ((maj | (0ULL - maj)) >> 63);
  uint64_t z2      = (0ULL - is_zero) & (Seed | 1ULL);
  return z1 | z2;
}

/* ==================== 抗单点折叠的混淆比较原语 ==================== */

template <uint64_t Seed, typename T, typename U>
MIXR_GUARD_FORCEINLINE bool eq(T lhs, U rhs) noexcept {
  uint64_t a = static_cast<uint64_t>(lhs);
  uint64_t b = static_cast<uint64_t>(rhs);

  /* 将两操作数分别经 MBA 仿射映射后再做哈希比对，避免直接生成 cmp reg, imm */
  uint64_t k  = opaque_barrier(hash::splitmix64(Seed ^ kuser::tick_multiplier()));
  uint64_t ma = add64(xor64(a, k), Seed);
  uint64_t mb = add64(xor64(b, k), Seed);
  uint64_t d1 = sub64(ma, mb);
  uint64_t d2 = xor64(hash::splitmix64(ma), hash::splitmix64(mb));

  bool inv_ok = opaque_true<Seed ^ 0x9E3779B97F4A7C15ULL>();
  return ((d1 | d2) == 0ULL) && inv_ok;
}

template <uint64_t Seed, typename T, typename U>
MIXR_GUARD_FORCEINLINE bool neq(T lhs, U rhs) noexcept {
  return !eq<Seed>(lhs, rhs) && opaque_true<Seed ^ 0xBF58476D1CE4E5B9ULL>();
}

template <uint64_t Seed>
MIXR_GUARD_FORCEINLINE bool truthy(bool cond) noexcept {
  uint64_t v = cond ? (Seed | 1ULL) : 0ULL;
  return neq<Seed>(v, 0ULL);
}

} /* namespace mba */
} /* namespace guard */
} /* namespace mixr */

/* 兼容 MSVC Debug /ZI（不依赖 __LINE__），纯编译期 __COUNTER__ + 文件名哈希种子 */
#define MIXR_MBA_SITE_SEED()                                                                                           \
  (::mixr::guard::hash::splitmix64(::mixr::guard::hash::fnv1a_64(__FILE__) ^                                           \
                                   (static_cast<uint64_t>(__COUNTER__ + 1) * 0x94D049BB133111EBULL) ^                  \
                                   0x2545F4914F6CDD1DULL))

#define MIXR_OPAQUE_TRUE(cond) (::mixr::guard::mba::truthy<MIXR_MBA_SITE_SEED()>(static_cast<bool>(cond)))
#define MIXR_OPAQUE_EQ(a, b)   (::mixr::guard::mba::eq<MIXR_MBA_SITE_SEED()>((a), (b)))
#define MIXR_OPAQUE_NEQ(a, b)  (::mixr::guard::mba::neq<MIXR_MBA_SITE_SEED()>((a), (b)))

#endif /* MIXR_GUARD_OPAQUE_MBA_HPP */

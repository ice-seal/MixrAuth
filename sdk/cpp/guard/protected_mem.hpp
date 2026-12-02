#ifndef MIXR_GUARD_PROTECTED_MEM_HPP
#define MIXR_GUARD_PROTECTED_MEM_HPP

/**
 * 维度 5 / 8（防内存扫描 / 防 CE 改值 / 校验值驱动密钥派生）：
 * - ProtectedValue<T> 与 ProtectedBytes<N> 在 RAM 中全程以运行期随机 64 位掩码加密存储，
 *   每次写入自动轮换掩码，并提供 rotate() 供心跳/主循环周期性刷新内存字节形态；
 * - 内置绑定对象地址的 64 位完整性校验标签（MAC），一旦外部工具修改内存字节立即检出；
 * - 支持 Check-to-Key Coupling（bind_integrity / get_with_integrity）：将外部代码/环境完整性摘要
 *   直接混入解掩码密钥，若代码被篡改则读取结果静默失效，不依赖单一 if(tampered) 分支；
 * - 析构时自动通过 secure_zero 擦除全部内部状态。
 */

#include "guard_common.hpp"

namespace mixr {
namespace guard {

namespace detail {

MIXR_GUARD_FORCEINLINE uint8_t mask_byte_at(uint64_t key, size_t idx) noexcept {
  uint64_t k = hash::splitmix64(key ^ (static_cast<uint64_t>(idx) * 0x9E3779B97F4A7C15ULL + 0xA0761D6478BD642FULL));
  return static_cast<uint8_t>(k & 0xFFu);
}

MIXR_GUARD_FORCEINLINE uint8_t rotl8(uint8_t v, unsigned int r) noexcept {
  unsigned int s = r & 7u;
  return static_cast<uint8_t>((v << s) | (v >> ((8u - s) & 7u)));
}

MIXR_GUARD_FORCEINLINE uint8_t rotr8(uint8_t v, unsigned int r) noexcept {
  unsigned int s = r & 7u;
  return static_cast<uint8_t>((v >> s) | (v << ((8u - s) & 7u)));
}

MIXR_GUARD_FORCEINLINE uint64_t compute_mem_mac(
    const uint8_t* enc,
    size_t         len,
    uint64_t       mask,
    uint64_t       salt,
    uintptr_t      self_addr,
    uint64_t       integrity_digest) noexcept {
  uint64_t h = hash::splitmix64(mask ^ salt ^ static_cast<uint64_t>(self_addr) ^ integrity_digest);
  h = hash::fnv1a_64_bytes(enc, len, h ^ 0xE7037ED1A0B428DBULL);
  return hash::splitmix64(h ^ (static_cast<uint64_t>(len) * 0xBF58476D1CE4E5B9ULL));
}

} /* namespace detail */

/**
 * 动态随机掩码保护单值容器（支持任意可平凡拷贝类型：int / bool / uint64_t / double / POD 结构体）。
 * 禁止直接拷贝/移动，以保证地址绑定 MAC 有效。
 */
template <typename T>
class ProtectedValue {
  static_assert(std::is_trivially_copyable<T>::value, "ProtectedValue<T> requires a trivially copyable type");

 public:
  MIXR_GUARD_FORCEINLINE ProtectedValue() noexcept
      : mask_(0ULL), salt_(0ULL), mac_(0ULL) {
    T zero_val{};
    store_internal(zero_val, 0ULL);
  }

  MIXR_GUARD_FORCEINLINE explicit ProtectedValue(const T& initial, uint64_t integrity_digest = 0ULL) noexcept
      : mask_(0ULL), salt_(0ULL), mac_(0ULL) {
    store_internal(initial, integrity_digest);
  }

  ProtectedValue(const ProtectedValue&) = delete;
  ProtectedValue& operator=(const ProtectedValue&) = delete;
  ProtectedValue(ProtectedValue&&) = delete;
  ProtectedValue& operator=(ProtectedValue&&) = delete;

  MIXR_GUARD_FORCEINLINE ~ProtectedValue() noexcept {
    secure_zero(enc_, sizeof(enc_));
    secure_zero(&mask_, sizeof(mask_));
    secure_zero(&salt_, sizeof(salt_));
    secure_zero(&mac_, sizeof(mac_));
  }

  /* 写入新值并自动轮换随机掩码（同一逻辑值连续写入也会产生完全不同的内存字节） */
  MIXR_GUARD_FORCEINLINE void set(const T& val, uint64_t integrity_digest = 0ULL) noexcept {
    store_internal(val, integrity_digest);
  }

  /* 绑定或重绑外部代码/环境完整性摘要（对象内绝不明文保存摘要本身） */
  MIXR_GUARD_FORCEINLINE bool bind_integrity(uint64_t expected_digest, uint64_t prev_digest = 0ULL) noexcept {
    bool ok = false;
    T    cur = load_internal(prev_digest, &ok);
    if (!ok) {
      secure_zero(&cur, sizeof(cur));
      return false;
    }
    store_internal(cur, expected_digest);
    secure_zero(&cur, sizeof(cur));
    return true;
  }

  /* 常规读取（未绑定额外完整性摘要时使用）；若内存被外部篡改，out_valid=false 且返回零值 */
  MIXR_GUARD_FORCEINLINE T get(bool* out_valid = nullptr) const noexcept {
    return load_internal(0ULL, out_valid);
  }

  /* 校验值密钥耦合读取：仅当内存完好且 current_digest 与绑定摘要一致时才能还原正确值 */
  MIXR_GUARD_FORCEINLINE T get_with_integrity(uint64_t current_digest, bool* out_valid = nullptr) const noexcept {
    return load_internal(current_digest, out_valid);
  }

  /* 仅检查内存完整性（不暴露明文） */
  MIXR_GUARD_FORCEINLINE bool is_intact(uint64_t current_digest = 0ULL) const noexcept {
    uint64_t expected = detail::compute_mem_mac(
        enc_,
        sizeof(T),
        mask_,
        salt_,
        reinterpret_cast<uintptr_t>(this),
        current_digest);
    return opaque_barrier(expected) == opaque_barrier(mac_);
  }

  /* 轮换内存掩码（不改变逻辑值，彻底刷新 RAM 中的字节分布） */
  MIXR_GUARD_FORCEINLINE bool rotate(uint64_t current_digest = 0ULL) noexcept {
    bool ok = false;
    T    cur = load_internal(current_digest, &ok);
    if (!ok) {
      secure_zero(&cur, sizeof(cur));
      return false;
    }
    store_internal(cur, current_digest);
    secure_zero(&cur, sizeof(cur));
    return true;
  }

 private:
  MIXR_GUARD_FORCEINLINE void store_internal(const T& val, uint64_t integrity_digest) noexcept {
    uint8_t raw[sizeof(T)];
    std::memcpy(raw, &val, sizeof(T));

    uint64_t new_mask = runtime_random_u64();
    uint64_t new_salt = runtime_random_u64();
    uint64_t eff_key  = hash::splitmix64(new_mask ^ new_salt ^ integrity_digest);
    unsigned int rot  = static_cast<unsigned int>((eff_key & 5u) + 1u);

    for (size_t i = 0; i < sizeof(T); ++i) {
      uint8_t b = static_cast<uint8_t>(raw[i] ^ detail::mask_byte_at(eff_key, i));
      enc_[i]   = detail::rotl8(b, rot + static_cast<unsigned int>(i));
    }
    mask_ = new_mask;
    salt_ = new_salt;
    mac_  = detail::compute_mem_mac(
        enc_,
        sizeof(T),
        mask_,
        salt_,
        reinterpret_cast<uintptr_t>(this),
        integrity_digest);

    secure_zero(raw, sizeof(raw));
  }

  MIXR_GUARD_FORCEINLINE T load_internal(uint64_t current_digest, bool* out_valid) const noexcept {
    uint64_t expected = detail::compute_mem_mac(
        enc_,
        sizeof(T),
        mask_,
        salt_,
        reinterpret_cast<uintptr_t>(this),
        current_digest);
    if (opaque_barrier(expected) != opaque_barrier(mac_)) {
      if (out_valid) *out_valid = false;
      T zero_val{};
      return zero_val;
    }

    uint64_t     eff_key = hash::splitmix64(mask_ ^ salt_ ^ current_digest);
    unsigned int rot     = static_cast<unsigned int>((eff_key & 5u) + 1u);
    uint8_t      raw[sizeof(T)];
    for (size_t i = 0; i < sizeof(T); ++i) {
      uint8_t b = detail::rotr8(enc_[i], rot + static_cast<unsigned int>(i));
      raw[i]    = static_cast<uint8_t>(b ^ detail::mask_byte_at(eff_key, i));
    }

    T result{};
    std::memcpy(&result, raw, sizeof(T));
    secure_zero(raw, sizeof(raw));
    if (out_valid) *out_valid = true;
    return result;
  }

  uint8_t  enc_[sizeof(T)];
  uint64_t mask_;
  uint64_t salt_;
  uint64_t mac_;
};

/**
 * 动态随机掩码保护定长字节缓冲区（适合存放公钥、卡密、令牌、对称密钥等敏感数据）。
 */
template <size_t Capacity>
class ProtectedBytes {
  static_assert(Capacity > 0u, "ProtectedBytes<Capacity> requires Capacity > 0");

 public:
  MIXR_GUARD_FORCEINLINE ProtectedBytes() noexcept
      : len_(0u), mask_(0ULL), salt_(0ULL), mac_(0ULL) {
    clear();
  }

  ProtectedBytes(const ProtectedBytes&) = delete;
  ProtectedBytes& operator=(const ProtectedBytes&) = delete;
  ProtectedBytes(ProtectedBytes&&) = delete;
  ProtectedBytes& operator=(ProtectedBytes&&) = delete;

  MIXR_GUARD_FORCEINLINE ~ProtectedBytes() noexcept {
    secure_zero(enc_, sizeof(enc_));
    secure_zero(&len_, sizeof(len_));
    secure_zero(&mask_, sizeof(mask_));
    secure_zero(&salt_, sizeof(salt_));
    secure_zero(&mac_, sizeof(mac_));
  }

  MIXR_GUARD_FORCEINLINE void clear() noexcept {
    uint8_t dummy = 0u;
    set(&dummy, 0u, 0ULL);
  }

  /* 写入字节块（自动轮换掩码，剩余空间填充随机噪声防长度侧信道） */
  MIXR_GUARD_FORCEINLINE bool set(const void* data, size_t len, uint64_t integrity_digest = 0ULL) noexcept {
    if (len > Capacity || (len > 0u && !data)) return false;

    uint64_t     new_mask = runtime_random_u64();
    uint64_t     new_salt = runtime_random_u64();
    uint64_t     eff_key  = hash::splitmix64(new_mask ^ new_salt ^ integrity_digest);
    unsigned int rot      = static_cast<unsigned int>((eff_key & 5u) + 1u);
    const uint8_t* src    = static_cast<const uint8_t*>(data);

    for (size_t i = 0; i < Capacity; ++i) {
      uint8_t plain = (i < len) ? src[i] : detail::mask_byte_at(new_salt, i + 17u);
      uint8_t b     = static_cast<uint8_t>(plain ^ detail::mask_byte_at(eff_key, i));
      enc_[i]       = detail::rotl8(b, rot + static_cast<unsigned int>(i));
    }
    len_  = len ^ static_cast<size_t>(eff_key);
    mask_ = new_mask;
    salt_ = new_salt;
    mac_  = compute_mac(integrity_digest);
    return true;
  }

  /* 便捷写入 C 字符串（含结尾 '\0'） */
  MIXR_GUARD_FORCEINLINE bool set_cstr(const char* s, uint64_t integrity_digest = 0ULL) noexcept {
    if (!s) return false;
    size_t n = std::strlen(s) + 1u;
    return set(s, n, integrity_digest);
  }

  /* 解密读取到调用方提供的缓冲区（建议调用方用完后立即 secure_zero） */
  MIXR_GUARD_FORCEINLINE bool read_into(
      void*    out_buf,
      size_t   out_cap,
      size_t*  out_len          = nullptr,
      uint64_t current_digest   = 0ULL) const noexcept {
    if (out_len) *out_len = 0u;
    if (!is_intact(current_digest)) return false;

    uint64_t eff_key = hash::splitmix64(mask_ ^ salt_ ^ current_digest);
    size_t   n       = len_ ^ static_cast<size_t>(eff_key);
    if (n > Capacity || n > out_cap || (n > 0u && !out_buf)) return false;

    unsigned int rot = static_cast<unsigned int>((eff_key & 5u) + 1u);
    uint8_t*     dst = static_cast<uint8_t*>(out_buf);
    for (size_t i = 0; i < n; ++i) {
      uint8_t b = detail::rotr8(enc_[i], rot + static_cast<unsigned int>(i));
      dst[i]    = static_cast<uint8_t>(b ^ detail::mask_byte_at(eff_key, i));
    }
    if (out_len) *out_len = n;
    return true;
  }

  MIXR_GUARD_FORCEINLINE bool is_intact(uint64_t current_digest = 0ULL) const noexcept {
    uint64_t expected = compute_mac(current_digest);
    return opaque_barrier(expected) == opaque_barrier(mac_);
  }

  MIXR_GUARD_FORCEINLINE bool rotate(uint64_t current_digest = 0ULL) noexcept {
    uint8_t tmp[Capacity];
    size_t  n = 0u;
    if (!read_into(tmp, Capacity, &n, current_digest)) {
      secure_zero(tmp, sizeof(tmp));
      return false;
    }
    bool ok = set(tmp, n, current_digest);
    secure_zero(tmp, sizeof(tmp));
    return ok;
  }

  MIXR_GUARD_FORCEINLINE constexpr size_t capacity() const noexcept { return Capacity; }

 private:
  MIXR_GUARD_FORCEINLINE uint64_t compute_mac(uint64_t integrity_digest) const noexcept {
    uint64_t base = detail::compute_mem_mac(
        enc_,
        Capacity,
        mask_,
        salt_,
        reinterpret_cast<uintptr_t>(this),
        integrity_digest);
    return hash::splitmix64(base ^ static_cast<uint64_t>(len_));
  }

  uint8_t  enc_[Capacity];
  size_t   len_;
  uint64_t mask_;
  uint64_t salt_;
  uint64_t mac_;
};

} /* namespace guard */
} /* namespace mixr */

#endif /* MIXR_GUARD_PROTECTED_MEM_HPP */

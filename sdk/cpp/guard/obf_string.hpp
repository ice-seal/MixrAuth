#ifndef MIXR_GUARD_OBF_STRING_HPP
#define MIXR_GUARD_OBF_STRING_HPP

/**
 * 维度 2（防静态分析 / 防 IDA MCP 字符串搜索）：编译期滚动随机密钥字符串加密
 * - 所有字面量在编译期通过 C++17 constexpr 模板转换为密文字节数组，不向 .rdata 写入明文；
 * - 解密时使用 volatile 密钥屏障，阻止 MSVC /O2 将解密循环常量折叠回明文；
 * - 解密结果以 RAII 栈对象持有，离开作用域自动调用 secure_zero 擦除内存。
 *
 * 用法：
 *   auto url = MIXR_STR("https://auth.example.com");
 *   connect(url.c_str());
 *
 *   auto path = MIXR_WSTR(L"\\System32\\");
 *   check(path.c_str());
 */

#include "guard_common.hpp"

#include <utility>

namespace mixr {
namespace guard {
namespace obf {

/* 编译期将 __TIME__ ("HH:MM:SS") 混入种子，使每次重新编译密钥流自动变化 */
constexpr uint64_t build_time_seed() noexcept {
  return (static_cast<uint64_t>(__TIME__[0]) << 56) ^
         (static_cast<uint64_t>(__TIME__[1]) << 48) ^
         (static_cast<uint64_t>(__TIME__[3]) << 40) ^
         (static_cast<uint64_t>(__TIME__[4]) << 32) ^
         (static_cast<uint64_t>(__TIME__[6]) << 24) ^
         (static_cast<uint64_t>(__TIME__[7]) << 16) ^
         0x517CC1B727220A95ULL;
}

template <typename CharT>
struct RawUnit {
  using type = typename std::conditional<sizeof(CharT) == 1, uint8_t, uint16_t>::type;
};

template <typename CharT>
constexpr typename RawUnit<CharT>::type keystream_unit(uint64_t seed, size_t idx) noexcept {
  using U = typename RawUnit<CharT>::type;
  uint64_t k = hash::splitmix64(seed ^ (static_cast<uint64_t>(idx) * 0x9E3779B97F4A7C15ULL + 0x2545F4914F6CDD1DULL));
  return static_cast<U>(k & static_cast<uint64_t>(static_cast<U>(~static_cast<U>(0))));
}

template <typename CharT, size_t N>
class DecryptedString {
 public:
  using char_type = CharT;

  MIXR_GUARD_FORCEINLINE DecryptedString() noexcept {
    buf_[0] = static_cast<CharT>(0);
  }

  MIXR_GUARD_FORCEINLINE explicit DecryptedString(const typename RawUnit<CharT>::type (&cipher)[N], uint64_t seed) noexcept {
    using U = typename RawUnit<CharT>::type;
    /* volatile 屏障确保 /O2 无法在编译期折叠还原明文到 .rdata */
    volatile uint64_t rt_seed = seed;
    uint64_t          s = rt_seed;
    for (size_t i = 0; i < N; ++i) {
      U mask = keystream_unit<CharT>(s, i);
      U plain = static_cast<U>(cipher[i] ^ mask);
      buf_[i] = static_cast<CharT>(plain);
    }
    buf_[N - 1] = static_cast<CharT>(0);
  }

  DecryptedString(const DecryptedString&) = delete;
  DecryptedString& operator=(const DecryptedString&) = delete;

  MIXR_GUARD_FORCEINLINE DecryptedString(DecryptedString&& other) noexcept {
    std::memcpy(buf_, other.buf_, sizeof(buf_));
    secure_zero(other.buf_, sizeof(other.buf_));
  }

  MIXR_GUARD_FORCEINLINE ~DecryptedString() noexcept {
    secure_zero(buf_, sizeof(buf_));
  }

  MIXR_GUARD_FORCEINLINE const CharT* c_str() const noexcept { return buf_; }
  MIXR_GUARD_FORCEINLINE constexpr size_t size() const noexcept { return N > 0 ? N - 1 : 0; }

 private:
  CharT buf_[N];
};

template <typename CharT, size_t N, uint64_t Seed>
class CompiledCipher {
 public:
  using U = typename RawUnit<CharT>::type;

  template <size_t... Idx>
  constexpr CompiledCipher(const CharT (&lit)[N], std::index_sequence<Idx...>) noexcept
      : cipher_{static_cast<U>(static_cast<U>(lit[Idx]) ^ keystream_unit<CharT>(Seed, Idx))...} {}

  MIXR_GUARD_FORCEINLINE DecryptedString<CharT, N> decrypt() const noexcept {
    return DecryptedString<CharT, N>(cipher_, Seed);
  }

 private:
  U cipher_[N];
};

template <uint64_t Seed, typename CharT, size_t N>
constexpr CompiledCipher<CharT, N, Seed> make_cipher(const CharT (&lit)[N]) noexcept {
  return CompiledCipher<CharT, N, Seed>(lit, std::make_index_sequence<N>{});
}

} /* namespace obf */
} /* namespace guard */
} /* namespace mixr */

/* 每个调用点通过 __COUNTER__、文件名哈希与编译时间生成独立 64 位种子（兼容 MSVC Debug /ZI，不依赖 __LINE__） */
#define MIXR_OBF_SITE_SEED()                                                                                           \
  (::mixr::guard::hash::splitmix64(::mixr::guard::obf::build_time_seed() ^                                             \
                                   ::mixr::guard::hash::fnv1a_64(__FILE__) ^                                           \
                                   (static_cast<uint64_t>(__COUNTER__ + 1) * 0xBF58476D1CE4E5B9ULL)))

#define MIXR_STR(lit)                                                                                                  \
  ([]() noexcept {                                                                                                     \
    constexpr uint64_t _mixr_s = MIXR_OBF_SITE_SEED();                                                                 \
    constexpr auto     _mixr_c = ::mixr::guard::obf::make_cipher<_mixr_s>(lit);                                        \
    return _mixr_c.decrypt();                                                                                          \
  }())

#define MIXR_WSTR(lit) MIXR_STR(lit)

#endif /* MIXR_GUARD_OBF_STRING_HPP */

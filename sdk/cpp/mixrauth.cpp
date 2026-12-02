/**
 * MixrAuth 客户端 SDK 实现（纯 C 风格写法，.cpp 编译，仅依赖 Windows 系统库：WinHTTP + BCrypt CSPRNG/MD5）
 * - 内置纯 C SHA-256 与 ECDSA P-256 (secp256r1) 响应验签引擎，验签与 SHA-256 校验不依赖外部加密 API；
 * - 零第三方库依赖、零 STL/类模板负担，不自动采集机器码（由调用方显式传入 hwid）；
 * - 线程安全，内置 Win32 后台心跳线程与每线程独立错误上下文。
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "mixrauth.h"

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <intrin.h>
#include <process.h>

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

/* ==================== 自包含编译期字符串加密与内核单调时钟（零外部依赖） ==================== */

namespace sdk_obf {

constexpr uint64_t fnv1a_str(const char* s) noexcept {
  uint64_t h = 14695981039346656037ULL;
  while (*s) {
    h ^= static_cast<uint8_t>(*s++);
    h *= 1099511628211ULL;
  }
  return h;
}

constexpr uint64_t splitmix(uint64_t x) noexcept {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31);
}

constexpr uint64_t seed_at(const char* file, uint64_t counter) noexcept {
  return splitmix(fnv1a_str(file) ^ (counter * 0x517CC1B727220A95ULL) ^ 0xA24BAED4963EE407ULL);
}

constexpr uint8_t mask_b(uint64_t seed, size_t idx) noexcept {
  return static_cast<uint8_t>(splitmix(seed ^ (static_cast<uint64_t>(idx) * 0xD6E8FEB86659FD93ULL)) & 0xFFu);
}

template <size_t N, uint64_t Seed>
class EncStr {
 public:
  constexpr explicit EncStr(const char (&lit)[N]) noexcept : enc_{} {
    for (size_t i = 0; i < N; ++i) {
      enc_[i] = static_cast<uint8_t>(static_cast<uint8_t>(lit[i]) ^ mask_b(Seed, i));
    }
  }
  __forceinline void decrypt(char (&dst)[N]) const noexcept {
    volatile uint64_t ks = Seed;
    uint64_t          s  = ks;
    for (size_t i = 0; i < N; ++i) {
      dst[i] = static_cast<char>(enc_[i] ^ mask_b(s, i));
    }
  }

 private:
  uint8_t enc_[N];
};

template <size_t N, uint64_t Seed>
class DecStr {
 public:
  __forceinline explicit DecStr(const EncStr<N, Seed>& src) noexcept : buf_{} { src.decrypt(buf_); }
  __forceinline ~DecStr() noexcept { SecureZeroMemory(buf_, sizeof(buf_)); }
  DecStr(const DecStr&)            = delete;
  DecStr& operator=(const DecStr&) = delete;
  __forceinline const char* c_str() const noexcept { return buf_; }

 private:
  char buf_[N];
};

template <size_t N, uint64_t Seed>
class EncWStr {
 public:
  constexpr explicit EncWStr(const wchar_t (&lit)[N]) noexcept : enc_{} {
    for (size_t i = 0; i < N; ++i) {
      uint16_t m = static_cast<uint16_t>(mask_b(Seed, i * 2u) | (static_cast<uint16_t>(mask_b(Seed, i * 2u + 1u)) << 8));
      enc_[i]    = static_cast<uint16_t>(static_cast<uint16_t>(lit[i]) ^ m);
    }
  }
  __forceinline void decrypt(wchar_t (&dst)[N]) const noexcept {
    volatile uint64_t ks = Seed;
    uint64_t          s  = ks;
    for (size_t i = 0; i < N; ++i) {
      uint16_t m = static_cast<uint16_t>(mask_b(s, i * 2u) | (static_cast<uint16_t>(mask_b(s, i * 2u + 1u)) << 8));
      dst[i]     = static_cast<wchar_t>(enc_[i] ^ m);
    }
  }

 private:
  uint16_t enc_[N];
};

template <size_t N, uint64_t Seed>
class DecWStr {
 public:
  __forceinline explicit DecWStr(const EncWStr<N, Seed>& src) noexcept : buf_{} { src.decrypt(buf_); }
  __forceinline ~DecWStr() noexcept { SecureZeroMemory(buf_, sizeof(buf_)); }
  DecWStr(const DecWStr&)            = delete;
  DecWStr& operator=(const DecWStr&) = delete;
  __forceinline const wchar_t* c_str() const noexcept { return buf_; }

 private:
  wchar_t buf_[N];
};

} /* namespace sdk_obf */

#define SDK_STR_OBJ(lit)                                                                                \
  ([&]() noexcept {                                                                                     \
    constexpr uint64_t _sd = ::sdk_obf::seed_at(__FILE__, __COUNTER__);                                 \
    constexpr ::sdk_obf::EncStr<sizeof(lit), _sd> _enc(lit);                                            \
    return ::sdk_obf::DecStr<sizeof(lit), _sd>(_enc);                                                   \
  }())

#define SDK_WSTR_OBJ(lit)                                                                               \
  ([&]() noexcept {                                                                                     \
    constexpr uint64_t _sd = ::sdk_obf::seed_at(__FILE__, __COUNTER__);                                 \
    constexpr ::sdk_obf::EncWStr<sizeof(lit) / sizeof(wchar_t), _sd> _enc(lit);                         \
    return ::sdk_obf::DecWStr<sizeof(lit) / sizeof(wchar_t), _sd>(_enc);                                \
  }())

#define SDK_STR(lit)  (SDK_STR_OBJ(lit).c_str())
#define SDK_WSTR(lit) (SDK_WSTR_OBJ(lit).c_str())

/* 只读读取内核共享页 KUSER_SHARED_DATA.InterruptTime（毫秒）：x64 单指令原子读，消除固定循环跳转特征 */
static __forceinline uint64_t sdk_mono_ms(void) {
#if defined(_WIN64)
  return (*reinterpret_cast<const volatile uint64_t*>((uintptr_t)0x7FFE0008ULL)) / 10000ULL;
#else
  const volatile uint32_t* p = (const volatile uint32_t*)(uintptr_t)0x7FFE0008ULL;
  uint32_t hi1, lo, hi2;
  do {
    hi1 = p[1];
    lo  = p[0];
    hi2 = p[2];
  } while (hi1 != hi2);
  return (((uint64_t)hi1 << 32) | (uint64_t)lo) / 10000ULL;
#endif
}

/* ==================== System32 动态加密 API 解析（移除 WINHTTP / BCRYPT 静态 IAT） ==================== */

namespace sdk_dyn {

using FnBCryptOpenAlgorithmProvider  = decltype(&::BCryptOpenAlgorithmProvider);
using FnBCryptGetProperty            = decltype(&::BCryptGetProperty);
using FnBCryptCreateHash             = decltype(&::BCryptCreateHash);
using FnBCryptHashData               = decltype(&::BCryptHashData);
using FnBCryptFinishHash             = decltype(&::BCryptFinishHash);
using FnBCryptDestroyHash            = decltype(&::BCryptDestroyHash);
using FnBCryptCloseAlgorithmProvider = decltype(&::BCryptCloseAlgorithmProvider);
using FnBCryptGenRandom              = decltype(&::BCryptGenRandom);

using FnWinHttpCrackUrl              = decltype(&::WinHttpCrackUrl);
using FnWinHttpOpen                  = decltype(&::WinHttpOpen);
using FnWinHttpConnect               = decltype(&::WinHttpConnect);
using FnWinHttpOpenRequest           = decltype(&::WinHttpOpenRequest);
using FnWinHttpSetTimeouts           = decltype(&::WinHttpSetTimeouts);
using FnWinHttpSetOption             = decltype(&::WinHttpSetOption);
using FnWinHttpSetStatusCallback     = decltype(&::WinHttpSetStatusCallback);
using FnWinHttpSendRequest           = decltype(&::WinHttpSendRequest);
using FnWinHttpReceiveResponse       = decltype(&::WinHttpReceiveResponse);
using FnWinHttpQueryHeaders          = decltype(&::WinHttpQueryHeaders);
using FnWinHttpQueryDataAvailable    = decltype(&::WinHttpQueryDataAvailable);
using FnWinHttpReadData              = decltype(&::WinHttpReadData);
using FnWinHttpCloseHandle           = decltype(&::WinHttpCloseHandle);

struct ApiTable {
  uintptr_t bc_open;
  uintptr_t bc_get_prop;
  uintptr_t bc_create_hash;
  uintptr_t bc_hash_data;
  uintptr_t bc_finish_hash;
  uintptr_t bc_destroy_hash;
  uintptr_t bc_close_alg;
  uintptr_t bc_gen_random;

  uintptr_t wh_crack_url;
  uintptr_t wh_open;
  uintptr_t wh_connect;
  uintptr_t wh_open_req;
  uintptr_t wh_set_timeouts;
  uintptr_t wh_set_option;
  uintptr_t wh_set_cb;
  uintptr_t wh_send_req;
  uintptr_t wh_recv_resp;
  uintptr_t wh_query_hdrs;
  uintptr_t wh_query_avail;
  uintptr_t wh_read_data;
  uintptr_t wh_close;
};

static INIT_ONCE g_api_once = INIT_ONCE_STATIC_INIT;
static ApiTable  g_api_tbl  = {};
static uintptr_t g_ptr_mask = 0u;
static uint64_t  g_sig_seed = 0ULL;

static HMODULE load_sys32_dll(const wchar_t* dll_name) {
  HMODULE h = LoadLibraryExW(dll_name, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (h) return h;
  wchar_t sys_dir[MAX_PATH];
  UINT    n = GetSystemDirectoryW(sys_dir, MAX_PATH);
  if (n > 0u && n < MAX_PATH - 40u) {
    wchar_t full[MAX_PATH + 64];
    swprintf(full, MAX_PATH + 64, SDK_WSTR(L"%ls\\%ls"), sys_dir, dll_name);
    h = LoadLibraryW(full);
    SecureZeroMemory(full, sizeof(full));
  }
  return h;
}

static __forceinline uintptr_t mask_fn(FARPROC p, uint64_t slot_salt) {
  if (!p) return 0u;
  return reinterpret_cast<uintptr_t>(p) ^ g_ptr_mask ^ static_cast<uintptr_t>(sdk_obf::splitmix(slot_salt));
}

template <typename Fn>
static __forceinline Fn unmask_fn(uintptr_t enc, uint64_t slot_salt) {
  if (enc == 0u) return nullptr;
  return reinterpret_cast<Fn>(enc ^ g_ptr_mask ^ static_cast<uintptr_t>(sdk_obf::splitmix(slot_salt)));
}

static BOOL CALLBACK init_apis_once(PINIT_ONCE /*once*/, PVOID /*param*/, PVOID* /*ctx*/) {
  g_ptr_mask = static_cast<uintptr_t>(
      sdk_obf::splitmix(sdk_mono_ms() ^ (uint64_t)__rdtsc() ^ (uint64_t)GetCurrentProcessId() ^ (uintptr_t)&g_api_tbl));
  if (g_ptr_mask == 0u) g_ptr_mask = static_cast<uintptr_t>(0x5A3C96E1B4728D1FULL);

  HMODULE h_bc = load_sys32_dll(SDK_WSTR(L"bcrypt.dll"));
  if (h_bc) {
    g_api_tbl.bc_open         = mask_fn(GetProcAddress(h_bc, SDK_STR("BCryptOpenAlgorithmProvider")), 1u);
    g_api_tbl.bc_get_prop     = mask_fn(GetProcAddress(h_bc, SDK_STR("BCryptGetProperty")), 2u);
    g_api_tbl.bc_create_hash  = mask_fn(GetProcAddress(h_bc, SDK_STR("BCryptCreateHash")), 3u);
    g_api_tbl.bc_hash_data    = mask_fn(GetProcAddress(h_bc, SDK_STR("BCryptHashData")), 4u);
    g_api_tbl.bc_finish_hash  = mask_fn(GetProcAddress(h_bc, SDK_STR("BCryptFinishHash")), 5u);
    g_api_tbl.bc_destroy_hash = mask_fn(GetProcAddress(h_bc, SDK_STR("BCryptDestroyHash")), 6u);
    g_api_tbl.bc_close_alg    = mask_fn(GetProcAddress(h_bc, SDK_STR("BCryptCloseAlgorithmProvider")), 7u);
    g_api_tbl.bc_gen_random   = mask_fn(GetProcAddress(h_bc, SDK_STR("BCryptGenRandom")), 8u);
  }

  HMODULE h_wh = load_sys32_dll(SDK_WSTR(L"winhttp.dll"));
  if (h_wh) {
    g_api_tbl.wh_crack_url    = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpCrackUrl")), 11u);
    g_api_tbl.wh_open         = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpOpen")), 12u);
    g_api_tbl.wh_connect      = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpConnect")), 13u);
    g_api_tbl.wh_open_req     = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpOpenRequest")), 14u);
    g_api_tbl.wh_set_timeouts = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpSetTimeouts")), 15u);
    g_api_tbl.wh_set_option   = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpSetOption")), 16u);
    g_api_tbl.wh_set_cb       = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpSetStatusCallback")), 17u);
    g_api_tbl.wh_send_req     = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpSendRequest")), 18u);
    g_api_tbl.wh_recv_resp    = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpReceiveResponse")), 19u);
    g_api_tbl.wh_query_hdrs   = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpQueryHeaders")), 20u);
    g_api_tbl.wh_query_avail  = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpQueryDataAvailable")), 21u);
    g_api_tbl.wh_read_data    = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpReadData")), 22u);
    g_api_tbl.wh_close        = mask_fn(GetProcAddress(h_wh, SDK_STR("WinHttpCloseHandle")), 23u);
  }

  uint64_t r = 0ULL;
  auto     pRand = unmask_fn<FnBCryptGenRandom>(g_api_tbl.bc_gen_random, 8u);
  if (!pRand || pRand(NULL, (PUCHAR)&r, (ULONG)sizeof(r), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    r = sdk_obf::splitmix(sdk_mono_ms() ^ (uint64_t)__rdtsc() ^ 0x71E9A3C5D24B80F1ULL);
  }
  g_sig_seed = (r != 0ULL ? r : 0x3C7E91B5A2D48F63ULL) ^ (uint64_t)g_ptr_mask;
  return TRUE;
}

static __forceinline const ApiTable* apis(void) {
  InitOnceExecuteOnce(&g_api_once, init_apis_once, NULL, NULL);
  return &g_api_tbl;
}

static __forceinline uint64_t sig_seed(void) {
  InitOnceExecuteOnce(&g_api_once, init_apis_once, NULL, NULL);
  return g_sig_seed ^ (uint64_t)g_ptr_mask;
}

static __forceinline NTSTATUS bc_open(BCRYPT_ALG_HANDLE* a, LPCWSTR b, LPCWSTR c, ULONG d) {
  auto fn = unmask_fn<FnBCryptOpenAlgorithmProvider>(apis()->bc_open, 1u);
  return fn ? fn(a, b, c, d) : (NTSTATUS)0xC0000001L;
}
static __forceinline NTSTATUS bc_get_prop(BCRYPT_HANDLE a, LPCWSTR b, PUCHAR c, ULONG d, ULONG* e, ULONG f) {
  auto fn = unmask_fn<FnBCryptGetProperty>(apis()->bc_get_prop, 2u);
  return fn ? fn(a, b, c, d, e, f) : (NTSTATUS)0xC0000001L;
}
static __forceinline NTSTATUS bc_create_hash(BCRYPT_ALG_HANDLE a, BCRYPT_HASH_HANDLE* b, PUCHAR c, ULONG d, PUCHAR e, ULONG f, ULONG g) {
  auto fn = unmask_fn<FnBCryptCreateHash>(apis()->bc_create_hash, 3u);
  return fn ? fn(a, b, c, d, e, f, g) : (NTSTATUS)0xC0000001L;
}
static __forceinline NTSTATUS bc_hash_data(BCRYPT_HASH_HANDLE a, PUCHAR b, ULONG c, ULONG d) {
  auto fn = unmask_fn<FnBCryptHashData>(apis()->bc_hash_data, 4u);
  return fn ? fn(a, b, c, d) : (NTSTATUS)0xC0000001L;
}
static __forceinline NTSTATUS bc_finish_hash(BCRYPT_HASH_HANDLE a, PUCHAR b, ULONG c, ULONG d) {
  auto fn = unmask_fn<FnBCryptFinishHash>(apis()->bc_finish_hash, 5u);
  return fn ? fn(a, b, c, d) : (NTSTATUS)0xC0000001L;
}
static __forceinline NTSTATUS bc_destroy_hash(BCRYPT_HASH_HANDLE a) {
  auto fn = unmask_fn<FnBCryptDestroyHash>(apis()->bc_destroy_hash, 6u);
  return fn ? fn(a) : (NTSTATUS)0xC0000001L;
}
static __forceinline NTSTATUS bc_close_alg(BCRYPT_ALG_HANDLE a, ULONG b) {
  auto fn = unmask_fn<FnBCryptCloseAlgorithmProvider>(apis()->bc_close_alg, 7u);
  return fn ? fn(a, b) : (NTSTATUS)0xC0000001L;
}
static __forceinline NTSTATUS bc_gen_random(BCRYPT_ALG_HANDLE a, PUCHAR b, ULONG c, ULONG d) {
  auto fn = unmask_fn<FnBCryptGenRandom>(apis()->bc_gen_random, 8u);
  return fn ? fn(a, b, c, d) : (NTSTATUS)0xC0000001L;
}

static __forceinline BOOL wh_crack_url(LPCWSTR a, DWORD b, DWORD c, LPURL_COMPONENTS d) {
  auto fn = unmask_fn<FnWinHttpCrackUrl>(apis()->wh_crack_url, 11u);
  return fn ? fn(a, b, c, d) : FALSE;
}
static __forceinline HINTERNET wh_open(LPCWSTR a, DWORD b, LPCWSTR c, LPCWSTR d, DWORD e) {
  auto fn = unmask_fn<FnWinHttpOpen>(apis()->wh_open, 12u);
  return fn ? fn(a, b, c, d, e) : NULL;
}
static __forceinline HINTERNET wh_connect(HINTERNET a, LPCWSTR b, INTERNET_PORT c, DWORD d) {
  auto fn = unmask_fn<FnWinHttpConnect>(apis()->wh_connect, 13u);
  return fn ? fn(a, b, c, d) : NULL;
}
static __forceinline HINTERNET wh_open_req(HINTERNET a, LPCWSTR b, LPCWSTR c, LPCWSTR d, LPCWSTR e, LPCWSTR* f, DWORD g) {
  auto fn = unmask_fn<FnWinHttpOpenRequest>(apis()->wh_open_req, 14u);
  return fn ? fn(a, b, c, d, e, f, g) : NULL;
}
static __forceinline BOOL wh_set_timeouts(HINTERNET a, int b, int c, int d, int e) {
  auto fn = unmask_fn<FnWinHttpSetTimeouts>(apis()->wh_set_timeouts, 15u);
  return fn ? fn(a, b, c, d, e) : FALSE;
}
static __forceinline BOOL wh_set_option(HINTERNET a, DWORD b, LPVOID c, DWORD d) {
  auto fn = unmask_fn<FnWinHttpSetOption>(apis()->wh_set_option, 16u);
  return fn ? fn(a, b, c, d) : FALSE;
}
static __forceinline WINHTTP_STATUS_CALLBACK wh_set_cb(HINTERNET a, WINHTTP_STATUS_CALLBACK b, DWORD c, DWORD_PTR d) {
  auto fn = unmask_fn<FnWinHttpSetStatusCallback>(apis()->wh_set_cb, 17u);
  return fn ? fn(a, b, c, d) : WINHTTP_INVALID_STATUS_CALLBACK;
}
static __forceinline BOOL wh_send_req(HINTERNET a, LPCWSTR b, DWORD c, LPVOID d, DWORD e, DWORD f, DWORD_PTR g) {
  auto fn = unmask_fn<FnWinHttpSendRequest>(apis()->wh_send_req, 18u);
  return fn ? fn(a, b, c, d, e, f, g) : FALSE;
}
static __forceinline BOOL wh_recv_resp(HINTERNET a, LPVOID b) {
  auto fn = unmask_fn<FnWinHttpReceiveResponse>(apis()->wh_recv_resp, 19u);
  return fn ? fn(a, b) : FALSE;
}
static __forceinline BOOL wh_query_hdrs(HINTERNET a, DWORD b, LPCWSTR c, LPVOID d, LPDWORD e, LPDWORD f) {
  auto fn = unmask_fn<FnWinHttpQueryHeaders>(apis()->wh_query_hdrs, 20u);
  return fn ? fn(a, b, c, d, e, f) : FALSE;
}
static __forceinline BOOL wh_query_avail(HINTERNET a, LPDWORD b) {
  auto fn = unmask_fn<FnWinHttpQueryDataAvailable>(apis()->wh_query_avail, 21u);
  return fn ? fn(a, b) : FALSE;
}
static __forceinline BOOL wh_read_data(HINTERNET a, LPVOID b, DWORD c, LPDWORD d) {
  auto fn = unmask_fn<FnWinHttpReadData>(apis()->wh_read_data, 22u);
  return fn ? fn(a, b, c, d) : FALSE;
}
static __forceinline BOOL wh_close(HINTERNET a) {
  auto fn = unmask_fn<FnWinHttpCloseHandle>(apis()->wh_close, 23u);
  return fn ? fn(a) : FALSE;
}

} /* namespace sdk_dyn */

#define BCryptOpenAlgorithmProvider  ::sdk_dyn::bc_open
#define BCryptGetProperty            ::sdk_dyn::bc_get_prop
#define BCryptCreateHash             ::sdk_dyn::bc_create_hash
#define BCryptHashData               ::sdk_dyn::bc_hash_data
#define BCryptFinishHash             ::sdk_dyn::bc_finish_hash
#define BCryptDestroyHash            ::sdk_dyn::bc_destroy_hash
#define BCryptCloseAlgorithmProvider ::sdk_dyn::bc_close_alg
#define BCryptGenRandom              ::sdk_dyn::bc_gen_random

#define WinHttpCrackUrl              ::sdk_dyn::wh_crack_url
#define WinHttpOpen                  ::sdk_dyn::wh_open
#define WinHttpConnect               ::sdk_dyn::wh_connect
#define WinHttpOpenRequest           ::sdk_dyn::wh_open_req
#define WinHttpSetTimeouts           ::sdk_dyn::wh_set_timeouts
#define WinHttpSetOption             ::sdk_dyn::wh_set_option
#define WinHttpSetStatusCallback     ::sdk_dyn::wh_set_cb
#define WinHttpSendRequest           ::sdk_dyn::wh_send_req
#define WinHttpReceiveResponse       ::sdk_dyn::wh_recv_resp
#define WinHttpQueryHeaders          ::sdk_dyn::wh_query_hdrs
#define WinHttpQueryDataAvailable    ::sdk_dyn::wh_query_avail
#define WinHttpReadData              ::sdk_dyn::wh_read_data
#define WinHttpCloseHandle           ::sdk_dyn::wh_close

static _locale_t g_c_locale = NULL;
static _locale_t get_c_locale(void) {
  if (!g_c_locale) {
    _locale_t loc = _create_locale(LC_ALL, "C");
    if (loc) {
      if (InterlockedCompareExchangePointer((PVOID*)&g_c_locale, loc, NULL) != NULL) {
        _free_locale(loc);
      }
    }
  }
  return g_c_locale;
}

static int is_valid_header_val(const char* s) {
  if (!s) return 0;
  while (*s) {
    unsigned char c = (unsigned char)*s++;
    if (c < 0x20u || c == 0x7Fu) return 0;
  }
  return 1;
}

/* 裁剪首尾空白并校验长度上限；超长返回 0（拒绝静默截断） */
static int trim_copy_checked(char* dst, size_t dst_size, const char* src) {
  const char* start;
  const char* end;
  size_t      n;
  if (!dst || dst_size == 0) return 0;
  dst[0] = '\0';
  if (!src) return 1;
  start = src;
  while (*start && isspace((unsigned char)*start)) start++;
  end = start + strlen(start);
  while (end > start && isspace((unsigned char)end[-1])) end--;
  n = (size_t)(end - start);
  if (n >= dst_size) return 0;
  if (n > 0) memcpy(dst, start, n);
  dst[n] = '\0';
  return 1;
}

/* ==================== 线程本地状态与基础字符串工具 ==================== */

static __declspec(thread) int  tls_last_code = MIXRAUTH_OK;
static __declspec(thread) char tls_last_msg[512] = "";

static void copy_str(char* dst, size_t dst_size, const char* src) {
  size_t n;
  if (!dst || dst_size == 0) return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  n = strlen(src);
  if (n >= dst_size) n = dst_size - 1;
  if (n > 0) memcpy(dst, src, n);
  dst[n] = '\0';
}

static int set_last(int code, const char* msg) {
  tls_last_code = code;
  copy_str(tls_last_msg, sizeof(tls_last_msg), msg ? msg : "");
  return code;
}

static char* dup_str_n(const char* s, size_t len) {
  char* p = (char*)malloc(len + 1);
  if (!p) return NULL;
  if (len > 0 && s) memcpy(p, s, len);
  p[len] = '\0';
  return p;
}

static char* dup_str(const char* s) {
  return dup_str_n(s ? s : "", s ? strlen(s) : 0);
}

static void to_lower_ascii(char* s) {
  if (!s) return;
  while (*s) {
    *s = (char)tolower((unsigned char)*s);
    ++s;
  }
}

/* ==================== 动态字节缓冲区 ==================== */

typedef struct DynBuf {
  char*  data;
  size_t len;
  size_t cap;
} DynBuf;

static void db_init(DynBuf* b) {
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
}

static void db_free(DynBuf* b) {
  free(b->data);
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
}

static void db_free_secure(DynBuf* b) {
  if (b->data && b->cap > 0) {
    SecureZeroMemory(b->data, b->cap);
  }
  free(b->data);
  b->data = NULL;
  b->len = 0;
  b->cap = 0;
}

static int db_reserve(DynBuf* b, size_t extra) {
  size_t need;
  size_t next;
  char*  p;
  if (extra > ((size_t)-1) - b->len - 1) return 0;
  need = b->len + extra + 1;
  if (need <= b->cap) return 1;
  next = b->cap ? b->cap : 256;
  while (next < need) {
    if (next > ((size_t)-1) / 2) {
      next = need;
      break;
    }
    next *= 2;
  }
  p = (char*)realloc(b->data, next);
  if (!p) return 0;
  b->data = p;
  b->cap = next;
  return 1;
}

static int db_append_mem(DynBuf* b, const void* src, size_t n) {
  if (!db_reserve(b, n)) return 0;
  if (n > 0 && src) memcpy(b->data + b->len, src, n);
  b->len += n;
  b->data[b->len] = '\0';
  return 1;
}

static int db_append_str(DynBuf* b, const char* s) {
  return s ? db_append_mem(b, s, strlen(s)) : 1;
}

static int db_append_ch(DynBuf* b, char c) {
  if (!db_reserve(b, 1)) return 0;
  b->data[b->len++] = c;
  b->data[b->len] = '\0';
  return 1;
}

static int db_append_i64(DynBuf* b, int64_t v) {
  char tmp[32];
  int  n = snprintf(tmp, sizeof(tmp), "%lld", (long long)v);
  return n > 0 ? db_append_mem(b, tmp, (size_t)n) : 0;
}

/* ==================== UTF-8 / UTF-16 与编码工具 ==================== */

static wchar_t* utf8_to_wide(const char* s) {
  int      n;
  wchar_t* w;
  if (!s || !s[0]) {
    w = (wchar_t*)calloc(1, sizeof(wchar_t));
    return w;
  }
  n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
  if (n <= 0) return NULL;
  w = (wchar_t*)malloc((size_t)n * sizeof(wchar_t));
  if (!w) return NULL;
  MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
  return w;
}

static char* wide_to_utf8(const wchar_t* w) {
  int   n;
  char* s;
  if (!w || !w[0]) return dup_str("");
  n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
  if (n <= 0) return NULL;
  s = (char*)malloc((size_t)n);
  if (!s) return NULL;
  WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
  return s;
}

static int b64_val(unsigned char c) {
  if (c >= 'A' && c <= 'Z') return (int)(c - 'A');
  if (c >= 'a' && c <= 'z') return (int)(c - 'a') + 26;
  if (c >= '0' && c <= '9') return (int)(c - '0') + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

static int b64_decode(const char* s, uint8_t* out, size_t out_cap, size_t* out_len) {
  uint32_t val = 0;
  int      valb = -8;
  size_t   len = 0;
  size_t   data_chars = 0;
  int      pad_chars = 0;
  if (!s || !out || !out_len) return 0;
  while (*s) {
    unsigned char c = (unsigned char)*s++;
    int           d;
    if (isspace(c)) continue;
    if (c == '=') {
      pad_chars++;
      if (pad_chars > 2) return 0;
      continue;
    }
    if (pad_chars > 0) return 0;
    d = b64_val(c);
    if (d < 0) return 0;
    val = (val << 6) | (uint32_t)d;
    valb += 6;
    data_chars++;
    if (valb >= 0) {
      if (len >= out_cap) return 0;
      out[len++] = (uint8_t)((val >> valb) & 0xFFu);
      valb -= 8;
    }
  }
  if ((data_chars % 4u) == 1u) return 0;
  if (pad_chars > 0 && ((data_chars + (size_t)pad_chars) % 4u) != 0u) return 0;
  /* 校验非规范尾部填充位必须为 0 */
  if (valb > -8) {
    int      rem_bits = valb + 8;
    uint32_t rem_mask = (1u << rem_bits) - 1u;
    if ((val & rem_mask) != 0u) return 0;
  }
  *out_len = len;
  return 1;
}

static void bytes_to_hex(const uint8_t* data, size_t len, char* out_hex) {
  static const char kHex[] = "0123456789abcdef";
  size_t            i;
  for (i = 0; i < len; ++i) {
    out_hex[i * 2] = kHex[(data[i] >> 4) & 0x0F];
    out_hex[i * 2 + 1] = kHex[data[i] & 0x0F];
  }
  out_hex[len * 2] = '\0';
}

/* ==================== 轻量内置 C JSON 解析与序列化 ==================== */

typedef enum JsonType {
  JSON_NULL = 0,
  JSON_BOOL,
  JSON_INT,
  JSON_DOUBLE,
  JSON_STRING,
  JSON_ARRAY,
  JSON_OBJECT
} JsonType;

typedef struct JsonVal  JsonVal;
typedef struct JsonPair JsonPair;

struct JsonPair {
  char*    key;
  JsonVal* val;
};

struct JsonVal {
  JsonType type;
  int      b;
  int64_t  i;
  double   d;
  char*    s;
  JsonVal** arr;
  size_t    arr_len;
  JsonPair* obj;
  size_t    obj_len;
};

static JsonVal* json_new(JsonType t) {
  JsonVal* v = (JsonVal*)calloc(1, sizeof(JsonVal));
  if (v) v->type = t;
  return v;
}

static void json_free(JsonVal* v) {
  size_t i;
  if (!v) return;
  if (v->type == JSON_STRING) {
    if (v->s) {
      SecureZeroMemory(v->s, strlen(v->s));
      free(v->s);
    }
  } else if (v->type == JSON_ARRAY) {
    for (i = 0; i < v->arr_len; ++i) json_free(v->arr[i]);
    free(v->arr);
  } else if (v->type == JSON_OBJECT) {
    for (i = 0; i < v->obj_len; ++i) {
      free(v->obj[i].key);
      json_free(v->obj[i].val);
    }
    free(v->obj);
  }
  free(v);
}

typedef struct JsonParser {
  const char* src;
  size_t      len;
  size_t      pos;
  int         depth;
} JsonParser;

static void jp_skip_ws(JsonParser* p) {
  while (p->pos < p->len) {
    unsigned char c = (unsigned char)p->src[p->pos];
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      p->pos++;
    } else {
      break;
    }
  }
}

static int jp_parse_hex4(JsonParser* p, unsigned int* out) {
  unsigned int v = 0;
  int          i;
  if (p->pos + 4 > p->len) return 0;
  for (i = 0; i < 4; ++i) {
    char c = p->src[p->pos++];
    v <<= 4;
    if (c >= '0' && c <= '9') v |= (unsigned int)(c - '0');
    else if (c >= 'a' && c <= 'f') v |= (unsigned int)(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') v |= (unsigned int)(c - 'A' + 10);
    else return 0;
  }
  *out = v;
  return 1;
}

static int db_append_utf8_cp(DynBuf* b, unsigned int cp) {
  if (cp <= 0x7Fu) {
    return db_append_ch(b, (char)cp);
  } else if (cp <= 0x7FFu) {
    return db_append_ch(b, (char)(0xC0u | (cp >> 6))) &&
           db_append_ch(b, (char)(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0xFFFFu) {
    return db_append_ch(b, (char)(0xE0u | (cp >> 12))) &&
           db_append_ch(b, (char)(0x80u | ((cp >> 6) & 0x3Fu))) &&
           db_append_ch(b, (char)(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0x10FFFFu) {
    return db_append_ch(b, (char)(0xF0u | (cp >> 18))) &&
           db_append_ch(b, (char)(0x80u | ((cp >> 12) & 0x3Fu))) &&
           db_append_ch(b, (char)(0x80u | ((cp >> 6) & 0x3Fu))) &&
           db_append_ch(b, (char)(0x80u | (cp & 0x3Fu)));
  }
  return 0;
}

static char* jp_parse_string_raw(JsonParser* p) {
  DynBuf b;
  if (p->pos >= p->len || p->src[p->pos] != '"') return NULL;
  p->pos++;
  db_init(&b);
  if (!db_reserve(&b, 16)) return NULL;
  b.data[0] = '\0';

  while (p->pos < p->len) {
    char c = p->src[p->pos++];
    if (c == '"') {
      return b.data;
    }
    if (c == '\\') {
      char e;
      if (p->pos >= p->len) {
        db_free(&b);
        return NULL;
      }
      e = p->src[p->pos++];
      switch (e) {
        case '"':  if (!db_append_ch(&b, '"'))  { db_free(&b); return NULL; } break;
        case '\\': if (!db_append_ch(&b, '\\')) { db_free(&b); return NULL; } break;
        case '/':  if (!db_append_ch(&b, '/'))  { db_free(&b); return NULL; } break;
        case 'b':  if (!db_append_ch(&b, '\b')) { db_free(&b); return NULL; } break;
        case 'f':  if (!db_append_ch(&b, '\f')) { db_free(&b); return NULL; } break;
        case 'n':  if (!db_append_ch(&b, '\n')) { db_free(&b); return NULL; } break;
        case 'r':  if (!db_append_ch(&b, '\r')) { db_free(&b); return NULL; } break;
        case 't':  if (!db_append_ch(&b, '\t')) { db_free(&b); return NULL; } break;
        case 'u': {
          unsigned int cp = 0;
          if (!jp_parse_hex4(p, &cp)) { db_free(&b); return NULL; }
          if (cp == 0u || (cp >= 0xDC00u && cp <= 0xDFFFu)) {
            /* 拒绝嵌入式 NUL 字符与孤立低代理项 */
            db_free(&b);
            return NULL;
          }
          if (cp >= 0xD800u && cp <= 0xDBFFu) {
            unsigned int lo = 0;
            if (p->pos + 6 > p->len || p->src[p->pos] != '\\' || p->src[p->pos + 1] != 'u') {
              /* 拒绝孤立高代理项 */
              db_free(&b);
              return NULL;
            }
            p->pos += 2;
            if (!jp_parse_hex4(p, &lo) || lo < 0xDC00u || lo > 0xDFFFu) {
              db_free(&b);
              return NULL;
            }
            cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
          }
          if (!db_append_utf8_cp(&b, cp)) { db_free(&b); return NULL; }
          break;
        }
        default:
          db_free(&b);
          return NULL;
      }
    } else if ((unsigned char)c < 0x20u) {
      db_free(&b);
      return NULL;
    } else {
      if (!db_append_ch(&b, c)) { db_free(&b); return NULL; }
    }
  }
  db_free(&b);
  return NULL;
}

static JsonVal* jp_parse_val(JsonParser* p);

static JsonVal* jp_parse_array(JsonParser* p) {
  JsonVal* v;
  size_t   cap = 0;
  p->pos++; /* '[' */
  v = json_new(JSON_ARRAY);
  if (!v) return NULL;
  jp_skip_ws(p);
  if (p->pos < p->len && p->src[p->pos] == ']') {
    p->pos++;
    return v;
  }
  for (;;) {
    JsonVal*  item;
    JsonVal** next;
    jp_skip_ws(p);
    item = jp_parse_val(p);
    if (!item) { json_free(v); return NULL; }
    if (v->arr_len >= cap) {
      size_t ncap = cap ? cap * 2 : 8;
      next = (JsonVal**)realloc(v->arr, ncap * sizeof(JsonVal*));
      if (!next) { json_free(item); json_free(v); return NULL; }
      v->arr = next;
      cap = ncap;
    }
    v->arr[v->arr_len++] = item;
    jp_skip_ws(p);
    if (p->pos < p->len && p->src[p->pos] == ',') {
      p->pos++;
      continue;
    }
    if (p->pos < p->len && p->src[p->pos] == ']') {
      p->pos++;
      return v;
    }
    json_free(v);
    return NULL;
  }
}

static JsonVal* jp_parse_object(JsonParser* p) {
  JsonVal* v;
  size_t   cap = 0;
  p->pos++; /* '{' */
  v = json_new(JSON_OBJECT);
  if (!v) return NULL;
  jp_skip_ws(p);
  if (p->pos < p->len && p->src[p->pos] == '}') {
    p->pos++;
    return v;
  }
  for (;;) {
    char*     key;
    JsonVal*  val;
    JsonPair* next;
    jp_skip_ws(p);
    key = jp_parse_string_raw(p);
    if (!key) { json_free(v); return NULL; }
    jp_skip_ws(p);
    if (p->pos >= p->len || p->src[p->pos] != ':') {
      free(key);
      json_free(v);
      return NULL;
    }
    p->pos++;
    jp_skip_ws(p);
    val = jp_parse_val(p);
    if (!val) {
      free(key);
      json_free(v);
      return NULL;
    }
    if (v->obj_len >= cap) {
      size_t ncap = cap ? cap * 2 : 8;
      next = (JsonPair*)realloc(v->obj, ncap * sizeof(JsonPair));
      if (!next) { free(key); json_free(val); json_free(v); return NULL; }
      v->obj = next;
      cap = ncap;
    }
    v->obj[v->obj_len].key = key;
    v->obj[v->obj_len].val = val;
    v->obj_len++;
    jp_skip_ws(p);
    if (p->pos < p->len && p->src[p->pos] == ',') {
      p->pos++;
      continue;
    }
    if (p->pos < p->len && p->src[p->pos] == '}') {
      p->pos++;
      return v;
    }
    json_free(v);
    return NULL;
  }
}

static JsonVal* jp_parse_number(JsonParser* p) {
  size_t   start = p->pos;
  int      is_float = 0;
  char     buf[64];
  size_t   n;
  char*    end = NULL;
  JsonVal* v;

  if (p->pos < p->len && p->src[p->pos] == '-') p->pos++;
  if (p->pos >= p->len || !isdigit((unsigned char)p->src[p->pos])) return NULL;
  if (p->src[p->pos] == '0') {
    p->pos++;
    /* RFC 8259 禁止前导零（如 01、-00） */
    if (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) return NULL;
  } else {
    while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
  }
  if (p->pos < p->len && p->src[p->pos] == '.') {
    is_float = 1;
    p->pos++;
    if (p->pos >= p->len || !isdigit((unsigned char)p->src[p->pos])) return NULL;
    while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
  }
  if (p->pos < p->len && (p->src[p->pos] == 'e' || p->src[p->pos] == 'E')) {
    is_float = 1;
    p->pos++;
    if (p->pos < p->len && (p->src[p->pos] == '+' || p->src[p->pos] == '-')) p->pos++;
    if (p->pos >= p->len || !isdigit((unsigned char)p->src[p->pos])) return NULL;
    while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
  }
  n = p->pos - start;
  if (n == 0 || n >= sizeof(buf)) return NULL;
  memcpy(buf, p->src + start, n);
  buf[n] = '\0';

  if (is_float) {
    _locale_t loc = get_c_locale();
    double    d;
    errno = 0;
    d = loc ? _strtod_l(buf, &end, loc) : strtod(buf, &end);
    if (!end || *end != '\0' || errno == ERANGE || !isfinite(d)) return NULL;
    v = json_new(JSON_DOUBLE);
    if (v) v->d = d;
    return v;
  } else {
    long long i;
    errno = 0;
    i = strtoll(buf, &end, 10);
    if (!end || *end != '\0') return NULL;
    if (errno == ERANGE) {
      _locale_t loc = get_c_locale();
      double    d;
      errno = 0;
      d = loc ? _strtod_l(buf, &end, loc) : strtod(buf, &end);
      if (!end || *end != '\0' || errno == ERANGE || !isfinite(d)) return NULL;
      v = json_new(JSON_DOUBLE);
      if (v) v->d = d;
      return v;
    }
    v = json_new(JSON_INT);
    if (v) v->i = (int64_t)i;
    return v;
  }
}

static JsonVal* jp_parse_val(JsonParser* p) {
  char     c;
  JsonVal* v;
  jp_skip_ws(p);
  if (p->pos >= p->len || p->depth > 64) return NULL;
  c = p->src[p->pos];
  if (c == 'n' && p->pos + 4 <= p->len && memcmp(p->src + p->pos, "null", 4) == 0) {
    p->pos += 4;
    return json_new(JSON_NULL);
  }
  if (c == 't' && p->pos + 4 <= p->len && memcmp(p->src + p->pos, "true", 4) == 0) {
    p->pos += 4;
    v = json_new(JSON_BOOL);
    if (v) v->b = 1;
    return v;
  }
  if (c == 'f' && p->pos + 5 <= p->len && memcmp(p->src + p->pos, "false", 5) == 0) {
    p->pos += 5;
    v = json_new(JSON_BOOL);
    if (v) v->b = 0;
    return v;
  }
  if (c == '"') {
    char* s = jp_parse_string_raw(p);
    if (!s) return NULL;
    v = json_new(JSON_STRING);
    if (!v) { free(s); return NULL; }
    v->s = s;
    return v;
  }
  if (c == '[') {
    p->depth++;
    v = jp_parse_array(p);
    p->depth--;
    return v;
  }
  if (c == '{') {
    p->depth++;
    v = jp_parse_object(p);
    p->depth--;
    return v;
  }
  if (c == '-' || isdigit((unsigned char)c)) {
    return jp_parse_number(p);
  }
  return NULL;
}

static JsonVal* json_parse(const char* text, size_t len) {
  JsonParser p;
  JsonVal*   v;
  if (!text) return NULL;
  p.src = text;
  p.len = len;
  p.pos = 0;
  p.depth = 0;
  v = jp_parse_val(&p);
  if (!v) return NULL;
  jp_skip_ws(&p);
  if (p.pos != p.len) {
    json_free(v);
    return NULL;
  }
  return v;
}

static const JsonVal* json_get(const JsonVal* obj, const char* key) {
  size_t i;
  if (!obj || obj->type != JSON_OBJECT || !key) return NULL;
  for (i = 0; i < obj->obj_len; ++i) {
    if (strcmp(obj->obj[i].key, key) == 0) return obj->obj[i].val;
  }
  return NULL;
}

static const char* json_str(const JsonVal* v, const char* def) {
  return (v && v->type == JSON_STRING && v->s) ? v->s : def;
}

static int64_t json_i64(const JsonVal* v, int64_t def) {
  if (!v) return def;
  if (v->type == JSON_INT) return v->i;
  if (v->type == JSON_DOUBLE) {
    if (!isfinite(v->d) || v->d < -9223372036854775808.0 || v->d >= 9223372036854775808.0) return def;
    return (int64_t)v->d;
  }
  return def;
}

static double json_dbl(const JsonVal* v, double def) {
  if (!v) return def;
  if (v->type == JSON_DOUBLE) return v->d;
  if (v->type == JSON_INT) return (double)v->i;
  return def;
}

static int json_bool(const JsonVal* v, int def) {
  if (!v) return def;
  if (v->type == JSON_BOOL) return v->b ? 1 : 0;
  if (v->type == JSON_INT) return v->i != 0 ? 1 : 0;
  return def;
}

static int json_is_null(const JsonVal* v) {
  return (!v || v->type == JSON_NULL) ? 1 : 0;
}

static int json_append_escaped(DynBuf* b, const char* s) {
  if (!db_append_ch(b, '"')) return 0;
  if (s) {
    while (*s) {
      unsigned char c = (unsigned char)*s++;
      switch (c) {
        case '"':  if (!db_append_str(b, "\\\"")) return 0; break;
        case '\\': if (!db_append_str(b, "\\\\")) return 0; break;
        case '\b': if (!db_append_str(b, "\\b"))  return 0; break;
        case '\f': if (!db_append_str(b, "\\f"))  return 0; break;
        case '\n': if (!db_append_str(b, "\\n"))  return 0; break;
        case '\r': if (!db_append_str(b, "\\r"))  return 0; break;
        case '\t': if (!db_append_str(b, "\\t"))  return 0; break;
        default:
          if (c < 0x20u) {
            char tmp[8];
            snprintf(tmp, sizeof(tmp), "\\u%04x", (unsigned int)c);
            if (!db_append_str(b, tmp)) return 0;
          } else {
            if (!db_append_ch(b, (char)c)) return 0;
          }
          break;
      }
    }
  }
  return db_append_ch(b, '"');
}

static int json_dump_into(DynBuf* b, const JsonVal* v) {
  size_t i;
  if (!v || v->type == JSON_NULL) return db_append_str(b, "null");
  switch (v->type) {
    case JSON_BOOL:
      return db_append_str(b, v->b ? "true" : "false");
    case JSON_INT:
      return db_append_i64(b, v->i);
    case JSON_DOUBLE: {
      char      tmp[64];
      _locale_t loc = get_c_locale();
      int       n;
      if (!isfinite(v->d)) return db_append_str(b, "null");
      n = loc ? _snprintf_s_l(tmp, sizeof(tmp), _TRUNCATE, "%.17g", loc, v->d) : snprintf(tmp, sizeof(tmp), "%.17g", v->d);
      return n > 0 ? db_append_mem(b, tmp, (size_t)n) : 0;
    }
    case JSON_STRING:
      return json_append_escaped(b, v->s);
    case JSON_ARRAY:
      if (!db_append_ch(b, '[')) return 0;
      for (i = 0; i < v->arr_len; ++i) {
        if (i > 0 && !db_append_ch(b, ',')) return 0;
        if (!json_dump_into(b, v->arr[i])) return 0;
      }
      return db_append_ch(b, ']');
    case JSON_OBJECT:
      if (!db_append_ch(b, '{')) return 0;
      for (i = 0; i < v->obj_len; ++i) {
        if (i > 0 && !db_append_ch(b, ',')) return 0;
        if (!json_append_escaped(b, v->obj[i].key)) return 0;
        if (!db_append_ch(b, ':')) return 0;
        if (!json_dump_into(b, v->obj[i].val)) return 0;
      }
      return db_append_ch(b, '}');
    default:
      return db_append_str(b, "null");
  }
}

/* JSON 对象构造小帮手 */
static int jb_field_str(DynBuf* b, int* first, const char* key, const char* val) {
  if (!(*first)) {
    if (!db_append_ch(b, ',')) return 0;
  }
  *first = 0;
  return json_append_escaped(b, key) && db_append_ch(b, ':') && json_append_escaped(b, val ? val : "");
}

static int jb_field_i64(DynBuf* b, int* first, const char* key, int64_t val) {
  if (!(*first)) {
    if (!db_append_ch(b, ',')) return 0;
  }
  *first = 0;
  return json_append_escaped(b, key) && db_append_ch(b, ':') && db_append_i64(b, val);
}

static int jb_field_bool(DynBuf* b, int* first, const char* key, int val) {
  if (!(*first)) {
    if (!db_append_ch(b, ',')) return 0;
  }
  *first = 0;
  return json_append_escaped(b, key) && db_append_ch(b, ':') && db_append_str(b, val ? "true" : "false");
}

static int jb_field_raw(DynBuf* b, int* first, const char* key, const char* raw_json) {
  if (!(*first)) {
    if (!db_append_ch(b, ',')) return 0;
  }
  *first = 0;
  return json_append_escaped(b, key) && db_append_ch(b, ':') && db_append_str(b, raw_json);
}

/* ==================== 内置纯 C SHA-256（FIPS 180-4） ==================== */

typedef struct Sha256Ctx {
  uint32_t state[8];
  uint64_t total_bytes;
  uint8_t  buf[64];
  size_t   buf_len;
} Sha256Ctx;

static const uint32_t kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

static uint32_t sha256_rotr(uint32_t x, unsigned int n) {
  return (x >> n) | (x << (32u - n));
}

static void sha256_transform(Sha256Ctx* ctx, const uint8_t block[64]) {
  uint32_t w[64];
  uint32_t a, b, c, d, e, f, g, h;
  int      i;

  for (i = 0; i < 16; ++i) {
    w[i] = ((uint32_t)block[i * 4] << 24) |
           ((uint32_t)block[i * 4 + 1] << 16) |
           ((uint32_t)block[i * 4 + 2] << 8) |
           ((uint32_t)block[i * 4 + 3]);
  }
  for (i = 16; i < 64; ++i) {
    uint32_t s0 = sha256_rotr(w[i - 15], 7u) ^ sha256_rotr(w[i - 15], 18u) ^ (w[i - 15] >> 3);
    uint32_t s1 = sha256_rotr(w[i - 2], 17u) ^ sha256_rotr(w[i - 2], 19u) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }

  a = ctx->state[0];
  b = ctx->state[1];
  c = ctx->state[2];
  d = ctx->state[3];
  e = ctx->state[4];
  f = ctx->state[5];
  g = ctx->state[6];
  h = ctx->state[7];

  for (i = 0; i < 64; ++i) {
    uint32_t S1 = sha256_rotr(e, 6u) ^ sha256_rotr(e, 11u) ^ sha256_rotr(e, 25u);
    uint32_t ch = (e & f) ^ ((~e) & g);
    uint32_t temp1 = h + S1 + ch + kSha256K[i] + w[i];
    uint32_t S0 = sha256_rotr(a, 2u) ^ sha256_rotr(a, 13u) ^ sha256_rotr(a, 22u);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t temp2 = S0 + maj;

    h = g;
    g = f;
    f = e;
    e = d + temp1;
    d = c;
    c = b;
    b = a;
    a = temp1 + temp2;
  }

  ctx->state[0] += a;
  ctx->state[1] += b;
  ctx->state[2] += c;
  ctx->state[3] += d;
  ctx->state[4] += e;
  ctx->state[5] += f;
  ctx->state[6] += g;
  ctx->state[7] += h;
  SecureZeroMemory(w, sizeof(w));
}

static void sha256_init(Sha256Ctx* ctx) {
  ctx->state[0] = 0x6a09e667u;
  ctx->state[1] = 0xbb67ae85u;
  ctx->state[2] = 0x3c6ef372u;
  ctx->state[3] = 0xa54ff53au;
  ctx->state[4] = 0x510e527fu;
  ctx->state[5] = 0x9b05688cu;
  ctx->state[6] = 0x1f83d9abu;
  ctx->state[7] = 0x5be0cd19u;
  ctx->total_bytes = 0;
  ctx->buf_len = 0;
}

static void sha256_update(Sha256Ctx* ctx, const uint8_t* data, size_t len) {
  if (!data || len == 0) return;
  ctx->total_bytes += (uint64_t)len;
  if (ctx->buf_len > 0) {
    size_t take = 64u - ctx->buf_len;
    if (take > len) take = len;
    memcpy(ctx->buf + ctx->buf_len, data, take);
    ctx->buf_len += take;
    data += take;
    len -= take;
    if (ctx->buf_len == 64u) {
      sha256_transform(ctx, ctx->buf);
      ctx->buf_len = 0;
    }
  }
  while (len >= 64u) {
    sha256_transform(ctx, data);
    data += 64u;
    len -= 64u;
  }
  if (len > 0) {
    memcpy(ctx->buf, data, len);
    ctx->buf_len = len;
  }
}

static void sha256_final(Sha256Ctx* ctx, uint8_t out_digest[32]) {
  uint64_t bit_len = ctx->total_bytes << 3;
  int      i;

  ctx->buf[ctx->buf_len++] = 0x80u;
  if (ctx->buf_len > 56u) {
    memset(ctx->buf + ctx->buf_len, 0, 64u - ctx->buf_len);
    sha256_transform(ctx, ctx->buf);
    ctx->buf_len = 0;
  }
  memset(ctx->buf + ctx->buf_len, 0, 56u - ctx->buf_len);
  for (i = 0; i < 8; ++i) {
    ctx->buf[56 + i] = (uint8_t)((bit_len >> (56 - i * 8)) & 0xFFu);
  }
  sha256_transform(ctx, ctx->buf);

  for (i = 0; i < 8; ++i) {
    out_digest[i * 4]     = (uint8_t)((ctx->state[i] >> 24) & 0xFFu);
    out_digest[i * 4 + 1] = (uint8_t)((ctx->state[i] >> 16) & 0xFFu);
    out_digest[i * 4 + 2] = (uint8_t)((ctx->state[i] >> 8) & 0xFFu);
    out_digest[i * 4 + 3] = (uint8_t)(ctx->state[i] & 0xFFu);
  }
  SecureZeroMemory(ctx, sizeof(*ctx));
}

static void sha256_bytes(const uint8_t* data, size_t len, uint8_t out_digest[32]) {
  Sha256Ctx ctx;
  sha256_init(&ctx);
  if (len > 0 && data) sha256_update(&ctx, data, len);
  sha256_final(&ctx, out_digest);
}

static int sha256_file_hex(const char* path, char out_hex[65]) {
  wchar_t*  wpath;
  HANDLE    hf = INVALID_HANDLE_VALUE;
  Sha256Ctx ctx;
  uint8_t   buf[32768];
  uint8_t   digest[32];
  int       ok = 0;

  if (!path || !path[0] || !out_hex) return 0;
  out_hex[0] = '\0';
  wpath = utf8_to_wide(path);
  if (!wpath) return 0;
  hf = CreateFileW(
      wpath,
      GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
      NULL,
      OPEN_EXISTING,
      FILE_FLAG_SEQUENTIAL_SCAN,
      NULL);
  free(wpath);
  if (hf == INVALID_HANDLE_VALUE) return 0;

  sha256_init(&ctx);
  for (;;) {
    DWORD got = 0;
    if (!ReadFile(hf, buf, (DWORD)sizeof(buf), &got, NULL)) {
      goto done;
    }
    if (got == 0) break;
    sha256_update(&ctx, buf, (size_t)got);
  }
  sha256_final(&ctx, digest);
  bytes_to_hex(digest, 32, out_hex);
  ok = 1;

done:
  SecureZeroMemory(&ctx, sizeof(ctx));
  CloseHandle(hf);
  return ok;
}

/* ==================== 内置纯 C ECDSA P-256 (secp256r1) 验签 ==================== */
/* 256 位无符号整数按小端 8 x 32 位肢体表示：a[0] 为最低 32 位，a[7] 为最高 32 位 */

static const uint32_t kP256P[8] = {
    0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000001u, 0xFFFFFFFFu};

static const uint32_t kP256PMinus2[8] = {
    0xFFFFFFFDu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000001u, 0xFFFFFFFFu};

static const uint32_t kP256B[8] = {
    0x27D2604Bu, 0x3BCE3C3Eu, 0xCC53B0F6u, 0x651D06B0u,
    0x769886BCu, 0xB3EBBD55u, 0xAA3A93E7u, 0x5AC635D8u};

static const uint32_t kP256N[8] = {
    0xFC632551u, 0xF3B9CAC2u, 0xA7179E84u, 0xBCE6FAADu,
    0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0xFFFFFFFFu};

static const uint32_t kP256NMinus2[8] = {
    0xFC63254Fu, 0xF3B9CAC2u, 0xA7179E84u, 0xBCE6FAADu,
    0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0xFFFFFFFFu};

static const uint32_t kP256Gx[8] = {
    0xD898C296u, 0xF4A13945u, 0x2DEB33A0u, 0x77037D81u,
    0x63A440F2u, 0xF8BCE6E5u, 0xE12C4247u, 0x6B17D1F2u};

static const uint32_t kP256Gy[8] = {
    0x37BF51F5u, 0xCBB64068u, 0x6B315ECEu, 0x2BCE3357u,
    0x7C0F9E16u, 0x8EE7EB4Au, 0xFE1A7F9Bu, 0x4FE342E2u};

typedef struct P256JacPoint {
  uint32_t x[8];
  uint32_t y[8];
  uint32_t z[8];
  int      inf;
} P256JacPoint;

static void u256_from_be(uint32_t out[8], const uint8_t in[32]) {
  int i;
  for (i = 0; i < 8; ++i) {
    int off = (7 - i) * 4;
    out[i] = ((uint32_t)in[off] << 24) |
             ((uint32_t)in[off + 1] << 16) |
             ((uint32_t)in[off + 2] << 8) |
             ((uint32_t)in[off + 3]);
  }
}

static void u256_copy(uint32_t dst[8], const uint32_t src[8]) {
  memcpy(dst, src, sizeof(uint32_t) * 8u);
}

static void u256_set_zero(uint32_t out[8]) {
  memset(out, 0, sizeof(uint32_t) * 8u);
}

static void u256_set_one(uint32_t out[8]) {
  u256_set_zero(out);
  out[0] = 1u;
}

static int u256_is_zero(const uint32_t a[8]) {
  uint32_t acc = 0;
  int      i;
  for (i = 0; i < 8; ++i) acc |= a[i];
  return acc == 0u;
}

static int u256_cmp(const uint32_t a[8], const uint32_t b[8]) {
  int i;
  for (i = 7; i >= 0; --i) {
    if (a[i] < b[i]) return -1;
    if (a[i] > b[i]) return 1;
  }
  return 0;
}

static int u256_get_bit(const uint32_t a[8], int bit) {
  return (int)((a[bit >> 5] >> (unsigned int)(bit & 31)) & 1u);
}

static uint32_t u256_add_raw(uint32_t out[8], const uint32_t a[8], const uint32_t b[8]) {
  uint64_t carry = 0;
  int      i;
  for (i = 0; i < 8; ++i) {
    uint64_t s = (uint64_t)a[i] + (uint64_t)b[i] + carry;
    out[i] = (uint32_t)(s & 0xFFFFFFFFULL);
    carry = s >> 32;
  }
  return (uint32_t)carry;
}

static uint32_t u256_sub_raw(uint32_t out[8], const uint32_t a[8], const uint32_t b[8]) {
  uint64_t borrow = 0;
  int      i;
  for (i = 0; i < 8; ++i) {
    uint64_t ai = (uint64_t)a[i];
    uint64_t bi = (uint64_t)b[i] + borrow;
    if (ai >= bi) {
      out[i] = (uint32_t)(ai - bi);
      borrow = 0;
    } else {
      out[i] = (uint32_t)((1ULL << 32) + ai - bi);
      borrow = 1;
    }
  }
  return (uint32_t)borrow;
}

static void u256_add_mod(uint32_t out[8], const uint32_t a[8], const uint32_t b[8], const uint32_t mod[8]) {
  uint32_t c = u256_add_raw(out, a, b);
  if (c || u256_cmp(out, mod) >= 0) {
    u256_sub_raw(out, out, mod);
  }
}

static void u256_sub_mod(uint32_t out[8], const uint32_t a[8], const uint32_t b[8], const uint32_t mod[8]) {
  if (u256_sub_raw(out, a, b)) {
    u256_add_raw(out, out, mod);
  }
}

/* 有限域 F_p (p = 2^256 - 2^224 + 2^192 + 2^96 - 1) 运算 */
static void fp_add(uint32_t out[8], const uint32_t a[8], const uint32_t b[8]) {
  u256_add_mod(out, a, b, kP256P);
}

static void fp_sub(uint32_t out[8], const uint32_t a[8], const uint32_t b[8]) {
  u256_sub_mod(out, a, b, kP256P);
}

static void fp_reduce_512(uint32_t out[8], const uint32_t c[16]) {
  int64_t t[8];
  int64_t carry;
  int     i;
  int     pass;

  /* NIST FIPS 186-4 P-256 Solinas 快速约简：s1 + 2*s2 + 2*s3 + s4 + s5 - d1 - d2 - d3 - d4 */
  t[0] = (int64_t)c[0] + (int64_t)c[8] + (int64_t)c[9] - (int64_t)c[11] - (int64_t)c[12] - (int64_t)c[13] - (int64_t)c[14];
  t[1] = (int64_t)c[1] + (int64_t)c[9] + (int64_t)c[10] - (int64_t)c[12] - (int64_t)c[13] - (int64_t)c[14] - (int64_t)c[15];
  t[2] = (int64_t)c[2] + (int64_t)c[10] + (int64_t)c[11] - (int64_t)c[13] - (int64_t)c[14] - (int64_t)c[15];
  t[3] = (int64_t)c[3] + 2 * (int64_t)c[11] + 2 * (int64_t)c[12] + (int64_t)c[13] - (int64_t)c[15] - (int64_t)c[8] - (int64_t)c[9];
  t[4] = (int64_t)c[4] + 2 * (int64_t)c[12] + 2 * (int64_t)c[13] + (int64_t)c[14] - (int64_t)c[9] - (int64_t)c[10];
  t[5] = (int64_t)c[5] + 2 * (int64_t)c[13] + 2 * (int64_t)c[14] + (int64_t)c[15] - (int64_t)c[10] - (int64_t)c[11];
  t[6] = (int64_t)c[6] + 3 * (int64_t)c[14] + 2 * (int64_t)c[15] + (int64_t)c[13] - (int64_t)c[8] - (int64_t)c[9];
  t[7] = (int64_t)c[7] + 3 * (int64_t)c[15] + (int64_t)c[8] - (int64_t)c[10] - (int64_t)c[11] - (int64_t)c[12] - (int64_t)c[13];

  for (pass = 0; pass < 4; ++pass) {
    carry = 0;
    for (i = 0; i < 8; ++i) {
      int64_t  v = t[i] + carry;
      uint32_t lo = (uint32_t)(uint64_t)v;
      t[i] = (int64_t)lo;
      carry = (v - (int64_t)lo) / ((int64_t)1 << 32);
    }
    if (carry == 0) break;
    /* 折叠 carry * 2^256 == carry * (2^224 - 2^192 - 2^96 + 1) (mod p) */
    t[0] += carry;
    t[3] -= carry;
    t[6] -= carry;
    t[7] += carry;
  }

  for (i = 0; i < 8; ++i) out[i] = (uint32_t)t[i];
  if (u256_cmp(out, kP256P) >= 0) {
    u256_sub_raw(out, out, kP256P);
  }
}

static void fp_mul(uint32_t out[8], const uint32_t a[8], const uint32_t b[8]) {
  uint32_t prod[16];
  int      i;
  int      j;

  memset(prod, 0, sizeof(prod));
  for (i = 0; i < 8; ++i) {
    uint64_t carry = 0;
    uint64_t ai = (uint64_t)a[i];
    for (j = 0; j < 8; ++j) {
      uint64_t cur = (uint64_t)prod[i + j] + ai * (uint64_t)b[j] + carry;
      prod[i + j] = (uint32_t)(cur & 0xFFFFFFFFULL);
      carry = cur >> 32;
    }
    prod[i + 8] = (uint32_t)carry;
  }
  fp_reduce_512(out, prod);
}

static void fp_sqr(uint32_t out[8], const uint32_t a[8]) {
  fp_mul(out, a, a);
}

/* 费马小定理求逆：a^(p-2) mod p */
static void fp_inv(uint32_t out[8], const uint32_t a[8]) {
  uint32_t res[8];
  uint32_t base[8];
  int      bit;

  u256_set_one(res);
  u256_copy(base, a);
  for (bit = 255; bit >= 0; --bit) {
    fp_sqr(res, res);
    if (u256_get_bit(kP256PMinus2, bit)) {
      fp_mul(res, res, base);
    }
  }
  u256_copy(out, res);
}

/* 标量环 mod n 乘法与求逆（仅在验签前置 3 次标量步骤调用） */
static void fn_mul(uint32_t out[8], const uint32_t a[8], const uint32_t b[8]) {
  uint32_t res[8];
  uint32_t a_copy[8];
  uint32_t b_copy[8];
  int      bit;

  u256_set_zero(res);
  u256_copy(a_copy, a);
  u256_copy(b_copy, b);
  for (bit = 255; bit >= 0; --bit) {
    u256_add_mod(res, res, res, kP256N);
    if (u256_get_bit(b_copy, bit)) {
      u256_add_mod(res, res, a_copy, kP256N);
    }
  }
  u256_copy(out, res);
}

static void fn_inv(uint32_t out[8], const uint32_t a[8]) {
  uint32_t res[8];
  uint32_t base[8];
  int      bit;

  u256_set_one(res);
  u256_copy(base, a);
  for (bit = 255; bit >= 0; --bit) {
    fn_mul(res, res, res);
    if (u256_get_bit(kP256NMinus2, bit)) {
      fn_mul(res, res, base);
    }
  }
  u256_copy(out, res);
}

/* 雅可比坐标倍点（a = -3 特化公式） */
static void p256_point_double(P256JacPoint* out, const P256JacPoint* p) {
  uint32_t t1[8], t2[8], t3[8], m[8], y2[8], s[8], x3[8], y3[8], z3[8], tmp[8];

  if (p->inf || u256_is_zero(p->y)) {
    out->inf = 1;
    return;
  }

  fp_sqr(t1, p->z);          /* Z1^2 */
  fp_sub(t2, p->x, t1);      /* X1 - Z1^2 */
  fp_add(t3, p->x, t1);      /* X1 + Z1^2 */
  fp_mul(t2, t2, t3);        /* X1^2 - Z1^4 */
  fp_add(m, t2, t2);         /* 2 * (X1^2 - Z1^4) */
  fp_add(m, m, t2);          /* M = 3 * (X1^2 - Z1^4) */

  fp_sqr(y2, p->y);          /* Y1^2 */
  fp_mul(s, p->x, y2);       /* X1 * Y1^2 */
  fp_add(s, s, s);           /* 2 * X1 * Y1^2 */
  fp_add(s, s, s);           /* S = 4 * X1 * Y1^2 */

  fp_sqr(x3, m);             /* M^2 */
  fp_add(tmp, s, s);         /* 2 * S */
  fp_sub(x3, x3, tmp);       /* X3 = M^2 - 2*S */

  fp_sub(tmp, s, x3);        /* S - X3 */
  fp_mul(y3, m, tmp);        /* M * (S - X3) */
  fp_sqr(tmp, y2);           /* Y1^4 */
  fp_add(tmp, tmp, tmp);     /* 2 * Y1^4 */
  fp_add(tmp, tmp, tmp);     /* 4 * Y1^4 */
  fp_add(tmp, tmp, tmp);     /* 8 * Y1^4 */
  fp_sub(y3, y3, tmp);       /* Y3 = M*(S - X3) - 8*Y1^4 */

  fp_mul(z3, p->y, p->z);    /* Y1 * Z1 */
  fp_add(z3, z3, z3);        /* Z3 = 2 * Y1 * Z1 */

  u256_copy(out->x, x3);
  u256_copy(out->y, y3);
  u256_copy(out->z, z3);
  out->inf = 0;
}

/* 雅可比坐标一般点加（完整处理无穷远点、相等倍点与互逆消去） */
static void p256_point_add(P256JacPoint* out, const P256JacPoint* p, const P256JacPoint* q) {
  uint32_t z1z1[8], z2z2[8], u1[8], u2[8], s1[8], s2[8];
  uint32_t h[8], r[8], hh[8], hhh[8], v[8], x3[8], y3[8], z3[8], tmp[8];

  if (p->inf) {
    *out = *q;
    return;
  }
  if (q->inf) {
    *out = *p;
    return;
  }

  fp_sqr(z1z1, p->z);
  fp_sqr(z2z2, q->z);
  fp_mul(u1, p->x, z2z2);
  fp_mul(u2, q->x, z1z1);
  fp_mul(s1, p->y, z2z2);
  fp_mul(s1, s1, q->z);
  fp_mul(s2, q->y, z1z1);
  fp_mul(s2, s2, p->z);

  fp_sub(h, u2, u1);
  fp_sub(r, s2, s1);

  if (u256_is_zero(h)) {
    if (u256_is_zero(r)) {
      p256_point_double(out, p);
    } else {
      out->inf = 1;
    }
    return;
  }

  fp_sqr(hh, h);
  fp_mul(hhh, hh, h);
  fp_mul(v, u1, hh);

  fp_sqr(x3, r);
  fp_sub(x3, x3, hhh);
  fp_add(tmp, v, v);
  fp_sub(x3, x3, tmp);

  fp_sub(tmp, v, x3);
  fp_mul(y3, r, tmp);
  fp_mul(tmp, s1, hhh);
  fp_sub(y3, y3, tmp);

  fp_mul(z3, h, p->z);
  fp_mul(z3, z3, q->z);

  u256_copy(out->x, x3);
  u256_copy(out->y, y3);
  u256_copy(out->z, z3);
  out->inf = 0;
}

/* 校验 65 字节非压缩点：0x04 || X || Y，满足 0 <= X, Y < p 且 Y^2 == X^3 - 3*X + b (mod p) */
static int p256_parse_pubkey(const uint8_t pub[65], uint32_t out_x[8], uint32_t out_y[8]) {
  uint32_t x[8], y[8], lhs[8], rhs[8], t[8];

  if (!pub || pub[0] != 0x04u) return 0;
  u256_from_be(x, pub + 1);
  u256_from_be(y, pub + 33);
  if (u256_cmp(x, kP256P) >= 0 || u256_cmp(y, kP256P) >= 0) return 0;

  fp_sqr(lhs, y);          /* y^2 */
  fp_sqr(rhs, x);          /* x^2 */
  fp_mul(rhs, rhs, x);     /* x^3 */
  fp_add(t, x, x);         /* 2x */
  fp_add(t, t, x);         /* 3x */
  fp_sub(rhs, rhs, t);     /* x^3 - 3x */
  fp_add(rhs, rhs, kP256B);/* x^3 - 3x + b */

  if (u256_cmp(lhs, rhs) != 0) return 0;
  if (out_x) u256_copy(out_x, x);
  if (out_y) u256_copy(out_y, y);
  return 1;
}

/* 纯 C ECDSA P-256 验签：digest 为 32 字节 SHA-256，sig 为 64 字节 IEEE P1363 (r || s) */
static int p256_ecdsa_verify(const uint8_t pub[65], const uint8_t digest[32], const uint8_t sig[64]) {
  uint32_t     qx[8], qy[8], r[8], s[8], z[8], w[8], u1[8], u2[8];
  uint32_t     zinv[8], zinv2[8], x_aff[8];
  P256JacPoint g_pt, q_pt, gq_pt, acc;
  int          bit;

  if (!p256_parse_pubkey(pub, qx, qy)) return 0;

  u256_from_be(r, sig);
  u256_from_be(s, sig + 32);
  if (u256_is_zero(r) || u256_cmp(r, kP256N) >= 0) return 0;
  if (u256_is_zero(s) || u256_cmp(s, kP256N) >= 0) return 0;

  u256_from_be(z, digest);
  if (u256_cmp(z, kP256N) >= 0) {
    u256_sub_raw(z, z, kP256N);
  }

  fn_inv(w, s);
  fn_mul(u1, z, w);
  fn_mul(u2, r, w);

  u256_copy(g_pt.x, kP256Gx);
  u256_copy(g_pt.y, kP256Gy);
  u256_set_one(g_pt.z);
  g_pt.inf = 0;

  u256_copy(q_pt.x, qx);
  u256_copy(q_pt.y, qy);
  u256_set_one(q_pt.z);
  q_pt.inf = 0;

  /* Shamir 同时标量乘：acc = u1 * G + u2 * Q */
  p256_point_add(&gq_pt, &g_pt, &q_pt);
  acc.inf = 1;
  for (bit = 255; bit >= 0; --bit) {
    int b1 = u256_get_bit(u1, bit);
    int b2 = u256_get_bit(u2, bit);
    if (!acc.inf) {
      p256_point_double(&acc, &acc);
    }
    if (b1 && b2) {
      p256_point_add(&acc, &acc, &gq_pt);
    } else if (b1) {
      p256_point_add(&acc, &acc, &g_pt);
    } else if (b2) {
      p256_point_add(&acc, &acc, &q_pt);
    }
  }

  if (acc.inf || u256_is_zero(acc.z)) return 0;

  fp_inv(zinv, acc.z);
  fp_sqr(zinv2, zinv);
  fp_mul(x_aff, acc.x, zinv2);

  if (u256_cmp(x_aff, kP256N) >= 0) {
    u256_sub_raw(x_aff, x_aff, kP256N);
  }
  return u256_cmp(x_aff, r) == 0 ? 1 : 0;
}

/* ==================== Windows CNG：CSPRNG 与兼容 MD5 ==================== */

static int cng_hash(LPCWSTR alg_id, const uint8_t* data, size_t len, uint8_t* out_digest, DWORD out_cap, DWORD* out_len) {
  BCRYPT_ALG_HANDLE  h_alg = NULL;
  BCRYPT_HASH_HANDLE h_hash = NULL;
  DWORD              hash_len = 0;
  DWORD              cb_res = 0;
  int                ok = 0;

  if (BCryptOpenAlgorithmProvider(&h_alg, alg_id, NULL, 0) == 0 &&
      BCryptGetProperty(h_alg, SDK_WSTR(L"HashDigestLength"), (PUCHAR)&hash_len, sizeof(hash_len), &cb_res, 0) == 0 &&
      hash_len <= out_cap &&
      BCryptCreateHash(h_alg, &h_hash, NULL, 0, NULL, 0, 0) == 0) {
    const uint8_t* ptr = data;
    size_t         rem = len;
    int            fed = 1;
    while (rem > 0) {
      ULONG chunk = rem > (size_t)0x40000000u ? 0x40000000u : (ULONG)rem;
      if (BCryptHashData(h_hash, (PUCHAR)ptr, chunk, 0) != 0) {
        fed = 0;
        break;
      }
      ptr += chunk;
      rem -= chunk;
    }
    if (fed && BCryptFinishHash(h_hash, out_digest, hash_len, 0) == 0) {
      *out_len = hash_len;
      ok = 1;
    }
  }
  if (h_hash) BCryptDestroyHash(h_hash);
  if (h_alg) BCryptCloseAlgorithmProvider(h_alg, 0);
  return ok;
}

static int cng_hash_file(LPCWSTR alg_id, const char* path, char* out_hex, size_t out_hex_cap) {
  wchar_t*           wpath;
  HANDLE             hf = INVALID_HANDLE_VALUE;
  BCRYPT_ALG_HANDLE  h_alg = NULL;
  BCRYPT_HASH_HANDLE h_hash = NULL;
  DWORD              hash_len = 0;
  DWORD              cb_res = 0;
  uint8_t            digest[64];
  uint8_t            buf[32768];
  int                ok = 0;

  if (!path || !path[0] || !out_hex || out_hex_cap == 0) return 0;
  wpath = utf8_to_wide(path);
  if (!wpath) return 0;
  hf = CreateFileW(
      wpath,
      GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
      NULL,
      OPEN_EXISTING,
      FILE_FLAG_SEQUENTIAL_SCAN,
      NULL);
  free(wpath);
  if (hf == INVALID_HANDLE_VALUE) return 0;

  if (BCryptOpenAlgorithmProvider(&h_alg, alg_id, NULL, 0) == 0 &&
      BCryptGetProperty(h_alg, SDK_WSTR(L"HashDigestLength"), (PUCHAR)&hash_len, sizeof(hash_len), &cb_res, 0) == 0 &&
      hash_len <= sizeof(digest) &&
      (size_t)(hash_len * 2 + 1) <= out_hex_cap &&
      BCryptCreateHash(h_alg, &h_hash, NULL, 0, NULL, 0, 0) == 0) {
    int read_ok = 1;
    for (;;) {
      DWORD got = 0;
      if (!ReadFile(hf, buf, (DWORD)sizeof(buf), &got, NULL)) {
        read_ok = 0;
        break;
      }
      if (got == 0) break;
      if (BCryptHashData(h_hash, buf, got, 0) != 0) {
        read_ok = 0;
        break;
      }
    }
    if (read_ok && BCryptFinishHash(h_hash, digest, hash_len, 0) == 0) {
      bytes_to_hex(digest, hash_len, out_hex);
      ok = 1;
    }
  }

  if (h_hash) BCryptDestroyHash(h_hash);
  if (h_alg) BCryptCloseAlgorithmProvider(h_alg, 0);
  CloseHandle(hf);
  return ok;
}

static int is_valid_p256_pub_b64(const char* pub_b64) {
  uint8_t pub[72];
  size_t  pub_len = 0;
  if (!pub_b64 || !pub_b64[0]) return 0;
  if (!b64_decode(pub_b64, pub, sizeof(pub), &pub_len) || pub_len != 65) return 0;
  return p256_parse_pubkey(pub, NULL, NULL);
}

static int random_nonce_hex(char out_hex[25]) {
  uint8_t buf[12];
  if (BCryptGenRandom(NULL, buf, (ULONG)sizeof(buf), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    out_hex[0] = '\0';
    return 0;
  }
  bytes_to_hex(buf, sizeof(buf), out_hex);
  SecureZeroMemory(buf, sizeof(buf));
  return 1;
}

static constexpr uint64_t sdk_fnv64_zero32(void) {
  uint64_t h = 0xCBF29CE484222325ULL;
  for (size_t i = 0; i < 32u; ++i) {
    h *= 1099511628211ULL;
  }
  return h;
}

static __forceinline uint64_t sdk_fnv64_bytes(const uint8_t* p, size_t n, uint64_t seed) {
  const volatile uint8_t* vp = (const volatile uint8_t*)p;
  uint64_t                h  = seed;
  size_t                  i;
  if (!vp) return h;
  for (i = 0; i < n; ++i) {
    h ^= (uint64_t)vp[i];
    h *= 1099511628211ULL;
  }
  return h;
}

static __forceinline uint64_t sdk_fnv64_cstr(const char* s, uint64_t seed) {
  uint64_t h = seed;
  if (!s) return h;
  while (*s) {
    h ^= (uint64_t)(uint8_t)*s++;
    h *= 1099511628211ULL;
  }
  return h;
}

static __forceinline int proof_is_nonzero(const uint8_t p[32]) {
  const volatile uint8_t* vp = (const volatile uint8_t*)p;
  uint64_t                h  = 0xCBF29CE484222325ULL;
  uint32_t                acc = 0u;
  size_t                  i;
  if (!vp) return 0;
  for (i = 0; i < 32u; ++i) {
    uint8_t b = vp[i];
    acc |= (uint32_t)b;
    h ^= (uint64_t)b;
    h *= 1099511628211ULL;
  }
  return (acc != 0u && h != sdk_fnv64_zero32()) ? 1 : 0;
}

static __forceinline uint64_t compute_sig_tag(const char* nonce, const uint8_t proof[32]) {
  uint64_t seed = ::sdk_dyn::sig_seed();
  uint64_t h1   = sdk_fnv64_cstr(nonce, seed);
  uint64_t h2   = sdk_fnv64_bytes(proof, 32u, h1);
  return sdk_obf::splitmix(h2 ^ seed);
}

/**
 * 校验服务端响应头 X-Sig（内置纯 C SHA-256 + ECDSA P-256）+ 响应体原位动态解密耦合：
 * - 调用方在传入前已用随机流种子 body_seed 对 raw_body 原位加掩码；
 * - 本函数在流式计算 SHA-256 并通过纯 C ECDSA P-256 验签后，才原位解开 raw_body 恢复合法 JSON 并派生 32 字节证明；
 * - 若攻击者将本函数入口 patch 为 `mov rax, 1; ret` 或跳过调用，raw_body 仍为密文乱码，下游 JSON 解析必然失效。
 */
static uint64_t verify_signature(
    const char* pub_b64,
    const char* app_id,
    const char* endpoint,
    const char* nonce,
    char*       raw_body,
    size_t      raw_body_len,
    uint64_t    body_seed,
    const char* sig_b64,
    uint8_t     out_proof[32]) {
  static const uint8_t kBar = '|';
  uint8_t              pub[72];
  size_t               pub_len = 0;
  uint8_t              sig[72];
  size_t               sig_len = 0;
  Sha256Ctx            sha;
  uint8_t              digest[32];
  uint8_t              local_proof[32];
  int                  ok = 0;

  if (out_proof) SecureZeroMemory(out_proof, 32);
  SecureZeroMemory(local_proof, sizeof(local_proof));
  if (!pub_b64 || !pub_b64[0] || !sig_b64 || !sig_b64[0] || !app_id || !endpoint || !nonce) return 0ULL;
  if (!b64_decode(pub_b64, pub, sizeof(pub), &pub_len) || pub_len != 65) return 0ULL;
  if (!b64_decode(sig_b64, sig, sizeof(sig), &sig_len) || sig_len != 64) return 0ULL;

  {
    auto pfx = SDK_STR_OBJ("MIXRAUTH-V1|");
    sha256_init(&sha);
    sha256_update(&sha, (const uint8_t*)pfx.c_str(), strlen(pfx.c_str()));
  }
  sha256_update(&sha, (const uint8_t*)app_id, strlen(app_id));
  sha256_update(&sha, &kBar, 1u);
  sha256_update(&sha, (const uint8_t*)endpoint, strlen(endpoint));
  sha256_update(&sha, &kBar, 1u);
  sha256_update(&sha, (const uint8_t*)nonce, strlen(nonce));
  sha256_update(&sha, &kBar, 1u);
  if (raw_body && raw_body_len > 0) {
    uint8_t chunk[256];
    size_t  off = 0u;
    while (off < raw_body_len) {
      size_t n = raw_body_len - off;
      if (n > sizeof(chunk)) n = sizeof(chunk);
      for (size_t j = 0u; j < n; ++j) {
        uint8_t ks = (uint8_t)(sdk_obf::splitmix(body_seed + (uint64_t)(off + j)) & 0xFFu);
        chunk[j]   = (uint8_t)raw_body[off + j] ^ ks;
      }
      sha256_update(&sha, chunk, n);
      off += n;
    }
    SecureZeroMemory(chunk, sizeof(chunk));
  }
  sha256_final(&sha, digest);

  ok = p256_ecdsa_verify(pub, digest, sig);
  if (ok) {
    /* 仅在真实通过 ECDSA P-256 椭圆曲线验签后，原位解开 raw_body 供上游解析 */
    if (raw_body && raw_body_len > 0) {
      for (size_t i = 0u; i < raw_body_len; ++i) {
        uint8_t ks  = (uint8_t)(sdk_obf::splitmix(body_seed + (uint64_t)i) & 0xFFu);
        raw_body[i] = (char)((uint8_t)raw_body[i] ^ ks);
      }
    }
    Sha256Ctx ps;
    sha256_init(&ps);
    sha256_update(&ps, digest, 32);
    sha256_update(&ps, sig, 64);
    sha256_update(&ps, pub, 65);
    sha256_update(&ps, (const uint8_t*)nonce, strlen(nonce));
    sha256_final(&ps, local_proof);
    SecureZeroMemory(&ps, sizeof(ps));
    if (out_proof) memcpy(out_proof, local_proof, 32);
    uint64_t tag = compute_sig_tag(nonce, local_proof);
    SecureZeroMemory(local_proof, sizeof(local_proof));
    SecureZeroMemory(digest, sizeof(digest));
    SecureZeroMemory(sig, sizeof(sig));
    SecureZeroMemory(pub, sizeof(pub));
    return tag;
  }
  SecureZeroMemory(local_proof, sizeof(local_proof));
  SecureZeroMemory(digest, sizeof(digest));
  SecureZeroMemory(sig, sizeof(sig));
  SecureZeroMemory(pub, sizeof(pub));
  return 0ULL;
}

/* ==================== WinHTTP（兼容 IPv4 / IPv6、可中断异步心跳与流式下载） ==================== */

typedef struct ParsedUrl {
  int           https;
  wchar_t       host[256];
  INTERNET_PORT port;
  wchar_t*      path;
} ParsedUrl;

static void parsed_url_free(ParsedUrl* u) {
  if (u) {
    free(u->path);
    u->path = NULL;
  }
}

static int parse_url(const char* url, ParsedUrl* out) {
  wchar_t*       wurl;
  size_t         path_cap;
  URL_COMPONENTS uc;
  if (!url || !url[0] || !out) return 0;
  memset(out, 0, sizeof(*out));
  wurl = utf8_to_wide(url);
  if (!wurl) return 0;

  path_cap = wcslen(wurl) + 16;
  if (path_cap < 256) path_cap = 256;
  if (path_cap > 32768) {
    free(wurl);
    return 0;
  }
  out->path = (wchar_t*)calloc(path_cap, sizeof(wchar_t));
  if (!out->path) {
    free(wurl);
    return 0;
  }

  memset(&uc, 0, sizeof(uc));
  uc.dwStructSize = sizeof(uc);
  uc.lpszHostName = out->host;
  uc.dwHostNameLength = (DWORD)(sizeof(out->host) / sizeof(out->host[0]));
  uc.lpszUrlPath = out->path;
  uc.dwUrlPathLength = (DWORD)path_cap;

  if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) {
    free(wurl);
    parsed_url_free(out);
    return 0;
  }
  free(wurl);
  if ((uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) || !out->host[0]) {
    parsed_url_free(out);
    return 0;
  }
  out->https = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? 1 : 0;
  out->port = uc.nPort;
  if (out->path[0] == L'\0') {
    out->path[0] = L'/';
    out->path[1] = L'\0';
  }
  return 1;
}

static int join_url(const char* base, const char* path, char* out, size_t out_cap) {
  size_t blen;
  size_t plen;
  if (!base || !path || !out || out_cap == 0) return 0;
  blen = strlen(base);
  while (blen > 0 && base[blen - 1] == '/') blen--;
  if (path[0] == '/') path++;
  plen = strlen(path);
  if (blen + 1 + plen + 1 > out_cap) return 0;
  memcpy(out, base, blen);
  out[blen] = '/';
  memcpy(out + blen + 1, path, plen + 1);
  return 1;
}

static int resolve_download_url(const char* base, const char* raw_url, char* out, size_t out_cap) {
  if (!raw_url || !raw_url[0] || !out || out_cap == 0) return 0;
  if (_strnicmp(raw_url, "http://", 7) == 0 || _strnicmp(raw_url, "https://", 8) == 0) {
    if (strlen(raw_url) + 1 > out_cap) return 0;
    copy_str(out, out_cap, raw_url);
    return 1;
  }
  return join_url(base, raw_url, out, out_cap);
}

static void query_http_header_utf8(HINTERNET h_req, LPCWSTR name, char* out, size_t out_cap) {
  DWORD    sz = 0;
  wchar_t* wbuf;
  char*    u8;
  out[0] = '\0';
  WinHttpQueryHeaders(h_req, WINHTTP_QUERY_CUSTOM, name, WINHTTP_NO_OUTPUT_BUFFER, &sz, WINHTTP_NO_HEADER_INDEX);
  if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || sz == 0) return;
  wbuf = (wchar_t*)calloc(sz / sizeof(wchar_t) + 2, sizeof(wchar_t));
  if (!wbuf) return;
  if (WinHttpQueryHeaders(h_req, WINHTTP_QUERY_CUSTOM, name, wbuf, &sz, WINHTTP_NO_HEADER_INDEX)) {
    u8 = wide_to_utf8(wbuf);
    if (u8) {
      copy_str(out, out_cap, u8);
      free(u8);
    }
  }
  free(wbuf);
}

/** 签名 JSON 接口单次响应体大小上限（4 MB），防止异常/劫持响应打爆内存 */
#define MIXRAUTH_MAX_JSON_RESP_BYTES (4u * 1024u * 1024u)
/** 内存下载默认大小硬上限（128 MB），防止 OOM */
#define MIXRAUTH_MAX_MEM_DOWNLOAD_BYTES (128LL * 1024LL * 1024LL)

static wchar_t* build_json_headers_wide(
    const char* app_id,
    const char* nonce,
    const char* token,
    char        out_err[256]) {
  DynBuf   hdr_u8;
  wchar_t* hdr_w;
  db_init(&hdr_u8);
  if (!db_append_str(&hdr_u8, SDK_STR("Content-Type: application/json\r\nX-App-Id: ")) ||
      !db_append_str(&hdr_u8, app_id) ||
      !db_append_str(&hdr_u8, SDK_STR("\r\nX-Nonce: ")) ||
      !db_append_str(&hdr_u8, nonce) ||
      !db_append_str(&hdr_u8, "\r\n")) {
    db_free_secure(&hdr_u8);
    copy_str(out_err, 256, "内存不足");
    return NULL;
  }
  if (token && token[0]) {
    if (!db_append_str(&hdr_u8, SDK_STR("Authorization: Bearer ")) ||
        !db_append_str(&hdr_u8, token) ||
        !db_append_str(&hdr_u8, "\r\n")) {
      db_free_secure(&hdr_u8);
      copy_str(out_err, 256, "内存不足");
      return NULL;
    }
  }
  hdr_w = utf8_to_wide(hdr_u8.data);
  db_free_secure(&hdr_u8);
  if (!hdr_w) {
    copy_str(out_err, 256, "编码请求头失败");
    return NULL;
  }
  return hdr_w;
}

static void free_wide_secure(wchar_t* w) {
  if (w) {
    size_t n = wcslen(w);
    if (n > 0) SecureZeroMemory(w, n * sizeof(wchar_t));
    free(w);
  }
}

static int http_post_json(
    HINTERNET   h_sess,
    const char* url,
    const char* body,
    size_t      body_len,
    const char* app_id,
    const char* nonce,
    const char* token,
    int         timeout_ms,
    int*        out_status,
    DynBuf*     out_body,
    char        out_sig[160],
    char        out_err[256]) {
  ParsedUrl u;
  HINTERNET h_conn = NULL;
  HINTERNET h_req = NULL;
  wchar_t*  hdr_w = NULL;
  DWORD     flags;
  DWORD     redir_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
  DWORD     status = 0;
  DWORD     st_sz = sizeof(status);
  int       ok = 0;

  memset(&u, 0, sizeof(u));
  *out_status = 0;
  out_sig[0] = '\0';
  out_err[0] = '\0';

  if (!h_sess) {
    copy_str(out_err, 256, "网络会话不可用");
    return 0;
  }
  if (body_len > (size_t)0x7FFFFFFFu) {
    copy_str(out_err, 256, "请求体过大");
    return 0;
  }
  if (!is_valid_header_val(app_id) || !is_valid_header_val(nonce) || (token && !is_valid_header_val(token))) {
    copy_str(out_err, 256, "请求头包含非法控制字符");
    return 0;
  }
  if (!parse_url(url, &u)) {
    copy_str(out_err, 256, "无效的服务端地址");
    return 0;
  }

  h_conn = WinHttpConnect(h_sess, u.host, u.port, 0);
  if (!h_conn) {
    copy_str(out_err, 256, "连接服务端失败");
    goto cleanup;
  }

  flags = u.https ? WINHTTP_FLAG_SECURE : 0;
  h_req = WinHttpOpenRequest(h_conn, SDK_WSTR(L"POST"), u.path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
  if (!h_req) {
    copy_str(out_err, 256, "创建网络请求失败");
    goto cleanup;
  }
  WinHttpSetTimeouts(h_req, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
  /* 严禁自动跟随 3xx 重定向，防止把 Authorization Token 泄露到第三方域名（fail-closed） */
  if (!WinHttpSetOption(h_req, WINHTTP_OPTION_REDIRECT_POLICY, &redir_policy, sizeof(redir_policy))) {
    copy_str(out_err, 256, "配置安全重定向策略失败");
    goto cleanup;
  }

  hdr_w = build_json_headers_wide(app_id, nonce, token, out_err);
  if (!hdr_w) goto cleanup;

  if (!WinHttpSendRequest(
          h_req,
          hdr_w,
          (DWORD)-1,
          body_len > 0 ? (LPVOID)body : WINHTTP_NO_REQUEST_DATA,
          (DWORD)body_len,
          (DWORD)body_len,
          0) ||
      !WinHttpReceiveResponse(h_req, NULL)) {
    snprintf(out_err, 256, "网络请求失败 (%lu)", (unsigned long)GetLastError());
    goto cleanup;
  }

  if (WinHttpQueryHeaders(h_req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_sz, WINHTTP_NO_HEADER_INDEX)) {
    *out_status = (int)status;
  }
  query_http_header_utf8(h_req, SDK_WSTR(L"X-Sig"), out_sig, 160);

  for (;;) {
    DWORD avail = 0;
    DWORD to_read;
    DWORD got = 0;
    if (!WinHttpQueryDataAvailable(h_req, &avail)) {
      copy_str(out_err, 256, "读取响应失败");
      goto cleanup;
    }
    if (avail == 0) break;
    to_read = avail > 65536u ? 65536u : avail;
    if (out_body->len >= MIXRAUTH_MAX_JSON_RESP_BYTES ||
        to_read > MIXRAUTH_MAX_JSON_RESP_BYTES - out_body->len) {
      copy_str(out_err, 256, "响应体超过大小上限");
      goto cleanup;
    }
    if (!db_reserve(out_body, to_read)) {
      copy_str(out_err, 256, "响应体内存不足");
      goto cleanup;
    }
    if (!WinHttpReadData(h_req, out_body->data + out_body->len, to_read, &got)) {
      copy_str(out_err, 256, "读取响应体失败");
      goto cleanup;
    }
    if (got == 0) break;
    out_body->len += got;
    out_body->data[out_body->len] = '\0';
  }
  ok = 1;

cleanup:
  free_wide_secure(hdr_w);
  if (h_req) WinHttpCloseHandle(h_req);
  if (h_conn) WinHttpCloseHandle(h_conn);
  parsed_url_free(&u);
  return ok;
}

typedef struct AsyncReqCtx {
  HANDLE step_event;
  HANDLE closing_event;
  DWORD  last_status;
  DWORD  req_err;
  DWORD  bytes_avail;
  DWORD  bytes_read;
  int    has_err;
} AsyncReqCtx;

static void CALLBACK winhttp_async_cb(
    HINTERNET h_inet,
    DWORD_PTR dw_ctx,
    DWORD     status,
    LPVOID    info,
    DWORD     info_len) {
  AsyncReqCtx* c = (AsyncReqCtx*)dw_ctx;
  (void)h_inet;
  if (!c) return;
  switch (status) {
    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
      c->last_status = status;
      SetEvent(c->step_event);
      break;
    case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE:
      c->bytes_avail = (info && info_len >= sizeof(DWORD)) ? *(const DWORD*)info : 0;
      c->last_status = status;
      SetEvent(c->step_event);
      break;
    case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
      c->bytes_read = info_len;
      c->last_status = status;
      SetEvent(c->step_event);
      break;
    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
      c->req_err = (info && info_len >= sizeof(WINHTTP_ASYNC_RESULT))
                       ? ((const WINHTTP_ASYNC_RESULT*)info)->dwError
                       : ERROR_WINHTTP_OPERATION_CANCELLED;
      c->has_err = 1;
      c->last_status = status;
      SetEvent(c->step_event);
      break;
    case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
      SetEvent(c->closing_event);
      break;
    default:
      break;
  }
}

static int async_wait_step(
    AsyncReqCtx* actx,
    HANDLE       cancel_event,
    DWORD        wait_ms,
    DWORD        expected_status,
    char         out_err[256]) {
  HANDLE hs[2];
  DWORD  n = 1;
  DWORD  w;
  hs[0] = actx->step_event;
  if (cancel_event) {
    hs[1] = cancel_event;
    n = 2;
  }
  w = WaitForMultipleObjects(n, hs, FALSE, wait_ms);
  if (cancel_event && w == WAIT_OBJECT_0 + 1) {
    copy_str(out_err, 256, "请求已取消");
    return 0;
  }
  if (w != WAIT_OBJECT_0) {
    copy_str(out_err, 256, "网络请求超时");
    return 0;
  }
  if (actx->has_err) {
    snprintf(out_err, 256, "网络请求失败 (error %lu)", (unsigned long)actx->req_err);
    return 0;
  }
  if (actx->last_status != expected_status) {
    copy_str(out_err, 256, "网络状态异常");
    return 0;
  }
  return 1;
}

/** 可即时取消的异步 WinHTTP POST（用于后台心跳线程，避免断网时阻塞 stop/logout/cleanup） */
static int http_post_json_async(
    HINTERNET   h_async_sess,
    const char* url,
    const char* body,
    size_t      body_len,
    const char* app_id,
    const char* nonce,
    const char* token,
    int         timeout_ms,
    HANDLE      cancel_event,
    int*        out_status,
    DynBuf*     out_body,
    char        out_sig[160],
    char        out_err[256]) {
  ParsedUrl   u;
  HINTERNET   h_conn = NULL;
  HINTERNET   h_req = NULL;
  wchar_t*    hdr_w = NULL;
  DWORD       flags;
  DWORD       redir_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
  DWORD       status = 0;
  DWORD       st_sz = sizeof(status);
  DWORD_PTR   ctx_ptr;
  DWORD       wait_ms = (timeout_ms > 0) ? ((DWORD)timeout_ms + 3000u) : 18000u;
  AsyncReqCtx actx;
  int         cb_installed = 0;
  int         ok = 0;

  memset(&u, 0, sizeof(u));
  memset(&actx, 0, sizeof(actx));
  *out_status = 0;
  out_sig[0] = '\0';
  out_err[0] = '\0';

  if (cancel_event && WaitForSingleObject(cancel_event, 0) == WAIT_OBJECT_0) {
    copy_str(out_err, 256, "请求已取消");
    return 0;
  }
  if (!h_async_sess) {
    copy_str(out_err, 256, "异步网络会话不可用");
    return 0;
  }
  if (body_len > (size_t)0x7FFFFFFFu) {
    copy_str(out_err, 256, "请求体过大");
    return 0;
  }
  if (!is_valid_header_val(app_id) || !is_valid_header_val(nonce) || (token && !is_valid_header_val(token))) {
    copy_str(out_err, 256, "请求头包含非法控制字符");
    return 0;
  }
  if (!parse_url(url, &u)) {
    copy_str(out_err, 256, "无效的服务端地址");
    return 0;
  }

  actx.step_event = CreateEventW(NULL, TRUE, FALSE, NULL);
  actx.closing_event = CreateEventW(NULL, TRUE, FALSE, NULL);
  if (!actx.step_event || !actx.closing_event) {
    copy_str(out_err, 256, "创建同步事件失败");
    goto cleanup;
  }

  h_conn = WinHttpConnect(h_async_sess, u.host, u.port, 0);
  if (!h_conn) {
    copy_str(out_err, 256, "连接服务端失败");
    goto cleanup;
  }

  flags = u.https ? WINHTTP_FLAG_SECURE : 0;
  h_req = WinHttpOpenRequest(h_conn, SDK_WSTR(L"POST"), u.path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
  if (!h_req) {
    copy_str(out_err, 256, "创建网络请求失败");
    goto cleanup;
  }
  WinHttpSetTimeouts(h_req, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
  if (!WinHttpSetOption(h_req, WINHTTP_OPTION_REDIRECT_POLICY, &redir_policy, sizeof(redir_policy))) {
    copy_str(out_err, 256, "配置安全重定向策略失败");
    goto cleanup;
  }

  ctx_ptr = (DWORD_PTR)&actx;
  if (!WinHttpSetOption(h_req, WINHTTP_OPTION_CONTEXT_VALUE, &ctx_ptr, sizeof(ctx_ptr)) ||
      WinHttpSetStatusCallback(
          h_req,
          winhttp_async_cb,
          WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES,
          0) == WINHTTP_INVALID_STATUS_CALLBACK) {
    copy_str(out_err, 256, "注册异步回调失败");
    goto cleanup;
  }
  cb_installed = 1;

  hdr_w = build_json_headers_wide(app_id, nonce, token, out_err);
  if (!hdr_w) goto cleanup;

  ResetEvent(actx.step_event);
  actx.has_err = 0;
  actx.last_status = 0;
  if (!WinHttpSendRequest(
          h_req,
          hdr_w,
          (DWORD)-1,
          body_len > 0 ? (LPVOID)body : WINHTTP_NO_REQUEST_DATA,
          (DWORD)body_len,
          (DWORD)body_len,
          (DWORD_PTR)&actx)) {
    snprintf(out_err, 256, "发送请求失败 (error %lu)", (unsigned long)GetLastError());
    goto cleanup;
  }
  if (!async_wait_step(&actx, cancel_event, wait_ms, WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE, out_err)) {
    goto cleanup;
  }

  ResetEvent(actx.step_event);
  actx.has_err = 0;
  actx.last_status = 0;
  if (!WinHttpReceiveResponse(h_req, NULL)) {
    snprintf(out_err, 256, "接收响应失败 (%lu)", (unsigned long)GetLastError());
    goto cleanup;
  }
  if (!async_wait_step(&actx, cancel_event, wait_ms, WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE, out_err)) {
    goto cleanup;
  }

  if (WinHttpQueryHeaders(h_req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_sz, WINHTTP_NO_HEADER_INDEX)) {
    *out_status = (int)status;
  }
  query_http_header_utf8(h_req, SDK_WSTR(L"X-Sig"), out_sig, 160);

  for (;;) {
    DWORD avail;
    DWORD to_read;
    DWORD got;

    ResetEvent(actx.step_event);
    actx.has_err = 0;
    actx.last_status = 0;
    actx.bytes_avail = 0;
    if (!WinHttpQueryDataAvailable(h_req, NULL)) {
      copy_str(out_err, 256, "读取响应失败");
      goto cleanup;
    }
    if (!async_wait_step(&actx, cancel_event, wait_ms, WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE, out_err)) {
      goto cleanup;
    }
    avail = actx.bytes_avail;
    if (avail == 0) break;

    to_read = avail > 65536u ? 65536u : avail;
    if (out_body->len >= MIXRAUTH_MAX_JSON_RESP_BYTES ||
        to_read > MIXRAUTH_MAX_JSON_RESP_BYTES - out_body->len) {
      copy_str(out_err, 256, "响应体超过大小上限");
      goto cleanup;
    }
    if (!db_reserve(out_body, to_read)) {
      copy_str(out_err, 256, "响应体内存不足");
      goto cleanup;
    }

    ResetEvent(actx.step_event);
    actx.has_err = 0;
    actx.last_status = 0;
    actx.bytes_read = 0;
    if (!WinHttpReadData(h_req, out_body->data + out_body->len, to_read, NULL)) {
      copy_str(out_err, 256, "读取响应体失败");
      goto cleanup;
    }
    if (!async_wait_step(&actx, cancel_event, wait_ms, WINHTTP_CALLBACK_STATUS_READ_COMPLETE, out_err)) {
      goto cleanup;
    }
    got = actx.bytes_read;
    if (got == 0) break;
    out_body->len += got;
    out_body->data[out_body->len] = '\0';
  }
  ok = 1;

cleanup:
  if (h_req) {
    WinHttpCloseHandle(h_req);
    h_req = NULL;
    if (cb_installed && actx.closing_event) {
      /* 必须等待 HANDLE_CLOSING 完成，确保回调不再访问栈上的 actx 与缓冲区 */
      WaitForSingleObject(actx.closing_event, INFINITE);
    }
  }
  if (h_conn) WinHttpCloseHandle(h_conn);
  if (actx.step_event) CloseHandle(actx.step_event);
  if (actx.closing_event) CloseHandle(actx.closing_event);
  free_wide_secure(hdr_w);
  parsed_url_free(&u);
  return ok;
}

typedef int (*ChunkSink)(const uint8_t* data, size_t len, void* sink_ctx);

static int http_download_stream(
    HINTERNET            h_sess,
    const char*          url,
    int                  timeout_ms,
    int64_t              max_bytes,
    int                  allow_redirect,
    ChunkSink            sink,
    void*                sink_ctx,
    MixrProgressCallback on_progress,
    void*                userdata,
    char                 out_md5[65],
    char                 out_sha256[65],
    char                 out_err[256]) {
  ParsedUrl u;
  HINTERNET h_conn = NULL;
  HINTERNET h_req = NULL;
  DWORD     flags;
  DWORD     redir_policy = allow_redirect ? WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP
                                          : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
  DWORD     status = 0;
  DWORD     st_sz = sizeof(status);
  wchar_t   cl_buf[64];
  DWORD     cl_sz = sizeof(cl_buf);
  int64_t   total = -1;
  int64_t   downloaded = 0;
  uint8_t   buf[32768];
  int       recv_timeout;
  int       ok = 0;

  memset(&u, 0, sizeof(u));
  out_md5[0] = '\0';
  out_sha256[0] = '\0';
  out_err[0] = '\0';

  if (!h_sess) {
    copy_str(out_err, 256, "网络会话不可用");
    return 0;
  }
  if (!parse_url(url, &u)) {
    copy_str(out_err, 256, "无效的下载地址");
    return 0;
  }

  h_conn = WinHttpConnect(h_sess, u.host, u.port, 0);
  if (!h_conn) {
    copy_str(out_err, 256, "连接下载服务器失败");
    goto cleanup;
  }

  flags = u.https ? WINHTTP_FLAG_SECURE : 0;
  h_req = WinHttpOpenRequest(h_conn, SDK_WSTR(L"GET"), u.path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
  if (!h_req) {
    copy_str(out_err, 256, "创建下载请求失败");
    goto cleanup;
  }
  recv_timeout = (timeout_ms > INT_MAX / 4) ? INT_MAX : (timeout_ms * 4);
  WinHttpSetTimeouts(h_req, timeout_ms, timeout_ms, timeout_ms, recv_timeout);
  if (!WinHttpSetOption(h_req, WINHTTP_OPTION_REDIRECT_POLICY, &redir_policy, sizeof(redir_policy))) {
    copy_str(out_err, 256, "配置安全重定向策略失败");
    goto cleanup;
  }

  if (!WinHttpSendRequest(h_req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
      !WinHttpReceiveResponse(h_req, NULL)) {
    snprintf(out_err, 256, "下载请求失败 (error %lu)", (unsigned long)GetLastError());
    goto cleanup;
  }

  WinHttpQueryHeaders(h_req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_sz, WINHTTP_NO_HEADER_INDEX);
  if (status < 200 || status >= 300) {
    snprintf(out_err, 256, "下载失败 (%lu)", (unsigned long)status);
    goto cleanup;
  }

  cl_buf[0] = L'\0';
  if (WinHttpQueryHeaders(h_req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl_buf, &cl_sz, WINHTTP_NO_HEADER_INDEX) &&
      cl_buf[0] != L'\0') {
    wchar_t* cl_end = NULL;
    int64_t  parsed_cl;
    errno = 0;
    parsed_cl = _wcstoi64(cl_buf, &cl_end, 10);
    if (errno == ERANGE) {
      if (max_bytes >= 0) {
        copy_str(out_err, 256, "下载内容超出大小上限");
        goto cleanup;
      }
    } else if (cl_end && *cl_end == L'\0' && parsed_cl >= 0) {
      total = parsed_cl;
    }
  }
  if (max_bytes >= 0 && total > max_bytes) {
    copy_str(out_err, 256, "下载内容超出大小上限");
    goto cleanup;
  }
  query_http_header_utf8(h_req, SDK_WSTR(L"X-Content-MD5"), out_md5, 65);
  query_http_header_utf8(h_req, SDK_WSTR(L"X-Content-SHA256"), out_sha256, 65);

  for (;;) {
    DWORD avail = 0;
    DWORD to_read;
    DWORD got = 0;
    if (!WinHttpQueryDataAvailable(h_req, &avail)) {
      copy_str(out_err, 256, "下载流中断");
      goto cleanup;
    }
    if (avail == 0) break;
    to_read = avail < (DWORD)sizeof(buf) ? avail : (DWORD)sizeof(buf);
    if (!WinHttpReadData(h_req, buf, to_read, &got)) {
      copy_str(out_err, 256, "读取下载数据失败");
      goto cleanup;
    }
    if (got == 0) break;
    if (max_bytes >= 0 && (downloaded > max_bytes || (int64_t)got > max_bytes - downloaded)) {
      copy_str(out_err, 256, "下载内容超出大小上限");
      goto cleanup;
    }
    if (!sink(buf, got, sink_ctx)) {
      copy_str(out_err, 256, "写入目标失败");
      goto cleanup;
    }
    downloaded += (int64_t)got;
    if (on_progress) on_progress(downloaded, total, userdata);
  }
  if (total >= 0 && downloaded != total) {
    copy_str(out_err, 256, "下载数据不完整（连接提前中断）");
    goto cleanup;
  }
  ok = 1;

cleanup:
  if (h_req) WinHttpCloseHandle(h_req);
  if (h_conn) WinHttpCloseHandle(h_conn);
  parsed_url_free(&u);
  return ok;
}

/* ==================== JSON -> 结构体解析 ==================== */

static void parse_update_info(const JsonVal* j, MixrUpdateInfo* u) {
  memset(u, 0, sizeof(*u));
  if (!j || j->type != JSON_OBJECT) return;
  copy_str(u->latest_version, sizeof(u->latest_version), json_str(json_get(j, SDK_STR("latest_version")), ""));
  copy_str(u->min_version, sizeof(u->min_version), json_str(json_get(j, SDK_STR("min_version")), ""));
  u->force_update = json_bool(json_get(j, SDK_STR("force_update")), 0);
  copy_str(u->update_url, sizeof(u->update_url), json_str(json_get(j, SDK_STR("update_url")), ""));
  copy_str(u->update_notes, sizeof(u->update_notes), json_str(json_get(j, SDK_STR("update_notes")), ""));
  copy_str(u->update_md5, sizeof(u->update_md5), json_str(json_get(j, SDK_STR("update_md5")), ""));
  u->has_update = json_bool(json_get(j, SDK_STR("has_update")), 0);
}

static int parse_announcements(const JsonVal* arr, MixrAnnouncement* out_list, int max_count) {
  size_t i;
  int    n = 0;
  if (!arr || arr->type != JSON_ARRAY || !out_list || max_count <= 0) return 0;
  for (i = 0; i < arr->arr_len && n < max_count; ++i) {
    const JsonVal*    it = arr->arr[i];
    MixrAnnouncement* a = &out_list[n++];
    memset(a, 0, sizeof(*a));
    a->id = json_i64(json_get(it, SDK_STR("id")), 0);
    copy_str(a->title, sizeof(a->title), json_str(json_get(it, SDK_STR("title")), ""));
    copy_str(a->content, sizeof(a->content), json_str(json_get(it, SDK_STR("content")), ""));
    copy_str(a->type, sizeof(a->type), json_str(json_get(it, SDK_STR("type")), SDK_STR("info")));
  }
  return n;
}

static void parse_app_info(const JsonVal* d, MixrAppInfo* info) {
  memset(info, 0, sizeof(*info));
  copy_str(info->brand_name, sizeof(info->brand_name), json_str(json_get(d, SDK_STR("brand_name")), ""));
  copy_str(info->app_id, sizeof(info->app_id), json_str(json_get(d, SDK_STR("app_id")), ""));
  copy_str(info->app_name, sizeof(info->app_name), json_str(json_get(d, SDK_STR("app_name")), ""));
  copy_str(info->status, sizeof(info->status), json_str(json_get(d, SDK_STR("status")), SDK_STR("enabled")));
  copy_str(info->maintenance_msg, sizeof(info->maintenance_msg), json_str(json_get(d, SDK_STR("maintenance_msg")), ""));
  info->frozen = json_bool(json_get(d, SDK_STR("frozen")), 0);
  info->heartbeat_interval = (int)json_i64(json_get(d, SDK_STR("heartbeat_interval")), 30);
  info->allow_multi_login = json_bool(json_get(d, SDK_STR("allow_multi_login")), 0);
  info->max_unbinds = (int)json_i64(json_get(d, SDK_STR("max_unbinds")), -1);
  info->unbind_deduct_hours = json_dbl(json_get(d, SDK_STR("unbind_deduct_hours")), 0.0);
  info->trial_enabled = json_bool(json_get(d, SDK_STR("trial_enabled")), 0);
  info->trial_seconds = json_i64(json_get(d, SDK_STR("trial_seconds")), 0);
  copy_str(info->integrity_mode, sizeof(info->integrity_mode), json_str(json_get(d, SDK_STR("integrity_mode")), SDK_STR("off")));
  parse_update_info(json_get(d, SDK_STR("update")), &info->update);
  info->announcement_count = parse_announcements(json_get(d, SDK_STR("announcements")), info->announcements, MIXRAUTH_MAX_ANNOUNCEMENTS);
  info->server_time = json_i64(json_get(d, SDK_STR("server_time")), 0);
}

static void parse_session_info(const JsonVal* d, MixrSession* s) {
  const JsonVal* pts;
  memset(s, 0, sizeof(*s));
  copy_str(s->token, sizeof(s->token), json_str(json_get(d, SDK_STR("token")), ""));
  copy_str(s->card_key, sizeof(s->card_key), json_str(json_get(d, SDK_STR("card_key")), ""));
  copy_str(s->card_type, sizeof(s->card_type), json_str(json_get(d, SDK_STR("card_type")), ""));
  s->is_trial = json_bool(json_get(d, SDK_STR("is_trial")), 0);
  s->expire_at = json_is_null(json_get(d, SDK_STR("expire_at"))) ? 0 : json_i64(json_get(d, SDK_STR("expire_at")), 0);
  s->remaining_seconds = json_is_null(json_get(d, SDK_STR("remaining_seconds"))) ? -1 : json_i64(json_get(d, SDK_STR("remaining_seconds")), -1);
  pts = json_get(d, SDK_STR("points"));
  if (!json_is_null(pts)) {
    s->has_points = 1;
    s->points = json_i64(pts, 0);
    s->points_total = json_i64(json_get(d, SDK_STR("points_total")), 0);
  }
  s->heartbeat_interval = (int)json_i64(json_get(d, SDK_STR("heartbeat_interval")), 30);
  s->vars_version = json_i64(json_get(d, SDK_STR("vars_version")), 0);
  parse_update_info(json_get(d, SDK_STR("update")), &s->update);
  s->server_time = json_i64(json_get(d, SDK_STR("server_time")), 0);
}

/* ==================== 全局分散加密状态库 + 运行期代码指纹耦合（无硬编码魔数、无单点校验函数） ==================== */

typedef struct VarItem {
  uint64_t mask;
  uint8_t* enc_key;
  size_t   key_len;
  uint8_t* enc_val;
  size_t   val_len;
} VarItem;

typedef struct HttpSessionRef {
  HINTERNET handle;
  LONG      refs;
} HttpSessionRef;

typedef struct HeartbeatCtx HeartbeatCtx;
typedef struct RequestCfg   RequestCfg;

static int post_signed_with_cfg_ex(
    const RequestCfg* rcfg,
    const char*       endpoint,
    const char*       req_body,
    const char*       auth_token,
    HANDLE            cancel_event,
    JsonVal**         out_data,
    uint8_t           out_sig_proof[32]);
static int post_signed_gen_ex(
    const char* endpoint,
    const char* req_body,
    int         with_auth,
    int         auto_invalidate,
    HANDLE      cancel_event,
    JsonVal**   out_data,
    uint64_t*   out_gen,
    uint8_t     out_sig_proof[32]);
static int heartbeat_once_internal(MixrSession* out_session, HANDLE cancel_event, int* out_stale);
static unsigned __stdcall heartbeat_thread_proc(void* arg);

typedef struct SdkCoreVault {
  uint64_t    init_tag;          /* 动态运行期标签 = H(rt_init_seed, app_id, sign_pub, timeout_ms) */
  uint64_t    login_tag;         /* 动态运行期标签 = H(rt_login_seed, token, auth_proof, init_tag) */
  char        server_url[512];
  char        app_id[65];
  char        sign_pub[160];
  char        version[33];
  char        hwid[129];
  char        self_hash[65];
  int         timeout_ms;
  int         app_hb_interval;
  MixrSession session;
  uint8_t     auth_proof[32];    /* SHA-256(sig_proof || token || sign_pub) */
  uint64_t    session_gen;
  uint64_t    last_hb_ok_ms;     /* KUSER_SHARED_DATA.InterruptTime (ms) */
  int64_t     last_hb_rem_sec;
} SdkCoreVault;

typedef struct SdkState {
  CRITICAL_SECTION mu;
  uint64_t*        vault_key_b;  /* 拆分密钥份额 B（独立堆分配） */
  uint64_t         vault_mac;
  uint64_t         vault_fp_salt; /* 每次提交随机轮换的代码指纹盐（防运行时 dump 静态哈希值硬编码） */
  uint8_t*         vault_enc;    /* 独立堆密文区，不落连续 .bss 全局段 */
  uint64_t*        app_key_b;
  uint64_t         app_mac;
  uint64_t         app_fp_salt;
  uint8_t*         app_enc;

  VarItem*         vars;
  int              var_count;

  /* 复用的 HTTP 会话句柄（同步 + 异步各一，引用计数保护，支持 Keep-Alive 与 TLS 复用） */
  HttpSessionRef*  http_sess;
  HttpSessionRef*  http_async_sess;

  /* 后台心跳线程控制 */
  CRITICAL_SECTION hb_mu;
  HeartbeatCtx*    hb_ctx;
} SdkState;

struct HeartbeatCtx {
  SdkState*             st;
  HANDLE                stop_event;
  HANDLE                thread_handle;
  DWORD                 tid;
  LONG64                epoch;
  MixrInvalidCallback   on_invalid;
  MixrHeartbeatCallback on_beat;
  void*                 userdata;
  int                   interval_override;
  int                   detached;
};

static INIT_ONCE      g_once          = INIT_ONCE_STATIC_INIT;
static SdkState       g_st;
/* 密钥份额 A、运行期随机标签种子与代码段边界分散存放，不与密文区相邻 */
static uint64_t       g_vault_key_a   = 0ULL;
static uint64_t       g_app_key_a     = 0ULL;
static uint64_t       g_rt_init_seed  = 0ULL;
static uint64_t       g_rt_login_seed = 0ULL;
static const uint8_t* g_sdk_text_lo   = NULL;
static const uint8_t* g_sdk_text_hi   = NULL;

/* 无锁心跳线程活性与加密启动证明追踪（防 Hook CreateThread、挂起或 patch 入口提前返回） */
static volatile LONG64 g_hb_epoch      = 0;
static volatile LONG   g_hb_expected   = 0;
static volatile LONG   g_hb_entered    = 0;
static volatile LONG   g_hb_exited     = 0;
static volatile LONG   g_hb_in_http    = 0;
static volatile LONG64 g_hb_start_ms   = 0;
static volatile LONG64 g_hb_pulse_ms   = 0;
static volatile LONG64 g_hb_boot_proof = 0;
static volatile LONG64 g_hb_expect_prf = 0;

static void sdk_discover_text_bounds(void) {
  HMODULE mod = NULL;
  if (!GetModuleHandleExW(
          GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
          (LPCWSTR)&sdk_discover_text_bounds,
          &mod) ||
      !mod) {
    return;
  }
  const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)mod;
  if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x100000) return;
  const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)((const uint8_t*)mod + (size_t)dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) return;
  const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
  WORD i;
  for (i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
    if ((sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0u &&
        (sec[i].Characteristics & IMAGE_SCN_MEM_WRITE) == 0u) {
      DWORD vsize = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
      if (vsize > 0u) {
        g_sdk_text_lo = (const uint8_t*)mod + sec[i].VirtualAddress;
        g_sdk_text_hi = g_sdk_text_lo + (size_t)vsize;
        return;
      }
    }
  }
}

static __forceinline uint64_t sdk_hash_fn_slice_one(const uint8_t* p, uint64_t seed) {
  if (!g_sdk_text_lo || !g_sdk_text_hi || p < g_sdk_text_lo || p >= g_sdk_text_hi) return seed;
  /* 若命中增量链接跳转桩，跟踪至同段函数本体 */
  if (p + 5 <= g_sdk_text_hi && p[0] == 0xE9u) {
    int32_t rel = 0;
    memcpy(&rel, p + 1, sizeof(rel));
    const uint8_t* dst = p + 5 + (intptr_t)rel;
    if (dst >= g_sdk_text_lo && dst < g_sdk_text_hi) p = dst;
  }
  size_t   avail = (size_t)(g_sdk_text_hi - p);
  size_t   take  = avail > 4096u ? 4096u : avail;
  uint64_t h     = sdk_obf::splitmix(seed ^ 0xCBF29CE484222325ULL);
  for (size_t i = 0; i < take; ++i) {
    h ^= (uint64_t)p[i];
    h *= 1099511628211ULL;
  }
  return sdk_obf::splitmix(h ^ seed);
}

/**
 * 去中心化多态可交换加盐代码指纹（消除单一 13 函数完整性检查器）：
 * - 每个调用点实例化独立 SiteId，按与质数 13 互素的步长 kStep 与偏移 kOff 以不同顺序遍历 13 个函数；
 * - 以异或可交换聚合保证所有站点得出数学一致的指纹值，同时引入站点专属运行期不透明零噪声阻止 COMDAT 合并。
 */
template <uint32_t SiteId>
static __forceinline uint64_t sdk_code_fp_site(uint64_t fp_salt) {
#ifdef _DEBUG
  return sdk_obf::splitmix(fp_salt ^ 0x6C62272E07BB0142ULL);
#else
  if (!g_sdk_text_lo || g_sdk_text_hi <= g_sdk_text_lo) return sdk_obf::splitmix(fp_salt ^ 0x6C62272E07BB0142ULL);
  const uint8_t* fns[13] = {
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&verify_signature)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&post_signed_with_cfg_ex)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&post_signed_gen_ex)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&mixrauth_init)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&mixrauth_is_logged_in)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&mixrauth_get_session)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&mixrauth_login)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&mixrauth_trial)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&mixrauth_query)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&mixrauth_unbind)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&mixrauth_call)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&heartbeat_once_internal)),
      reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(&heartbeat_thread_proc)),
  };
  static const uint64_t kFnTags[13] = {
      0x1A2B3C4D5E6F7081ULL, 0x2B3C4D5E6F708192ULL, 0x3C4D5E6F708192A3ULL, 0x4D5E6F708192A3B4ULL,
      0x5E6F708192A3B4C5ULL, 0x6F708192A3B4C5D6ULL, 0x708192A3B4C5D6E7ULL, 0x8192A3B4C5D6E7F8ULL,
      0x92A3B4C5D6E7F809ULL, 0xA3B4C5D6E7F8091AULL, 0xB4C5D6E7F8091A2BULL, 0xC5D6E7F8091A2B3CULL,
      0xD6E7F8091A2B3C4DULL,
  };
  constexpr size_t kStep = (static_cast<size_t>(SiteId) % 12u) + 1u; /* 1..12 均与质数 13 互素，构成完备置换 */
  constexpr size_t kOff  = static_cast<size_t>(SiteId >> 4) % 13u;
  /* 运行期恒 0 的 KUSER_SHARED_DATA 站点差异噪声，阻止链接器将不同 SiteId 折叠成单一函数 */
  const uint32_t nt_maj = *reinterpret_cast<const volatile uint32_t*>(static_cast<uintptr_t>(0x7FFE026Cu));
  const uint64_t znoise = (nt_maj == 0u) ? (static_cast<uint64_t>(SiteId) * 0x9E3779B97F4A7C15ULL) : 0ULL;

  uint64_t acc = znoise;
  for (size_t k = 0; k < 13u; ++k) {
    const size_t idx = (k * kStep + kOff) % 13u;
    acc ^= sdk_hash_fn_slice_one(fns[idx], fp_salt ^ kFnTags[idx]);
  }
  uint64_t h = sdk_obf::splitmix(acc ^ fp_salt ^ 0xCBF29CE484222325ULL);
  return h != 0ULL ? h : 0x6C62272E07BB0142ULL;
#endif
}

static __forceinline uint64_t compute_init_tag(const SdkCoreVault* v) {
  uint64_t seed = g_rt_init_seed ^ (uint64_t)::sdk_dyn::sig_seed();
  uint64_t h1   = sdk_fnv64_cstr(v->app_id, seed);
  uint64_t h2   = sdk_fnv64_cstr(v->sign_pub, h1);
  return sdk_obf::splitmix(h2 ^ (uint64_t)(uint32_t)v->timeout_ms ^ 0x4E8D219A5C73B601ULL);
}

static __forceinline uint64_t compute_login_tag(const SdkCoreVault* v) {
  uint64_t seed = g_rt_login_seed ^ (uint64_t)::sdk_dyn::sig_seed();
  uint64_t h1   = sdk_fnv64_cstr(v->session.token, seed);
  uint64_t h2   = sdk_fnv64_bytes(v->auth_proof, 32u, h1);
  return sdk_obf::splitmix(h2 ^ compute_init_tag(v) ^ 0x8F2B47C1D639A50EULL);
}

static __forceinline int vault_is_initialized(const SdkCoreVault* v) {
  return (v && v->app_id[0] && v->sign_pub[0] && v->init_tag != 0ULL && v->init_tag == compute_init_tag(v)) ? 1 : 0;
}

static uint64_t vault_gen_key(uint64_t prev_key) {
  uint64_t r = 0ULL;
  if (BCryptGenRandom(NULL, (PUCHAR)&r, (ULONG)sizeof(r), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    r = 0xD1B54A32D192ED03ULL;
  }
  uint64_t k = sdk_obf::splitmix(r ^ prev_key ^ sdk_mono_ms() ^ (uint64_t)__rdtsc() ^ (uintptr_t)&r);
  return k != 0ULL ? k : 0xA5A5F0F09E3779B9ULL;
}

static void vault_xor_stream(const uint8_t* src, uint8_t* dst, size_t len, uint64_t seed) {
  size_t   i = 0;
  uint64_t ctr = 0;
  while (i < len) {
    uint64_t ks = sdk_obf::splitmix(seed ^ (ctr * 0x9E3779B97F4A7C15ULL));
    size_t   b;
    for (b = 0; b < 8 && i < len; ++b, ++i) {
      dst[i] = (uint8_t)(src[i] ^ (uint8_t)((ks >> (b * 8u)) & 0xFFu));
    }
    ctr++;
  }
}

static uint64_t vault_compute_mac(const uint8_t* enc, size_t len, uint64_t key, uint64_t salt) {
  uint64_t h = sdk_obf::splitmix(key ^ salt ^ 0xCBF29CE484222325ULL);
  size_t   i;
  for (i = 0; i < len; ++i) {
    h ^= (uint64_t)enc[i];
    h *= 1099511628211ULL;
  }
  return sdk_obf::splitmix(h ^ (uint64_t)len ^ key);
}

static void state_clear_vars_locked(SdkState* st) {
  int i;
  for (i = 0; i < st->var_count; ++i) {
    if (st->vars[i].enc_key) {
      SecureZeroMemory(st->vars[i].enc_key, st->vars[i].key_len + 1u);
      free(st->vars[i].enc_key);
    }
    if (st->vars[i].enc_val) {
      SecureZeroMemory(st->vars[i].enc_val, st->vars[i].val_len + 1u);
      free(st->vars[i].enc_val);
    }
    st->vars[i].mask = 0ULL;
  }
  free(st->vars);
  st->vars = NULL;
  st->var_count = 0;
}

static void vault_init_empty_plain(SdkCoreVault* v) {
  SecureZeroMemory(v, sizeof(*v));
  v->timeout_ms = 15000;
  v->app_hb_interval = 30;
  v->session.heartbeat_interval = 30;
  v->last_hb_rem_sec = -1;
}

static void vault_commit_locked(SdkState* st, const SdkCoreVault* plain) {
  if (!st->vault_enc || !st->vault_key_b) return;
  uint64_t fp_salt = vault_gen_key(st->vault_fp_salt ^ plain->session_gen);
  uint64_t code_fp = sdk_code_fp_site<0x101u>(fp_salt);
  uint64_t salt    = (uint64_t)(uintptr_t)st->vault_enc ^ 0x51A7E1C0D2E3F4A5ULL;
  uint64_t share_a = vault_gen_key(g_vault_key_a ^ fp_salt);
  uint64_t share_b = vault_gen_key((*st->vault_key_b) ^ share_a);
  uint64_t eff_key = share_a ^ share_b ^ code_fp;
  if (eff_key == 0ULL) {
    share_b ^= 0x1ULL;
    eff_key = share_a ^ share_b ^ code_fp;
  }
  st->vault_fp_salt = fp_salt;
  g_vault_key_a     = share_a;
  *st->vault_key_b  = share_b;
  vault_xor_stream(
      (const uint8_t*)plain,
      st->vault_enc,
      sizeof(SdkCoreVault),
      eff_key ^ salt ^ sdk_obf::splitmix(0ULL));
  st->vault_mac = vault_compute_mac(st->vault_enc, sizeof(SdkCoreVault), eff_key, salt);
}

static void app_commit_locked(SdkState* st, const MixrAppInfo* info) {
  if (!st->app_enc || !st->app_key_b) return;
  uint64_t fp_salt = vault_gen_key(st->app_fp_salt ^ st->vault_fp_salt);
  uint64_t code_fp = sdk_code_fp_site<0x107u>(fp_salt);
  uint64_t salt    = (uint64_t)(uintptr_t)st->app_enc ^ 0xA991AF007C5B3D19ULL;
  uint64_t share_a = vault_gen_key(g_app_key_a ^ fp_salt);
  uint64_t share_b = vault_gen_key((*st->app_key_b) ^ share_a);
  uint64_t eff_key = share_a ^ share_b ^ code_fp;
  if (eff_key == 0ULL) {
    share_b ^= 0x1ULL;
    eff_key = share_a ^ share_b ^ code_fp;
  }
  st->app_fp_salt = fp_salt;
  g_app_key_a     = share_a;
  *st->app_key_b  = share_b;
  vault_xor_stream(
      (const uint8_t*)info,
      st->app_enc,
      sizeof(MixrAppInfo),
      eff_key ^ salt ^ sdk_obf::splitmix(0ULL));
  st->app_mac = vault_compute_mac(st->app_enc, sizeof(MixrAppInfo), eff_key, salt);
}

static __declspec(noinline) void vault_wipe_on_tamper_locked(SdkState* st, SdkCoreVault* out_plain) {
  MixrAppInfo* empty_app = (MixrAppInfo*)calloc(1, sizeof(MixrAppInfo));
  if (st->vault_enc) SecureZeroMemory(st->vault_enc, sizeof(SdkCoreVault));
  if (st->app_enc) SecureZeroMemory(st->app_enc, sizeof(MixrAppInfo));
  state_clear_vars_locked(st);
  vault_init_empty_plain(out_plain);
  vault_commit_locked(st, out_plain);
  if (empty_app) {
    app_commit_locked(st, empty_app);
    free(empty_app);
  }
}

/** 纯无分支心跳线程活性故障位计算（0 条 jnz/jz/ja 特征链；若 StartAddress 被 patch 为 ret 或线程被挂起，返回 ~0ULL） */
static __forceinline uint64_t sdk_hb_fault_mask_branchless(void) {
  const uint64_t exp_flag   = (uint64_t)(uint32_t)InterlockedCompareExchange(&g_hb_expected, 0, 0);
  const uint64_t en_mask    = 0ULL - ((exp_flag | (0ULL - exp_flag)) >> 63);
  const uint64_t now_ms     = sdk_mono_ms();
  const uint64_t start_ms   = (uint64_t)InterlockedCompareExchange64(&g_hb_start_ms, 0, 0);
  const uint64_t pulse_ms   = (uint64_t)InterlockedCompareExchange64(&g_hb_pulse_ms, 0, 0);
  const uint64_t boot_prf   = (uint64_t)InterlockedCompareExchange64(&g_hb_boot_proof, 0, 0);
  const uint64_t exp_prf    = (uint64_t)InterlockedCompareExchange64(&g_hb_expect_prf, 0, 0);
  const uint64_t exited     = (uint64_t)(uint32_t)InterlockedCompareExchange(&g_hb_exited, 0, 0);
  const uint64_t entered    = (uint64_t)(uint32_t)InterlockedCompareExchange(&g_hb_entered, 0, 0);
  const uint64_t in_http    = (uint64_t)(uint32_t)InterlockedCompareExchange(&g_hb_in_http, 0, 0);

  const uint64_t f_exit     = (exited | (0ULL - exited)) >> 63;
  const uint64_t dt_start   = now_ms - start_ms;
  const uint64_t past_boot  = ((2500ULL - dt_start) >> 63) & (1ULL - (dt_start >> 63)) &
                              ((start_ms | (0ULL - start_ms)) >> 63);
  const uint64_t prf_diff   = boot_prf ^ exp_prf;
  const uint64_t bad_prf    = ((prf_diff | (0ULL - prf_diff)) >> 63) |
                              (1ULL - ((entered | (0ULL - entered)) >> 63)) |
                              (1ULL - ((boot_prf | (0ULL - boot_prf)) >> 63));
  const uint64_t f_boot     = past_boot & bad_prf;

  const uint64_t not_http   = 1ULL - ((in_http | (0ULL - in_http)) >> 63);
  const uint64_t dt_pulse   = now_ms - pulse_ms;
  const uint64_t pulse_over = ((12000ULL - dt_pulse) >> 63) & (1ULL - (dt_pulse >> 63)) &
                              ((pulse_ms | (0ULL - pulse_ms)) >> 63);
  const uint64_t f_pulse    = not_http & pulse_over;

  const uint64_t any_bad    = (f_exit | f_boot | f_pulse) & 1ULL;
  return (0ULL - any_bad) & en_mask;
}

/** 模板化多态强制内联 + 无分支 MAC 反馈解密 + 心跳活性密钥耦合：每个调用点独立展开，杀心跳即令 Vault 解密为乱码 */
template <uint32_t SiteId>
static __forceinline int vault_open_site(SdkState* st, SdkCoreVault* out_plain) {
  if (!st->vault_enc || !st->vault_key_b) {
    vault_init_empty_plain(out_plain);
    return 0;
  }
  uint64_t code_fp  = sdk_code_fp_site<SiteId>(st->vault_fp_salt);
  uint64_t hb_fault = sdk_hb_fault_mask_branchless();
  uint64_t eff_key  = g_vault_key_a ^ (*st->vault_key_b) ^ code_fp ^
                      (hb_fault & sdk_obf::splitmix((uint64_t)SiteId ^ 0x51A9F327C4D8E1B3ULL));
  uint64_t salt     = (uint64_t)(uintptr_t)st->vault_enc ^ 0x51A7E1C0D2E3F4A5ULL;
  uint64_t expect   = vault_compute_mac(st->vault_enc, sizeof(SdkCoreVault), eff_key, salt);
  uint64_t diff     = expect ^ st->vault_mac;
  vault_xor_stream(
      st->vault_enc,
      (uint8_t*)out_plain,
      sizeof(SdkCoreVault),
      eff_key ^ salt ^ sdk_obf::splitmix(diff));
  if (diff != 0ULL || eff_key == 0ULL) {
    vault_wipe_on_tamper_locked(st, out_plain);
    return 0;
  }
  return 1;
}

#define vault_open_locked(st_ptr, out_ptr) vault_open_site<(static_cast<uint32_t>(__LINE__) ^ 0x5A3Cu)>((st_ptr), (out_ptr))

static __forceinline int app_open_locked(SdkState* st, MixrAppInfo* out_info) {
  if (!st->app_enc || !st->app_key_b) {
    SecureZeroMemory(out_info, sizeof(*out_info));
    return 0;
  }
  uint64_t code_fp = sdk_code_fp_site<0x113u>(st->app_fp_salt);
  uint64_t eff_key = g_app_key_a ^ (*st->app_key_b) ^ code_fp;
  uint64_t salt    = (uint64_t)(uintptr_t)st->app_enc ^ 0xA991AF007C5B3D19ULL;
  uint64_t expect  = vault_compute_mac(st->app_enc, sizeof(MixrAppInfo), eff_key, salt);
  uint64_t diff    = expect ^ st->app_mac;
  vault_xor_stream(
      st->app_enc,
      (uint8_t*)out_info,
      sizeof(MixrAppInfo),
      eff_key ^ salt ^ sdk_obf::splitmix(diff));
  if (diff != 0ULL || eff_key == 0ULL) {
    SecureZeroMemory(out_info, sizeof(*out_info));
    return 0;
  }
  return 1;
}

static int derive_session_proof(
    const uint8_t sig_proof[32],
    const char*   token,
    const char*   sign_pub,
    uint8_t       out_auth_proof[32]) {
  static const uint8_t kSep = '|';
  Sha256Ctx            sha;
  if (!out_auth_proof) return 0;
  SecureZeroMemory(out_auth_proof, 32);
  if (!proof_is_nonzero(sig_proof) || !token || !token[0] || !sign_pub || !sign_pub[0]) return 0;
  sha256_init(&sha);
  sha256_update(&sha, sig_proof, 32);
  sha256_update(&sha, &kSep, 1u);
  sha256_update(&sha, (const uint8_t*)token, strlen(token));
  sha256_update(&sha, &kSep, 1u);
  sha256_update(&sha, (const uint8_t*)sign_pub, strlen(sign_pub));
  sha256_final(&sha, out_auth_proof);
  SecureZeroMemory(&sha, sizeof(sha));
  return proof_is_nonzero(out_auth_proof);
}

static __forceinline int vault_has_valid_proof(const SdkCoreVault* v) {
  return (vault_is_initialized(v) &&
          v->session.token[0] != '\0' &&
          proof_is_nonzero(v->auth_proof) &&
          v->login_tag != 0ULL &&
          v->login_tag == compute_login_tag(v))
             ? 1
             : 0;
}

static BOOL CALLBACK init_state_once(PINIT_ONCE once, PVOID param, PVOID* ctx) {
  SdkCoreVault empty_v;
  MixrAppInfo* empty_app;
  (void)once;
  (void)param;
  (void)ctx;
  (void)::sdk_dyn::apis();
  sdk_discover_text_bounds();
  memset(&g_st, 0, sizeof(g_st));
  InitializeCriticalSection(&g_st.mu);
  InitializeCriticalSection(&g_st.hb_mu);
  g_rt_init_seed  = vault_gen_key(0x2F4A8C1E9B3D6075ULL) ^ (uint64_t)::sdk_dyn::sig_seed();
  g_rt_login_seed = vault_gen_key(0x9C5E1A73B82D4F61ULL) ^ (uint64_t)::sdk_dyn::sig_seed();
  g_st.vault_enc   = (uint8_t*)calloc(1, sizeof(SdkCoreVault));
  g_st.vault_key_b = (uint64_t*)calloc(1, sizeof(uint64_t));
  g_st.app_enc     = (uint8_t*)calloc(1, sizeof(MixrAppInfo));
  g_st.app_key_b   = (uint64_t*)calloc(1, sizeof(uint64_t));
  vault_init_empty_plain(&empty_v);
  vault_commit_locked(&g_st, &empty_v);
  SecureZeroMemory(&empty_v, sizeof(empty_v));
  empty_app = (MixrAppInfo*)calloc(1, sizeof(MixrAppInfo));
  if (empty_app) {
    app_commit_locked(&g_st, empty_app);
    free(empty_app);
  }
  return TRUE;
}

static SdkState* state_get(void) {
  InitOnceExecuteOnce(&g_once, init_state_once, NULL, NULL);
  return &g_st;
}

static HttpSessionRef* http_session_acquire_ex(SdkState* st, int async_mode) {
  HttpSessionRef*  ref = NULL;
  HttpSessionRef** slot;
  EnterCriticalSection(&st->mu);
  slot = async_mode ? &st->http_async_sess : &st->http_sess;
  if (!(*slot)) {
    HINTERNET h = WinHttpOpen(
        SDK_WSTR(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64)"),
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        async_mode ? WINHTTP_FLAG_ASYNC : 0);
    if (h) {
      DWORD tls_protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
      int   tls_ok = 1;
      if (!WinHttpSetOption(h, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls_protos, sizeof(tls_protos))) {
        tls_protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        if (!WinHttpSetOption(h, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls_protos, sizeof(tls_protos))) {
          tls_ok = 0; /* fail-closed：拒绝退回不安全的 TLS 1.0/SSLv3 */
        }
      }
      if (tls_ok) {
        HttpSessionRef* created = (HttpSessionRef*)calloc(1, sizeof(HttpSessionRef));
        if (created) {
          created->handle = h;
          created->refs = 1; /* 全局状态持有 1 个引用 */
          *slot = created;
        } else {
          WinHttpCloseHandle(h);
        }
      } else {
        WinHttpCloseHandle(h);
      }
    }
  }
  if (*slot) {
    InterlockedIncrement(&(*slot)->refs);
    ref = *slot;
  }
  LeaveCriticalSection(&st->mu);
  return ref;
}

static HttpSessionRef* http_session_acquire(SdkState* st) {
  return http_session_acquire_ex(st, 0);
}

static void http_session_release(HttpSessionRef* ref) {
  if (!ref) return;
  if (InterlockedDecrement(&ref->refs) == 0) {
    if (ref->handle) WinHttpCloseHandle(ref->handle);
    free(ref);
  }
}

static void state_set_vars_locked(SdkState* st, const JsonVal* vars_obj) {
  size_t i;
  if (!vars_obj || vars_obj->type != JSON_OBJECT) return;
  state_clear_vars_locked(st);
  if (vars_obj->obj_len == 0) return;
  st->vars = (VarItem*)calloc(vars_obj->obj_len, sizeof(VarItem));
  if (!st->vars) return;
  for (i = 0; i < vars_obj->obj_len; ++i) {
    const char* ks = vars_obj->obj[i].key ? vars_obj->obj[i].key : "";
    const char* vs = json_str(vars_obj->obj[i].val, "");
    size_t      kl = strlen(ks);
    size_t      vl = strlen(vs);
    uint8_t*    ek = (uint8_t*)malloc(kl + 1u);
    uint8_t*    ev = (uint8_t*)malloc(vl + 1u);
    uint64_t    mk;
    if (!ek || !ev) {
      free(ek);
      free(ev);
      continue;
    }
    mk = vault_gen_key(g_vault_key_a ^ (uint64_t)i);
    vault_xor_stream((const uint8_t*)ks, ek, kl + 1u, mk ^ 0x3A17C5E9ULL);
    vault_xor_stream((const uint8_t*)vs, ev, vl + 1u, mk ^ 0x9B42F108ULL);
    st->vars[st->var_count].mask = mk;
    st->vars[st->var_count].enc_key = ek;
    st->vars[st->var_count].key_len = kl;
    st->vars[st->var_count].enc_val = ev;
    st->vars[st->var_count].val_len = vl;
    st->var_count++;
  }
}

static uint64_t calc_offline_grace_ms(int heartbeat_interval) {
  int      iv = heartbeat_interval > 0 ? heartbeat_interval : 30;
  uint64_t grace_ms = (uint64_t)iv * 4000ULL;
  if (grace_ms < 180000ULL) grace_ms = 180000ULL;
  if (grace_ms > 600000ULL) grace_ms = 600000ULL;
  return grace_ms;
}

static void state_invalidate_vault_locked(SdkState* st, SdkCoreVault* v) {
  int iv = v->app_hb_interval > 0 ? v->app_hb_interval : 30;
  v->login_tag = 0ULL;
  v->session_gen++;
  v->last_hb_ok_ms = 0ULL;
  v->last_hb_rem_sec = -1;
  SecureZeroMemory(&v->session, sizeof(v->session));
  SecureZeroMemory(v->auth_proof, sizeof(v->auth_proof));
  v->session.heartbeat_interval = iv;
  state_clear_vars_locked(st);
  vault_commit_locked(st, v);
}

/** 强制内联 + 全无分支时间与心跳活性折叠校验（彻底消灭固定 jnz/jz/jnz/jz/ja 5 跳特征模式） */
static __forceinline int state_check_session_fresh_locked(SdkState* st, SdkCoreVault* v) {
  if (!vault_has_valid_proof(v)) return 0;

  const uint64_t now_ms     = sdk_mono_ms();
  const uint64_t hb_fault   = sdk_hb_fault_mask_branchless();
  const uint64_t has_last   = (v->last_hb_ok_ms | (0ULL - v->last_hb_ok_ms)) >> 63;
  const uint64_t raw_dt     = now_ms - v->last_hb_ok_ms;
  const uint64_t non_neg    = 1ULL - (raw_dt >> 63);
  const uint64_t elapsed_ms = raw_dt & (0ULL - non_neg);
  const uint64_t grace_ms   = calc_offline_grace_ms(v->session.heartbeat_interval);
  /* elapsed_ms >= grace_ms 等价于 (grace_ms - 1 - elapsed_ms) 最高位为 1（grace_ms >= 180000 > 0） */
  const uint64_t over_grace = has_last & (((grace_ms - 1ULL) - elapsed_ms) >> 63);

  const uint64_t has_rem    = 1ULL - ((uint64_t)v->last_hb_rem_sec >> 63); /* >= 0 时最高位为 0 */
  const uint64_t rem_sec_u  = (uint64_t)(v->last_hb_rem_sec >= 0 ? v->last_hb_rem_sec : 0);
  const uint64_t rem_ms     = rem_sec_u * 1000ULL + 5000ULL;
  const uint64_t over_rem   = has_last & has_rem & (((rem_ms - 1ULL) - elapsed_ms) >> 63);

  const uint64_t bad_all    = (hb_fault & 1ULL) | over_grace | over_rem;
  if (bad_all != 0ULL) {
    state_invalidate_vault_locked(st, v);
    return 0;
  }
  return 1;
}

/** 服务端明确会话失效码与签名/Nonce 篡改码（位掩码无明文 switch 跳转表） */
static int is_session_invalidating_code(int code) {
  if (code == MIXRAUTH_ERR_SIGNATURE || code == MIXRAUTH_ERR_NONCE) return 1;
  if (code < 1001 || code > 1030) return 0;
  static const uint32_t kInvalidMask =
      (1u << (MIXRAUTH_CARD_NOT_FOUND  - 1001)) |
      (1u << (MIXRAUTH_CARD_BANNED     - 1001)) |
      (1u << (MIXRAUTH_CARD_EXPIRED    - 1001)) |
      (1u << (MIXRAUTH_HWID_MISMATCH   - 1001)) |
      (1u << (MIXRAUTH_APP_DISABLED    - 1001)) |
      (1u << (MIXRAUTH_APP_MAINTENANCE - 1001)) |
      (1u << (MIXRAUTH_SESSION_INVALID - 1001)) |
      (1u << (MIXRAUTH_KICKED          - 1001)) |
      (1u << (MIXRAUTH_NOT_LOGGED_IN   - 1001)) |
      (1u << (MIXRAUTH_BLACKLISTED     - 1001)) |
      (1u << (MIXRAUTH_TRIAL_ENDED     - 1001)) |
      (1u << (MIXRAUTH_FROZEN          - 1001));
  return ((kInvalidMask >> (unsigned)(code - 1001)) & 1u) != 0u ? 1 : 0;
}

typedef struct RequestCfg {
  char server_url[512];
  char app_id[65];
  char sign_pub[160];
  int  timeout_ms;
} RequestCfg;

/** 核心签名请求：发 JSON + X-App-Id + X-Nonce，先处理 429/5xx 瞬时状态，再强制验签 X-Sig 并派生签名证明后解析 JSON */
static int post_signed_with_cfg_ex(
    const RequestCfg* rcfg,
    const char*       endpoint,
    const char*       req_body,
    const char*       auth_token,
    HANDLE            cancel_event,
    JsonVal**         out_data,
    uint8_t           out_sig_proof[32]) {
  SdkState*       st = state_get();
  HttpSessionRef* sess_ref = NULL;
  char            full_url[1024];
  char            nonce[25];
  int             http_status = 0;
  DynBuf          resp_body;
  char            x_sig[160];
  char            net_err[256];
  uint8_t         sig_proof[32];
  JsonVal*        parsed = NULL;
  int             http_ok;
  uint64_t        sig_res;
  int             code;
  const char*     msg;

  if (out_data) *out_data = NULL;
  if (out_sig_proof) SecureZeroMemory(out_sig_proof, 32);
  SecureZeroMemory(sig_proof, sizeof(sig_proof));
  if (!rcfg || !rcfg->server_url[0] || !rcfg->app_id[0]) {
    return set_last(MIXRAUTH_BAD_REQUEST, "客户端尚未完成初始化");
  }
  if (!rcfg->sign_pub[0]) {
    return set_last(MIXRAUTH_ERR_SIGNATURE, SDK_STR("请求验证失败，请稍后重试"));
  }
  if (!join_url(rcfg->server_url, endpoint, full_url, sizeof(full_url))) {
    return set_last(MIXRAUTH_BAD_REQUEST, "服务端地址过长");
  }

  sess_ref = http_session_acquire_ex(st, cancel_event != NULL ? 1 : 0);
  if (!sess_ref) {
    return set_last(MIXRAUTH_ERR_NETWORK, "初始化网络会话失败");
  }

  if (!random_nonce_hex(nonce)) {
    http_session_release(sess_ref);
    return set_last(MIXRAUTH_ERR_NETWORK, "系统加密随机数生成器不可用");
  }
  db_init(&resp_body);
  if (cancel_event) {
    http_ok = http_post_json_async(
        sess_ref->handle,
        full_url,
        req_body ? req_body : "{}",
        req_body ? strlen(req_body) : 2,
        rcfg->app_id,
        nonce,
        auth_token,
        rcfg->timeout_ms > 0 ? rcfg->timeout_ms : 15000,
        cancel_event,
        &http_status,
        &resp_body,
        x_sig,
        net_err);
  } else {
    http_ok = http_post_json(
        sess_ref->handle,
        full_url,
        req_body ? req_body : "{}",
        req_body ? strlen(req_body) : 2,
        rcfg->app_id,
        nonce,
        auth_token,
        rcfg->timeout_ms > 0 ? rcfg->timeout_ms : 15000,
        &http_status,
        &resp_body,
        x_sig,
        net_err);
  }
  http_session_release(sess_ref);
  if (!http_ok) {
    db_free_secure(&resp_body);
    return set_last(MIXRAUTH_ERR_NETWORK, net_err);
  }

  /* 先识别未签名的网关/限流瞬时响应（429 / 5xx），避免把限流或网关重启误判为篡改而销毁正常会话 */
  if (!x_sig[0]) {
    if (http_status == 429) {
      db_free_secure(&resp_body);
      return set_last(MIXRAUTH_RATE_LIMIT, "请求过于频繁，请稍后重试 (429)");
    }
    if (http_status >= 500) {
      char err_msg[96];
      db_free_secure(&resp_body);
      snprintf(err_msg, sizeof(err_msg), "服务端暂时不可用 (%d)", http_status);
      return set_last(MIXRAUTH_ERR_NETWORK, err_msg);
    }
  }

  /* 先对响应体原位加运行期流掩码，再交由 verify_signature 验签通过后原位解开（防入口 patch return 1 与 NOP 绕过） */
  {
    uint64_t body_seed = sdk_obf::splitmix(
                             (uint64_t)(unsigned char)nonce[0] ^ sdk_mono_ms() ^ (uint64_t)(uintptr_t)&sig_res ^
                             0x9E3779B97F4A7C15ULL) |
                         1ULL;
    if (resp_body.data && resp_body.len > 0u) {
      for (size_t pi = 0u; pi < resp_body.len; ++pi) {
        uint8_t ks         = (uint8_t)(sdk_obf::splitmix(body_seed + (uint64_t)pi) & 0xFFu);
        resp_body.data[pi] = (char)((uint8_t)resp_body.data[pi] ^ ks);
      }
    }
    sig_res = verify_signature(
        rcfg->sign_pub,
        rcfg->app_id,
        endpoint,
        nonce,
        resp_body.data,
        resp_body.len,
        body_seed,
        x_sig,
        sig_proof);
    uint64_t tag_diff  = sig_res ^ compute_sig_tag(nonce, sig_proof);
    uint64_t zero_flag = (sig_res == 0ULL || !proof_is_nonzero(sig_proof)) ? 1ULL : 0ULL;
    uint64_t bad_sig   = tag_diff | zero_flag;
    if (resp_body.data && resp_body.len > 0u) {
      uint64_t nz_m     = 0ULL - ((bad_sig | (0ULL - bad_sig)) >> 63);
      uint8_t  poison_b = (uint8_t)(((sdk_obf::splitmix(bad_sig) & 0x7Fu) | 0x81u) & (uint8_t)nz_m);
      for (size_t pi = 0u; pi < resp_body.len; ++pi) {
        resp_body.data[pi] = (char)((uint8_t)resp_body.data[pi] ^ poison_b);
      }
    }
    if (bad_sig != 0ULL) {
      SecureZeroMemory(sig_proof, sizeof(sig_proof));
      db_free_secure(&resp_body);
      return set_last(MIXRAUTH_ERR_SIGNATURE, SDK_STR("请求验证失败，请稍后重试"));
    }
  }

  parsed = json_parse(resp_body.data ? resp_body.data : "", resp_body.len);
  db_free_secure(&resp_body);
  if (!parsed || parsed->type != JSON_OBJECT) {
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(parsed);
    return set_last(MIXRAUTH_ERR_JSON, SDK_STR("请求验证失败，请稍后重试"));
  }

  /* 校验服务端回显 Nonce 与时间戳完整性（统一错误文案，不向攻击者暴露逐层进度 Oracle） */
  if (strcmp(json_str(json_get(parsed, SDK_STR("nonce")), ""), nonce) != 0) {
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(parsed);
    return set_last(MIXRAUTH_ERR_NONCE, SDK_STR("请求验证失败，请稍后重试"));
  }
  if (json_i64(json_get(parsed, SDK_STR("ts")), 0) <= 0) {
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(parsed);
    return set_last(MIXRAUTH_ERR_JSON, SDK_STR("请求验证失败，请稍后重试"));
  }

  code = (int)json_i64(json_get(parsed, SDK_STR("code")), MIXRAUTH_ERR_JSON);
  msg = json_str(json_get(parsed, SDK_STR("msg")), "");
  set_last(code, msg);

  if (code == MIXRAUTH_OK) {
    if (out_sig_proof) memcpy(out_sig_proof, sig_proof, 32);
    if (out_data) {
      auto   k_data = SDK_STR_OBJ("data");
      size_t i;
      for (i = 0; i < parsed->obj_len; ++i) {
        if (strcmp(parsed->obj[i].key, k_data.c_str()) == 0) {
          *out_data = parsed->obj[i].val;
          parsed->obj[i].val = NULL;
          break;
        }
      }
    }
  }
  SecureZeroMemory(sig_proof, sizeof(sig_proof));
  json_free(parsed);
  return code;
}

static int post_signed_with_cfg(
    const RequestCfg* rcfg,
    const char*       endpoint,
    const char*       req_body,
    const char*       auth_token,
    JsonVal**         out_data,
    uint8_t           out_sig_proof[32]) {
  return post_signed_with_cfg_ex(rcfg, endpoint, req_body, auth_token, NULL, out_data, out_sig_proof);
}

static int post_signed_gen_ex(
    const char* endpoint,
    const char* req_body,
    int         with_auth,
    int         auto_invalidate,
    HANDLE      cancel_event,
    JsonVal**   out_data,
    uint64_t*   out_gen,
    uint8_t     out_sig_proof[32]) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  RequestCfg   rcfg;
  char         token[128];
  uint64_t     local_gen = 0;
  int          rc;

  if (out_data) *out_data = NULL;
  if (out_gen) *out_gen = 0;
  if (out_sig_proof) SecureZeroMemory(out_sig_proof, 32);
  memset(&rcfg, 0, sizeof(rcfg));
  token[0] = '\0';

  EnterCriticalSection(&st->mu);
  if (!vault_open_locked(st, &v) ||
      !vault_is_initialized(&v) ||
      !v.server_url[0] || !v.app_id[0] || !v.sign_pub[0]) {
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
    return set_last(MIXRAUTH_BAD_REQUEST, "客户端尚未完成初始化");
  }
  copy_str(rcfg.server_url, sizeof(rcfg.server_url), v.server_url);
  copy_str(rcfg.app_id, sizeof(rcfg.app_id), v.app_id);
  copy_str(rcfg.sign_pub, sizeof(rcfg.sign_pub), v.sign_pub);
  rcfg.timeout_ms = v.timeout_ms > 0 ? v.timeout_ms : 15000;
  local_gen = v.session_gen;
  if (out_gen) *out_gen = local_gen;
  if (with_auth) {
    int ok = auto_invalidate ? state_check_session_fresh_locked(st, &v) : vault_has_valid_proof(&v);
    if (!ok) {
      SecureZeroMemory(&v, sizeof(v));
      LeaveCriticalSection(&st->mu);
      return set_last(MIXRAUTH_NOT_LOGGED_IN, "请先登录");
    }
    copy_str(token, sizeof(token), v.session.token);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  rc = post_signed_with_cfg_ex(&rcfg, endpoint, req_body, with_auth ? token : NULL, cancel_event, out_data, out_sig_proof);
  SecureZeroMemory(token, sizeof(token));
  SecureZeroMemory(&rcfg, sizeof(rcfg));

  if (with_auth && auto_invalidate && is_session_invalidating_code(rc)) {
    EnterCriticalSection(&st->mu);
    if (vault_open_locked(st, &v) && v.session_gen == local_gen) {
      state_invalidate_vault_locked(st, &v);
    }
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
  }
  return rc;
}

static int post_signed_gen(const char* endpoint, const char* req_body, int with_auth, JsonVal** out_data, uint64_t* out_gen) {
  return post_signed_gen_ex(endpoint, req_body, with_auth, 1, NULL, out_data, out_gen, NULL);
}

static int post_signed(const char* endpoint, const char* req_body, int with_auth, JsonVal** out_data) {
  return post_signed_gen(endpoint, req_body, with_auth, out_data, NULL);
}

/* ==================== 公共 API 实现 ==================== */

int mixrauth_last_code(void) { return tls_last_code; }
const char* mixrauth_last_msg(void) { return tls_last_msg; }

int mixrauth_init(
    const char*  server_url,
    const char*  app_id,
    const char*  sign_pub,
    const char*  version,
    const char*  hwid,
    MixrAppInfo* out_info) {
  SdkState*    st = state_get();
  RequestCfg   tmp_cfg;
  char         clean_ver[33];
  char         clean_hwid[129];
  char         self_hash[65];
  uint8_t      sig_proof[32];
  DynBuf       body;
  int          first = 1;
  JsonVal*     data = NULL;
  int          code;
  MixrAppInfo* info = NULL;
  SdkCoreVault v;

  memset(&tmp_cfg, 0, sizeof(tmp_cfg));
  SecureZeroMemory(sig_proof, sizeof(sig_proof));
  if (!trim_copy_checked(tmp_cfg.server_url, sizeof(tmp_cfg.server_url), server_url) || !tmp_cfg.server_url[0]) {
    return set_last(MIXRAUTH_BAD_REQUEST, "服务端地址缺失或过长");
  }
  if (_strnicmp(tmp_cfg.server_url, SDK_STR("http://"), 7) != 0 &&
      _strnicmp(tmp_cfg.server_url, SDK_STR("https://"), 8) != 0) {
    return set_last(MIXRAUTH_BAD_REQUEST, "服务端地址协议格式无效");
  }
  if (!trim_copy_checked(tmp_cfg.app_id, sizeof(tmp_cfg.app_id), app_id) ||
      !tmp_cfg.app_id[0] || !is_valid_header_val(tmp_cfg.app_id)) {
    return set_last(MIXRAUTH_BAD_REQUEST, "应用标识缺失、过长或包含非法字符");
  }
  if (!trim_copy_checked(tmp_cfg.sign_pub, sizeof(tmp_cfg.sign_pub), sign_pub) || !tmp_cfg.sign_pub[0]) {
    return set_last(MIXRAUTH_BAD_REQUEST, SDK_STR("配置参数无效"));
  }
  if (!is_valid_p256_pub_b64(tmp_cfg.sign_pub)) {
    return set_last(MIXRAUTH_BAD_REQUEST, SDK_STR("配置参数无效"));
  }
  if (!trim_copy_checked(clean_hwid, sizeof(clean_hwid), hwid) || !clean_hwid[0]) {
    return set_last(MIXRAUTH_BAD_REQUEST, "设备标识缺失或超出长度上限");
  }
  if (version && version[0]) {
    if (!trim_copy_checked(clean_ver, sizeof(clean_ver), version)) {
      return set_last(MIXRAUTH_BAD_REQUEST, "版本号超出长度上限");
    }
    if (!clean_ver[0]) copy_str(clean_ver, sizeof(clean_ver), SDK_STR("1.0.0"));
  } else {
    copy_str(clean_ver, sizeof(clean_ver), SDK_STR("1.0.0"));
  }

  self_hash[0] = '\0';
  /* 默认自动计算当前运行 EXE 的 SHA-256，登录/试用时自动上报；是否校验完全由服务端策略决定 */
  mixrauth_self_sha256(self_hash);

  /* 事务式初始化：先用临时配置完成网络请求与验签，失败时不破坏既有可用状态 */
  tmp_cfg.timeout_ms = 15000;

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("version"), clean_ver) ||
      !jb_field_str(&body, &first, SDK_STR("hwid"), clean_hwid) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    SecureZeroMemory(&tmp_cfg, sizeof(tmp_cfg));
    return set_last(MIXRAUTH_ERR_BUFFER, "构造初始化请求失败（内存不足）");
  }

  code = post_signed_with_cfg(&tmp_cfg, SDK_STR("/api/v1/init"), body.data, NULL, &data, sig_proof);
  db_free(&body);
  if (code != MIXRAUTH_OK || !proof_is_nonzero(sig_proof)) {
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    SecureZeroMemory(&tmp_cfg, sizeof(tmp_cfg));
    json_free(data);
    return code != MIXRAUTH_OK ? code : set_last(MIXRAUTH_ERR_SIGNATURE, SDK_STR("请求验证失败，请稍后重试"));
  }
  SecureZeroMemory(sig_proof, sizeof(sig_proof));

  info = (MixrAppInfo*)calloc(1, sizeof(MixrAppInfo));
  if (!info) {
    SecureZeroMemory(&tmp_cfg, sizeof(tmp_cfg));
    json_free(data);
    return set_last(MIXRAUTH_ERR_BUFFER, "分配应用配置缓冲失败（内存不足）");
  }
  parse_app_info(data, info);
  json_free(data);

  /* 验证通过后再停旧心跳并原子切入新加密配置 */
  mixrauth_stop_heartbeat();

  EnterCriticalSection(&st->mu);
  {
    uint64_t next_gen = 1ULL;
    if (vault_open_locked(st, &v)) {
      next_gen = v.session_gen + 1ULL;
    }
    vault_init_empty_plain(&v);
    copy_str(v.server_url, sizeof(v.server_url), tmp_cfg.server_url);
    copy_str(v.app_id, sizeof(v.app_id), tmp_cfg.app_id);
    copy_str(v.sign_pub, sizeof(v.sign_pub), tmp_cfg.sign_pub);
    copy_str(v.version, sizeof(v.version), clean_ver);
    copy_str(v.hwid, sizeof(v.hwid), clean_hwid);
    copy_str(v.self_hash, sizeof(v.self_hash), self_hash);
    v.timeout_ms = tmp_cfg.timeout_ms;
    v.init_tag = compute_init_tag(&v);
    v.login_tag = 0ULL;
    v.app_hb_interval = info->heartbeat_interval > 0 ? info->heartbeat_interval : 30;
    v.session.heartbeat_interval = v.app_hb_interval;
    v.session_gen = next_gen;
    v.last_hb_ok_ms = 0ULL;
    v.last_hb_rem_sec = -1;
    state_clear_vars_locked(st);
    vault_commit_locked(st, &v);
    app_commit_locked(st, info);
    SecureZeroMemory(&v, sizeof(v));
  }
  LeaveCriticalSection(&st->mu);

  SecureZeroMemory(&tmp_cfg, sizeof(tmp_cfg));
  if (out_info) *out_info = *info;
  SecureZeroMemory(info, sizeof(MixrAppInfo));
  free(info);
  return MIXRAUTH_OK;
}

void mixrauth_cleanup(void) {
  SdkState*       st = state_get();
  HttpSessionRef* old_http = NULL;
  HttpSessionRef* old_async_http = NULL;
  SdkCoreVault    v;
  MixrAppInfo*    empty_app = NULL;

  mixrauth_stop_heartbeat();
  empty_app = (MixrAppInfo*)calloc(1, sizeof(MixrAppInfo));

  EnterCriticalSection(&st->mu);
  {
    uint64_t next_gen = 1ULL;
    if (vault_open_locked(st, &v)) {
      next_gen = v.session_gen + 1ULL;
    }
    vault_init_empty_plain(&v);
    v.session_gen = next_gen;
    vault_commit_locked(st, &v);
    SecureZeroMemory(&v, sizeof(v));
  }
  if (empty_app) {
    app_commit_locked(st, empty_app);
  } else {
    if (st->app_enc) SecureZeroMemory(st->app_enc, sizeof(MixrAppInfo));
    g_app_key_a = 0ULL;
    if (st->app_key_b) *st->app_key_b = 0ULL;
    st->app_mac = 0ULL;
  }
  state_clear_vars_locked(st);
  old_http = st->http_sess;
  st->http_sess = NULL;
  old_async_http = st->http_async_sess;
  st->http_async_sess = NULL;
  LeaveCriticalSection(&st->mu);

  free(empty_app);
  http_session_release(old_http);
  http_session_release(old_async_http);
}

int mixrauth_is_initialized(void) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  int          ok = 0;
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v) && vault_is_initialized(&v)) {
    ok = 1;
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);
  return ok;
}

int mixrauth_is_logged_in(void) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  int          ok = 0;
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    ok = state_check_session_fresh_locked(st, &v);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);
  return ok;
}

int mixrauth_get_app_info(MixrAppInfo* out_info) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  int          ok = 0;
  if (!out_info) return 0;
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v) && vault_is_initialized(&v)) {
    ok = app_open_locked(st, out_info);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);
  return ok;
}

int mixrauth_get_session(MixrSession* out_session) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  int          ok = 0;
  if (!out_session) return 0;
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v) && state_check_session_fresh_locked(st, &v)) {
    *out_session = v.session;
    ok = 1;
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);
  return ok;
}

const char* mixrauth_hwid(char* out_buf, size_t buf_size) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  if (!out_buf || buf_size == 0) return "";
  out_buf[0] = '\0';
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    copy_str(out_buf, buf_size, v.hwid);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);
  return out_buf;
}

int mixrauth_login(const char* card_key, MixrSession* out_session) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  char         clean_key[129];
  char         hwid[129];
  char         version[33];
  char         self_hash[65];
  uint8_t      sig_proof[32];
  DynBuf       body;
  int          first = 1;
  JsonVal*     data = NULL;
  int          code;
  MixrSession  sess;

  if (!trim_copy_checked(clean_key, sizeof(clean_key), card_key) || !clean_key[0]) {
    return set_last(MIXRAUTH_BAD_REQUEST, "卡密为空或超出 128 字节上限");
  }

  hwid[0] = '\0';
  version[0] = '\0';
  self_hash[0] = '\0';
  SecureZeroMemory(sig_proof, sizeof(sig_proof));
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    copy_str(hwid, sizeof(hwid), v.hwid);
    copy_str(version, sizeof(version), v.version);
    copy_str(self_hash, sizeof(self_hash), v.self_hash);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("card_key"), clean_key) ||
      !jb_field_str(&body, &first, SDK_STR("hwid"), hwid) ||
      !jb_field_str(&body, &first, SDK_STR("version"), version) ||
      (self_hash[0] && !jb_field_str(&body, &first, SDK_STR("binary_hash"), self_hash)) ||
      !db_append_ch(&body, '}')) {
    db_free_secure(&body);
    SecureZeroMemory(clean_key, sizeof(clean_key));
    return set_last(MIXRAUTH_ERR_BUFFER, "构造登录请求失败（内存不足）");
  }
  SecureZeroMemory(clean_key, sizeof(clean_key));

  code = post_signed_gen_ex(SDK_STR("/api/v1/login"), body.data, 0, 1, NULL, &data, NULL, sig_proof);
  db_free_secure(&body);
  if (code != MIXRAUTH_OK || !proof_is_nonzero(sig_proof)) {
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    return code != MIXRAUTH_OK ? code : set_last(MIXRAUTH_ERR_SIGNATURE, SDK_STR("请求验证失败，请稍后重试"));
  }

  parse_session_info(data, &sess);
  if (!sess.token[0]) {
    SecureZeroMemory(&sess, sizeof(sess));
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    return set_last(MIXRAUTH_ERR_JSON, "服务端未返回有效会话令牌");
  }
  EnterCriticalSection(&st->mu);
  if (!vault_open_locked(st, &v) ||
      !vault_is_initialized(&v) ||
      !derive_session_proof(sig_proof, sess.token, v.sign_pub, v.auth_proof)) {
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
    SecureZeroMemory(&sess, sizeof(sess));
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    return set_last(MIXRAUTH_ERR_SIGNATURE, SDK_STR("请求验证失败，请稍后重试"));
  }
  v.session = sess;
  v.login_tag = compute_login_tag(&v);
  v.session_gen++;
  v.last_hb_ok_ms = sdk_mono_ms();
  v.last_hb_rem_sec = sess.remaining_seconds;
  state_set_vars_locked(st, json_get(data, SDK_STR("vars")));
  vault_commit_locked(st, &v);
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  SecureZeroMemory(sig_proof, sizeof(sig_proof));
  json_free(data);

  if (out_session) *out_session = sess;
  SecureZeroMemory(&sess, sizeof(sess));
  return MIXRAUTH_OK;
}

int mixrauth_trial(MixrSession* out_session) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  char         hwid[129];
  char         version[33];
  char         self_hash[65];
  uint8_t      sig_proof[32];
  DynBuf       body;
  int          first = 1;
  JsonVal*     data = NULL;
  int          code;
  MixrSession  sess;

  hwid[0] = '\0';
  version[0] = '\0';
  self_hash[0] = '\0';
  SecureZeroMemory(sig_proof, sizeof(sig_proof));
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    copy_str(hwid, sizeof(hwid), v.hwid);
    copy_str(version, sizeof(version), v.version);
    copy_str(self_hash, sizeof(self_hash), v.self_hash);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("hwid"), hwid) ||
      !jb_field_str(&body, &first, SDK_STR("version"), version) ||
      (self_hash[0] && !jb_field_str(&body, &first, SDK_STR("binary_hash"), self_hash)) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造试用请求失败（内存不足）");
  }

  code = post_signed_gen_ex(SDK_STR("/api/v1/trial"), body.data, 0, 1, NULL, &data, NULL, sig_proof);
  db_free(&body);
  if (code != MIXRAUTH_OK || !proof_is_nonzero(sig_proof)) {
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    return code != MIXRAUTH_OK ? code : set_last(MIXRAUTH_ERR_SIGNATURE, SDK_STR("请求验证失败，请稍后重试"));
  }

  parse_session_info(data, &sess);
  if (!sess.token[0]) {
    SecureZeroMemory(&sess, sizeof(sess));
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    return set_last(MIXRAUTH_ERR_JSON, "服务端未返回有效试用令牌");
  }
  EnterCriticalSection(&st->mu);
  if (!vault_open_locked(st, &v) ||
      !vault_is_initialized(&v) ||
      !derive_session_proof(sig_proof, sess.token, v.sign_pub, v.auth_proof)) {
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
    SecureZeroMemory(&sess, sizeof(sess));
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    return set_last(MIXRAUTH_ERR_SIGNATURE, SDK_STR("请求验证失败，请稍后重试"));
  }
  v.session = sess;
  v.login_tag = compute_login_tag(&v);
  v.session_gen++;
  v.last_hb_ok_ms = sdk_mono_ms();
  v.last_hb_rem_sec = sess.remaining_seconds;
  state_set_vars_locked(st, json_get(data, SDK_STR("vars")));
  vault_commit_locked(st, &v);
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  SecureZeroMemory(sig_proof, sizeof(sig_proof));
  json_free(data);

  if (out_session) *out_session = sess;
  SecureZeroMemory(&sess, sizeof(sess));
  return MIXRAUTH_OK;
}

/** 判断心跳错误是否属于临时可重试波动（网络抖动或限流）；其余错误均视为会话已失效 */
static int is_heartbeat_transient_error(int code) {
  return (code == MIXRAUTH_ERR_NETWORK || code == MIXRAUTH_RATE_LIMIT) ? 1 : 0;
}

static int heartbeat_once_internal(MixrSession* out_session, HANDLE cancel_event, int* out_stale) {
  SdkState*      st = state_get();
  SdkCoreVault   v;
  int64_t        vars_ver = 0;
  uint64_t       req_gen = 0;
  uint8_t        sig_proof[32];
  DynBuf         body;
  int            first = 1;
  JsonVal*       data = NULL;
  int            code;
  const JsonVal* pts;
  const JsonVal* pts_total;
  const JsonVal* vars_obj;
  int64_t        next_iv;
  MixrSession    snap;

  if (out_stale) *out_stale = 0;
  SecureZeroMemory(sig_proof, sizeof(sig_proof));

  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    vars_ver = v.session.vars_version;
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_i64(&body, &first, SDK_STR("vars_version"), vars_ver) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造心跳请求失败（内存不足）");
  }

  /* auto_invalidate = 0：由本函数依据 session_gen 精确区分“当前会话失效”与“重登后的过时回包” */
  code = post_signed_gen_ex(SDK_STR("/api/v1/heartbeat"), body.data, 1, 0, cancel_event, &data, &req_gen, sig_proof);
  db_free(&body);
  if (cancel_event && WaitForSingleObject(cancel_event, 0) == WAIT_OBJECT_0) {
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    if (out_stale) *out_stale = 1;
    return code;
  }
  if (code != MIXRAUTH_OK || !proof_is_nonzero(sig_proof)) {
    int eff_code = (code != MIXRAUTH_OK) ? code : set_last(MIXRAUTH_ERR_SIGNATURE, SDK_STR("请求验证失败，请稍后重试"));
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    if (!is_heartbeat_transient_error(eff_code)) {
      EnterCriticalSection(&st->mu);
      if (!vault_open_locked(st, &v) || v.session_gen != req_gen) {
        SecureZeroMemory(&v, sizeof(v));
        LeaveCriticalSection(&st->mu);
        if (out_stale) *out_stale = 1;
        return eff_code;
      }
      state_invalidate_vault_locked(st, &v);
      SecureZeroMemory(&v, sizeof(v));
      LeaveCriticalSection(&st->mu);
      return eff_code;
    }
    /* 网络/限流瞬时失败超过最大离线宽限期（clamp(4 * heartbeat_interval, 180s, 600s)）时强制本地失效 */
    EnterCriticalSection(&st->mu);
    if (!vault_open_locked(st, &v) || v.session_gen != req_gen) {
      SecureZeroMemory(&v, sizeof(v));
      LeaveCriticalSection(&st->mu);
      if (out_stale) *out_stale = 1;
      return eff_code;
    }
    if (!state_check_session_fresh_locked(st, &v)) {
      SecureZeroMemory(&v, sizeof(v));
      LeaveCriticalSection(&st->mu);
      return set_last(MIXRAUTH_SESSION_INVALID, SDK_STR("网络会话已过期，请重新连接"));
    }
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
    return eff_code;
  }

  EnterCriticalSection(&st->mu);
  if (!vault_open_locked(st, &v) || v.session_gen != req_gen || !vault_has_valid_proof(&v)) {
    /* 请求在途期间会话已被重新登录、注销或篡改，丢弃过时回包 */
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    if (out_stale) *out_stale = 1;
    return set_last(MIXRAUTH_SESSION_INVALID, "会话已切换");
  }
  if (!derive_session_proof(sig_proof, v.session.token, v.sign_pub, v.auth_proof)) {
    state_invalidate_vault_locked(st, &v);
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
    SecureZeroMemory(sig_proof, sizeof(sig_proof));
    json_free(data);
    return set_last(MIXRAUTH_ERR_SIGNATURE, SDK_STR("请求验证失败，请稍后重试"));
  }
  v.login_tag = compute_login_tag(&v);
  v.last_hb_ok_ms = sdk_mono_ms();
  v.session.expire_at = json_is_null(json_get(data, SDK_STR("expire_at"))) ? 0 : json_i64(json_get(data, SDK_STR("expire_at")), 0);
  v.session.remaining_seconds = json_is_null(json_get(data, SDK_STR("remaining_seconds"))) ? -1 : json_i64(json_get(data, SDK_STR("remaining_seconds")), -1);
  v.last_hb_rem_sec = v.session.remaining_seconds;
  pts = json_get(data, SDK_STR("points"));
  pts_total = json_get(data, SDK_STR("points_total"));
  if (!json_is_null(pts)) {
    v.session.has_points = 1;
    v.session.points = json_i64(pts, 0);
    if (!json_is_null(pts_total)) {
      v.session.points_total = json_i64(pts_total, v.session.points_total);
    }
  } else {
    v.session.has_points = 0;
    v.session.points = 0;
    v.session.points_total = 0;
  }
  next_iv = json_i64(json_get(data, SDK_STR("heartbeat_interval")), 0);
  if (next_iv > 0) {
    v.session.heartbeat_interval = (int)next_iv;
    v.app_hb_interval = (int)next_iv;
    {
      MixrAppInfo* app_tmp = (MixrAppInfo*)calloc(1, sizeof(MixrAppInfo));
      if (app_tmp) {
        if (app_open_locked(st, app_tmp)) {
          app_tmp->heartbeat_interval = (int)next_iv;
          app_commit_locked(st, app_tmp);
        }
        SecureZeroMemory(app_tmp, sizeof(MixrAppInfo));
        free(app_tmp);
      }
    }
  }
  v.session.vars_version = json_i64(json_get(data, SDK_STR("vars_version")), v.session.vars_version);
  v.session.server_time = json_i64(json_get(data, SDK_STR("server_time")), 0);
  vars_obj = json_get(data, SDK_STR("vars"));
  if (vars_obj && vars_obj->type == JSON_OBJECT) {
    state_set_vars_locked(st, vars_obj);
  }
  snap = v.session;
  vault_commit_locked(st, &v);
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  SecureZeroMemory(sig_proof, sizeof(sig_proof));
  json_free(data);

  if (out_session) *out_session = snap;
  SecureZeroMemory(&snap, sizeof(snap));
  return MIXRAUTH_OK;
}

int mixrauth_heartbeat(MixrSession* out_session) {
  return heartbeat_once_internal(out_session, NULL, NULL);
}

int mixrauth_logout(void) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  JsonVal*     data = NULL;
  uint64_t     req_gen = 0;
  int          code;

  mixrauth_stop_heartbeat();
  code = post_signed_gen(SDK_STR("/api/v1/logout"), "{}", 1, &data, &req_gen);
  json_free(data);

  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v) && (req_gen == 0 || v.session_gen == req_gen)) {
    state_invalidate_vault_locked(st, &v);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  return code;
}

static unsigned __stdcall heartbeat_thread_proc(void* arg) {
  HeartbeatCtx* ctx = (HeartbeatCtx*)arg;
  SdkState*     st = ctx->st;
  int           self_cleanup = 0;

  if (InterlockedCompareExchange64(&g_hb_epoch, 0, 0) == ctx->epoch) {
    LONG64 my_prf = (LONG64)sdk_obf::splitmix(
        g_rt_login_seed ^ (uint64_t)ctx->epoch ^ (uint64_t)GetCurrentThreadId() ^ 0x51A9F327C4D8E1B3ULL);
    if (my_prf == 0LL) my_prf = 0x51A9F327C4D8E1B3LL;
    InterlockedExchange64(&g_hb_boot_proof, my_prf);
    InterlockedExchange64(&g_hb_pulse_ms, (LONG64)sdk_mono_ms());
    InterlockedExchange(&g_hb_entered, 1);
  }

  for (;;) {
    int          iv = ctx->interval_override;
    int          srv_iv = 30;
    uint64_t     grace_ms;
    DWORD        max_wait_sec;
    DWORD        wait_ms;
    DWORD        rem_ms;
    DWORD        w = WAIT_TIMEOUT;
    MixrSession  sess;
    SdkCoreVault v;
    int          code;
    int          stale = 0;
    char         msg[512];

    EnterCriticalSection(&st->mu);
    if (vault_open_locked(st, &v)) {
      srv_iv = v.session.heartbeat_interval;
    }
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);

    if (iv <= 0) {
      iv = srv_iv;
      if (iv < 5) iv = 5;
    }
    /* 确保单次休眠不超过离线宽限期的一半（例如 600s 封顶时最多休眠 240s），避免长心跳周期误判离线超时 */
    grace_ms = calc_offline_grace_ms(srv_iv);
    max_wait_sec = (DWORD)(grace_ms / 2500ULL);
    if (max_wait_sec < 5u) max_wait_sec = 5u;
    if ((DWORD)iv > max_wait_sec) iv = (int)max_wait_sec;

    /* 切片式等待（每 2 秒刷新脉冲时间戳，捕获挂起线程或异常中止，同时对 stop_event 零延迟响应） */
    wait_ms = (DWORD)iv * 1000u;
    rem_ms  = wait_ms;
    while (rem_ms > 0u) {
      DWORD slice = rem_ms > 2000u ? 2000u : rem_ms;
      w = WaitForSingleObject(ctx->stop_event, slice);
      if (w == WAIT_OBJECT_0) break;
      if (InterlockedCompareExchange64(&g_hb_epoch, 0, 0) == ctx->epoch) {
        InterlockedExchange64(&g_hb_pulse_ms, (LONG64)sdk_mono_ms());
      }
      rem_ms -= slice;
    }
    if (w == WAIT_OBJECT_0) break;

    memset(&sess, 0, sizeof(sess));
    InterlockedExchange(&g_hb_in_http, 1);
    code = heartbeat_once_internal(&sess, ctx->stop_event, &stale);
    InterlockedExchange(&g_hb_in_http, 0);
    if (InterlockedCompareExchange64(&g_hb_epoch, 0, 0) == ctx->epoch) {
      InterlockedExchange64(&g_hb_pulse_ms, (LONG64)sdk_mono_ms());
    }
    if (WaitForSingleObject(ctx->stop_event, 0) == WAIT_OBJECT_0) {
      SecureZeroMemory(&sess, sizeof(sess));
      break;
    }
    if (stale) {
      /* 在途期间已发生重登切换会话，忽略旧会话心跳结果，继续为新会话保活 */
      SecureZeroMemory(&sess, sizeof(sess));
      continue;
    }

    copy_str(msg, sizeof(msg), mixrauth_last_msg());
    if (ctx->on_beat) ctx->on_beat(code, msg, code == MIXRAUTH_OK ? &sess : NULL, ctx->userdata);
    SecureZeroMemory(&sess, sizeof(sess));

    /* 若回调内部调用了 stop/logout，立即结束循环 */
    if (WaitForSingleObject(ctx->stop_event, 0) == WAIT_OBJECT_0) break;

    if (code != MIXRAUTH_OK && !is_heartbeat_transient_error(code)) {
      if (ctx->on_invalid) ctx->on_invalid(code, msg, ctx->userdata);
      break;
    }
  }

  EnterCriticalSection(&st->hb_mu);
  self_cleanup = ctx->detached;
  if (InterlockedCompareExchange64(&g_hb_epoch, 0, 0) == ctx->epoch &&
      WaitForSingleObject(ctx->stop_event, 0) != WAIT_OBJECT_0) {
    InterlockedExchange(&g_hb_exited, 1);
  }
  LeaveCriticalSection(&st->hb_mu);

  if (self_cleanup) {
    CloseHandle(ctx->thread_handle);
    CloseHandle(ctx->stop_event);
    free(ctx);
  }
  return 0;
}

void mixrauth_start_heartbeat(
    MixrInvalidCallback   on_invalid,
    int                   interval_sec,
    MixrHeartbeatCallback on_beat,
    void*                 userdata) {
  SdkState*     st = state_get();
  HeartbeatCtx* ctx;
  HeartbeatCtx* prev = NULL;
  uintptr_t     th;
  unsigned      tid = 0;

  mixrauth_stop_heartbeat();

  ctx = (HeartbeatCtx*)calloc(1, sizeof(HeartbeatCtx));
  if (!ctx) return;
  ctx->stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
  if (!ctx->stop_event) {
    free(ctx);
    return;
  }
  ctx->st = st;
  ctx->on_invalid = on_invalid;
  ctx->on_beat = on_beat;
  ctx->userdata = userdata;
  ctx->interval_override = interval_sec;

  th = _beginthreadex(NULL, 0, heartbeat_thread_proc, ctx, CREATE_SUSPENDED, &tid);
  if (th == 0) {
    CloseHandle(ctx->stop_event);
    free(ctx);
    return;
  }
  ctx->thread_handle = (HANDLE)th;
  ctx->tid = (DWORD)tid;

  EnterCriticalSection(&st->hb_mu);
  if (st->hb_ctx) {
    prev = st->hb_ctx;
    SetEvent(prev->stop_event);
    if (prev->tid == GetCurrentThreadId()) {
      prev->detached = 1;
      prev = NULL;
    } else {
      prev->detached = 0;
    }
  }
  ctx->epoch = InterlockedIncrement64(&g_hb_epoch);
  {
    LONG64 exp_prf = (LONG64)sdk_obf::splitmix(
        g_rt_login_seed ^ (uint64_t)ctx->epoch ^ (uint64_t)ctx->tid ^ 0x51A9F327C4D8E1B3ULL);
    if (exp_prf == 0LL) exp_prf = 0x51A9F327C4D8E1B3LL;
    InterlockedExchange64(&g_hb_expect_prf, exp_prf);
  }
  InterlockedExchange64(&g_hb_boot_proof, 0LL);
  InterlockedExchange(&g_hb_entered, 0);
  InterlockedExchange(&g_hb_exited, 0);
  InterlockedExchange(&g_hb_in_http, 0);
  {
    LONG64 now_m = (LONG64)sdk_mono_ms();
    InterlockedExchange64(&g_hb_start_ms, now_m);
    InterlockedExchange64(&g_hb_pulse_ms, now_m);
  }
  InterlockedExchange(&g_hb_expected, 1);
  st->hb_ctx = ctx;
  ResumeThread(ctx->thread_handle);
  LeaveCriticalSection(&st->hb_mu);

  if (prev) {
    WaitForSingleObject(prev->thread_handle, INFINITE);
    CloseHandle(prev->thread_handle);
    CloseHandle(prev->stop_event);
    free(prev);
  }
}

void mixrauth_stop_heartbeat(void) {
  SdkState*     st = state_get();
  HeartbeatCtx* ctx = NULL;

  EnterCriticalSection(&st->hb_mu);
  InterlockedExchange(&g_hb_expected, 0);
  InterlockedExchange(&g_hb_exited, 0);
  InterlockedExchange(&g_hb_in_http, 0);
  InterlockedExchange64(&g_hb_boot_proof, 0LL);
  InterlockedExchange64(&g_hb_expect_prf, 0LL);
  InterlockedExchange64(&g_hb_pulse_ms, 0LL);
  if (st->hb_ctx) {
    ctx = st->hb_ctx;
    SetEvent(ctx->stop_event);
    st->hb_ctx = NULL;
    if (ctx->tid == GetCurrentThreadId()) {
      /* 在心跳回调线程内部自停：标记 detached，待线程返回前自行回收句柄，避免死锁与泄漏 */
      ctx->detached = 1;
      ctx = NULL;
    } else {
      ctx->detached = 0;
    }
  }
  LeaveCriticalSection(&st->hb_mu);

  if (ctx) {
    WaitForSingleObject(ctx->thread_handle, INFINITE);
    CloseHandle(ctx->thread_handle);
    CloseHandle(ctx->stop_event);
    free(ctx);
  }
}

int mixrauth_query(const char* card_key, MixrCardInfo* out_card) {
  SdkState*      st = state_get();
  SdkCoreVault   v;
  char           clean_key[129];
  char           hwid[129];
  DynBuf         body;
  int            first = 1;
  JsonVal*       data = NULL;
  int            code;
  MixrCardInfo   c;
  const JsonVal* pts;

  if (!trim_copy_checked(clean_key, sizeof(clean_key), card_key) || !clean_key[0]) {
    return set_last(MIXRAUTH_BAD_REQUEST, "卡密为空或超出 128 字节上限");
  }

  hwid[0] = '\0';
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    copy_str(hwid, sizeof(hwid), v.hwid);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("card_key"), clean_key) ||
      (hwid[0] && !jb_field_str(&body, &first, SDK_STR("hwid"), hwid)) ||
      !db_append_ch(&body, '}')) {
    db_free_secure(&body);
    SecureZeroMemory(clean_key, sizeof(clean_key));
    return set_last(MIXRAUTH_ERR_BUFFER, "构造查卡请求失败（内存不足）");
  }
  SecureZeroMemory(clean_key, sizeof(clean_key));

  code = post_signed(SDK_STR("/api/v1/query"), body.data, 0, &data);
  db_free_secure(&body);
  if (code != MIXRAUTH_OK) {
    json_free(data);
    return code;
  }

  memset(&c, 0, sizeof(c));
  copy_str(c.card_key, sizeof(c.card_key), json_str(json_get(data, SDK_STR("card_key")), ""));
  copy_str(c.card_type, sizeof(c.card_type), json_str(json_get(data, SDK_STR("card_type")), ""));
  copy_str(c.status, sizeof(c.status), json_str(json_get(data, SDK_STR("status")), ""));
  c.duration_seconds = json_is_null(json_get(data, SDK_STR("duration_seconds"))) ? -1 : json_i64(json_get(data, SDK_STR("duration_seconds")), -1);
  c.activated_at = json_is_null(json_get(data, SDK_STR("activated_at"))) ? 0 : json_i64(json_get(data, SDK_STR("activated_at")), 0);
  c.expire_at = json_is_null(json_get(data, SDK_STR("expire_at"))) ? 0 : json_i64(json_get(data, SDK_STR("expire_at")), 0);
  c.remaining_seconds = json_is_null(json_get(data, SDK_STR("remaining_seconds"))) ? -1 : json_i64(json_get(data, SDK_STR("remaining_seconds")), -1);
  pts = json_get(data, SDK_STR("points"));
  if (!json_is_null(pts)) {
    c.has_points = 1;
    c.points = json_i64(pts, 0);
    c.points_total = json_i64(json_get(data, SDK_STR("points_total")), 0);
  }
  c.max_devices = (int)json_i64(json_get(data, SDK_STR("max_devices")), 1);
  c.bound_devices = (int)json_i64(json_get(data, SDK_STR("bound_devices")), 0);
  c.hwid_bound = json_bool(json_get(data, SDK_STR("hwid_bound")), 0);
  c.unbind_count = (int)json_i64(json_get(data, SDK_STR("unbind_count")), 0);
  c.max_unbinds = (int)json_i64(json_get(data, SDK_STR("max_unbinds")), -1);
  c.free_unbinds_left = (int)json_i64(json_get(data, SDK_STR("free_unbinds_left")), 0);
  c.unbind_deduct_hours = json_dbl(json_get(data, SDK_STR("unbind_deduct_hours")), 0.0);
  c.next_unbind_deduct_hours =
      (c.free_unbinds_left > 0 || (c.expire_at == 0 && c.duration_seconds < 0)) ? 0.0 : c.unbind_deduct_hours;
  json_free(data);

  if (out_card) *out_card = c;
  return MIXRAUTH_OK;
}

int mixrauth_unbind(const char* card_key, MixrUnbindInfo* out_unbind) {
  SdkState*      st = state_get();
  SdkCoreVault   v;
  char           hwid[129];
  char           clean_key[129];
  DynBuf         body;
  int            first = 1;
  JsonVal*       data = NULL;
  int            code;
  MixrUnbindInfo u;
  int            was_current = 0;

  if (!trim_copy_checked(clean_key, sizeof(clean_key), card_key) || !clean_key[0]) {
    return set_last(MIXRAUTH_BAD_REQUEST, "卡密为空或超出 128 字节上限");
  }

  hwid[0] = '\0';
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    copy_str(hwid, sizeof(hwid), v.hwid);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("card_key"), clean_key) ||
      !jb_field_str(&body, &first, SDK_STR("hwid"), hwid) ||
      !db_append_ch(&body, '}')) {
    db_free_secure(&body);
    SecureZeroMemory(clean_key, sizeof(clean_key));
    return set_last(MIXRAUTH_ERR_BUFFER, "构造解绑请求失败（内存不足）");
  }

  code = post_signed(SDK_STR("/api/v1/unbind"), body.data, 0, &data);
  db_free_secure(&body);
  if (code != MIXRAUTH_OK) {
    SecureZeroMemory(clean_key, sizeof(clean_key));
    json_free(data);
    return code;
  }

  memset(&u, 0, sizeof(u));
  u.unbind_count = (int)json_i64(json_get(data, SDK_STR("unbind_count")), 0);
  u.max_unbinds = (int)json_i64(json_get(data, SDK_STR("max_unbinds")), -1);
  u.free_unbind = json_bool(json_get(data, SDK_STR("free_unbind")), 0);
  u.free_unbinds_left = (int)json_i64(json_get(data, SDK_STR("free_unbinds_left")), 0);
  u.deduct_hours = json_dbl(json_get(data, SDK_STR("deduct_hours")), 0.0);
  u.expire_at = json_is_null(json_get(data, SDK_STR("expire_at"))) ? 0 : json_i64(json_get(data, SDK_STR("expire_at")), 0);
  u.remaining_seconds = json_is_null(json_get(data, SDK_STR("remaining_seconds"))) ? -1 : json_i64(json_get(data, SDK_STR("remaining_seconds")), -1);
  json_free(data);

  /* 若解绑的正是当前已登录卡密，服务端已踢出会话，本地同步停心跳并清理登录态 */
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v) && vault_has_valid_proof(&v) && !v.session.is_trial &&
      strcmp(v.session.card_key, clean_key) == 0) {
    was_current = 1;
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  if (was_current) {
    mixrauth_stop_heartbeat();
    EnterCriticalSection(&st->mu);
    if (vault_open_locked(st, &v) && vault_has_valid_proof(&v) && !v.session.is_trial &&
        strcmp(v.session.card_key, clean_key) == 0) {
      state_invalidate_vault_locked(st, &v);
    }
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
  }
  SecureZeroMemory(clean_key, sizeof(clean_key));

  if (out_unbind) *out_unbind = u;
  return MIXRAUTH_OK;
}

int mixrauth_check_update(MixrUpdateInfo* out_update) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  char         version[33];
  DynBuf       body;
  int          first = 1;
  JsonVal*     data = NULL;
  int          code;

  version[0] = '\0';
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    copy_str(version, sizeof(version), v.version);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("version"), version) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造检查更新请求失败（内存不足）");
  }

  code = post_signed(SDK_STR("/api/v1/check-update"), body.data, 0, &data);
  db_free(&body);
  if (code != MIXRAUTH_OK) {
    json_free(data);
    return code;
  }
  if (out_update) parse_update_info(data, out_update);
  json_free(data);
  return MIXRAUTH_OK;
}

int mixrauth_announcements(MixrAnnouncement* out_list, int max_count, int* out_count) {
  JsonVal* data = NULL;
  int      code;
  int      n = 0;
  if (out_count) *out_count = 0;
  code = post_signed(SDK_STR("/api/v1/announcements"), "{}", 0, &data);
  if (code != MIXRAUTH_OK) {
    json_free(data);
    return code;
  }
  n = parse_announcements(json_get(data, SDK_STR("announcements")), out_list, max_count);
  json_free(data);
  if (out_count) *out_count = n;
  return MIXRAUTH_OK;
}

int mixrauth_refresh_vars(void) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  JsonVal*     data = NULL;
  uint64_t     req_gen = 0;
  int          code = post_signed_gen(SDK_STR("/api/v1/vars"), "{}", 1, &data, &req_gen);
  if (code != MIXRAUTH_OK) {
    json_free(data);
    return code;
  }
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v) && v.session_gen == req_gen) {
    state_set_vars_locked(st, json_get(data, SDK_STR("vars")));
    v.session.vars_version = json_i64(json_get(data, SDK_STR("vars_version")), v.session.vars_version);
    vault_commit_locked(st, &v);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);
  json_free(data);
  return MIXRAUTH_OK;
}

const char* mixrauth_var(const char* key, char* out_buf, size_t buf_size, const char* default_val) {
  SdkState* st = state_get();
  int       i;
  int       found = 0;
  size_t    want_len;
  if (!out_buf || buf_size == 0) return "";
  out_buf[0] = '\0';
  if (key) {
    want_len = strlen(key);
    EnterCriticalSection(&st->mu);
    for (i = 0; i < st->var_count; ++i) {
      if (st->vars[i].key_len == want_len && st->vars[i].enc_key) {
        char  kstack[256];
        char* kbuf = (want_len < sizeof(kstack)) ? kstack : (char*)malloc(want_len + 1u);
        if (kbuf) {
          vault_xor_stream(st->vars[i].enc_key, (uint8_t*)kbuf, want_len + 1u, st->vars[i].mask ^ 0x3A17C5E9ULL);
          if (strcmp(kbuf, key) == 0) {
            size_t vl = st->vars[i].val_len;
            char   vstack[512];
            char*  vbuf = (vl < sizeof(vstack)) ? vstack : (char*)malloc(vl + 1u);
            if (vbuf && st->vars[i].enc_val) {
              vault_xor_stream(st->vars[i].enc_val, (uint8_t*)vbuf, vl + 1u, st->vars[i].mask ^ 0x9B42F108ULL);
              copy_str(out_buf, buf_size, vbuf);
              SecureZeroMemory(vbuf, vl + 1u);
              found = 1;
            }
            if (vbuf && vbuf != vstack) free(vbuf);
          }
          SecureZeroMemory(kbuf, want_len + 1u);
          if (kbuf != kstack) free(kbuf);
          if (found) break;
        }
      }
    }
    LeaveCriticalSection(&st->mu);
  }
  if (!found) copy_str(out_buf, buf_size, default_val ? default_val : "");
  return out_buf;
}

int mixrauth_var_count(void) {
  SdkState* st = state_get();
  int       n;
  EnterCriticalSection(&st->mu);
  n = st->var_count;
  LeaveCriticalSection(&st->mu);
  return n;
}

int mixrauth_var_at(int index, char* key_buf, size_t key_size, char* val_buf, size_t val_size) {
  SdkState* st = state_get();
  int       ok = 0;
  EnterCriticalSection(&st->mu);
  if (index >= 0 && index < st->var_count) {
    const VarItem* it = &st->vars[index];
    if (key_buf && key_size > 0 && it->enc_key) {
      char  kstack[256];
      char* kbuf = (it->key_len < sizeof(kstack)) ? kstack : (char*)malloc(it->key_len + 1u);
      if (kbuf) {
        vault_xor_stream(it->enc_key, (uint8_t*)kbuf, it->key_len + 1u, it->mask ^ 0x3A17C5E9ULL);
        copy_str(key_buf, key_size, kbuf);
        SecureZeroMemory(kbuf, it->key_len + 1u);
        if (kbuf != kstack) free(kbuf);
      }
    }
    if (val_buf && val_size > 0 && it->enc_val) {
      char  vstack[512];
      char* vbuf = (it->val_len < sizeof(vstack)) ? vstack : (char*)malloc(it->val_len + 1u);
      if (vbuf) {
        vault_xor_stream(it->enc_val, (uint8_t*)vbuf, it->val_len + 1u, it->mask ^ 0x9B42F108ULL);
        copy_str(val_buf, val_size, vbuf);
        SecureZeroMemory(vbuf, it->val_len + 1u);
        if (vbuf != vstack) free(vbuf);
      }
    }
    ok = 1;
  }
  LeaveCriticalSection(&st->mu);
  return ok;
}

int mixrauth_consume_points(int64_t amount, const char* reason, int64_t* out_points) {
  SdkState*      st = state_get();
  SdkCoreVault   v;
  DynBuf         body;
  int            first = 1;
  JsonVal*       data = NULL;
  uint64_t       req_gen = 0;
  int            code;
  int64_t        pts;
  const JsonVal* pts_total;

  if (amount <= 0) {
    return set_last(MIXRAUTH_BAD_REQUEST, "扣除点数必须大于 0");
  }

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_i64(&body, &first, SDK_STR("amount"), amount) ||
      (reason && reason[0] && !jb_field_str(&body, &first, SDK_STR("reason"), reason)) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造扣点请求失败（内存不足）");
  }

  code = post_signed_gen(SDK_STR("/api/v1/consume-points"), body.data, 1, &data, &req_gen);
  db_free(&body);
  if (code != MIXRAUTH_OK) {
    json_free(data);
    return code;
  }
  pts = json_i64(json_get(data, SDK_STR("points")), 0);
  pts_total = json_get(data, SDK_STR("points_total"));

  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v) && v.session_gen == req_gen) {
    v.session.has_points = 1;
    v.session.points = pts;
    if (!json_is_null(pts_total)) {
      v.session.points_total = json_i64(pts_total, v.session.points_total);
    }
    vault_commit_locked(st, &v);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);
  json_free(data);

  if (out_points) *out_points = pts;
  return MIXRAUTH_OK;
}

int mixrauth_call(const char* func_name, const char* params_json, char* out_json, size_t out_size) {
  SdkState*      st = state_get();
  SdkCoreVault   v;
  DynBuf         body;
  int            first = 1;
  JsonVal*       data = NULL;
  uint64_t       req_gen = 0;
  int            code;
  const JsonVal* pts;
  const char*    raw_params;

  if (!func_name || !func_name[0]) {
    return set_last(MIXRAUTH_BAD_REQUEST, "缺少目标方法名");
  }
  if (out_json && out_size == 0) {
    return set_last(MIXRAUTH_ERR_BUFFER, "输出缓冲区长度不能为 0");
  }

  raw_params = (params_json && params_json[0]) ? params_json : "{}";
  if (params_json && params_json[0]) {
    size_t   plen = strlen(params_json);
    JsonVal* chk;
    if (plen > 65536u) {
      return set_last(MIXRAUTH_BAD_REQUEST, "请求参数超出 64 KB 上限");
    }
    chk = json_parse(params_json, plen);
    if (!chk || chk->type != JSON_OBJECT) {
      json_free(chk);
      return set_last(MIXRAUTH_BAD_REQUEST, "请求参数格式无效");
    }
    json_free(chk);
  }

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("name"), func_name) ||
      !jb_field_raw(&body, &first, SDK_STR("params"), raw_params) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造远端调用请求失败（内存不足）");
  }

  code = post_signed_gen(SDK_STR("/api/v1/call"), body.data, 1, &data, &req_gen);
  db_free(&body);
  if (code != MIXRAUTH_OK) {
    json_free(data);
    return code;
  }

  pts = json_get(data, SDK_STR("points"));
  if (!json_is_null(pts)) {
    EnterCriticalSection(&st->mu);
    if (vault_open_locked(st, &v) && v.session_gen == req_gen) {
      v.session.has_points = 1;
      v.session.points = json_i64(pts, 0);
      vault_commit_locked(st, &v);
    }
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
  }

  if (out_json) {
    DynBuf      dumped;
    const char* res_str;
    size_t      need;
    db_init(&dumped);
    if (!json_dump_into(&dumped, json_get(data, SDK_STR("result")))) {
      db_free(&dumped);
      json_free(data);
      out_json[0] = '\0';
      return set_last(MIXRAUTH_ERR_BUFFER, "序列化返回结果失败（内存不足）");
    }
    res_str = dumped.data ? dumped.data : "null";
    need = strlen(res_str) + 1;
    if (need > out_size) {
      char err_msg[128];
      out_json[0] = '\0';
      snprintf(err_msg, sizeof(err_msg), "返回缓冲区不足（需要 %zu 字节，当前 %zu 字节）", need, out_size);
      db_free(&dumped);
      json_free(data);
      return set_last(MIXRAUTH_ERR_BUFFER, err_msg);
    }
    memcpy(out_json, res_str, need);
    db_free(&dumped);
  }
  json_free(data);
  return MIXRAUTH_OK;
}

int mixrauth_card_data_set(const char* key, const char* value) {
  DynBuf   body;
  int      first = 1;
  JsonVal* data = NULL;
  int      code;

  if (!key || !key[0]) return set_last(MIXRAUTH_BAD_REQUEST, "缺少数据键名");
  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("op"), SDK_STR("set")) ||
      !jb_field_str(&body, &first, SDK_STR("key"), key) ||
      !jb_field_str(&body, &first, SDK_STR("value"), value ? value : "") ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造写入数据请求失败（内存不足）");
  }

  code = post_signed(SDK_STR("/api/v1/card-data"), body.data, 1, &data);
  db_free(&body);
  json_free(data);
  return code;
}

int mixrauth_card_data_get(const char* key, char* out_val, size_t val_size, int* out_exists) {
  DynBuf         body;
  int            first = 1;
  JsonVal*       data = NULL;
  int            code;
  const JsonVal* ex_node;
  const JsonVal* v;
  const JsonVal* kv_obj;
  int            exists = 0;
  const char*    val_str = "";

  if (out_exists) *out_exists = 0;
  if (!key || !key[0]) return set_last(MIXRAUTH_BAD_REQUEST, "缺少数据键名");
  if (out_val && val_size == 0) {
    return set_last(MIXRAUTH_ERR_BUFFER, "输出缓冲区长度不能为 0");
  }
  if (out_val) out_val[0] = '\0';

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("op"), SDK_STR("get")) ||
      !jb_field_str(&body, &first, SDK_STR("key"), key) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造读取数据请求失败（内存不足）");
  }

  code = post_signed(SDK_STR("/api/v1/card-data"), body.data, 1, &data);
  db_free(&body);
  if (code != MIXRAUTH_OK) {
    json_free(data);
    return code;
  }

  v = json_get(data, SDK_STR("value"));
  ex_node = json_get(data, SDK_STR("exists"));
  if (!json_is_null(ex_node)) {
    exists = json_bool(ex_node, 0);
  } else if (!json_is_null(v)) {
    exists = 1;
  } else {
    kv_obj = json_get(data, SDK_STR("data"));
    exists = (json_get(kv_obj, key) != NULL) ? 1 : 0;
  }

  if (exists) {
    if (!json_is_null(v)) {
      val_str = json_str(v, "");
    } else {
      kv_obj = json_get(data, SDK_STR("data"));
      val_str = json_str(json_get(kv_obj, key), "");
    }
  }
  if (out_exists) *out_exists = exists;

  if (out_val) {
    size_t need = strlen(val_str) + 1;
    if (need > val_size) {
      char err_msg[128];
      out_val[0] = '\0';
      snprintf(err_msg, sizeof(err_msg), "云数据输出缓冲区不足（需要 %zu 字节，当前 %zu 字节）", need, val_size);
      json_free(data);
      return set_last(MIXRAUTH_ERR_BUFFER, err_msg);
    }
    memcpy(out_val, val_str, need);
  }
  json_free(data);
  return MIXRAUTH_OK;
}

int mixrauth_card_data_del(const char* key) {
  DynBuf   body;
  int      first = 1;
  JsonVal* data = NULL;
  int      code;

  if (!key || !key[0]) return set_last(MIXRAUTH_BAD_REQUEST, "缺少数据键名");
  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("op"), SDK_STR("del")) ||
      !jb_field_str(&body, &first, SDK_STR("key"), key) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造删除数据请求失败（内存不足）");
  }

  code = post_signed(SDK_STR("/api/v1/card-data"), body.data, 1, &data);
  db_free(&body);
  json_free(data);
  return code;
}

int mixrauth_list_resources(MixrResourceItem* out_list, int max_count, int* out_count) {
  JsonVal*       data = NULL;
  const JsonVal* arr;
  size_t         i;
  int            n = 0;
  int            code;

  if (out_count) *out_count = 0;
  code = post_signed(SDK_STR("/api/v1/resources"), "{}", 1, &data);
  if (code != MIXRAUTH_OK) {
    json_free(data);
    return code;
  }
  arr = json_get(data, SDK_STR("resources"));
  if (arr && arr->type == JSON_ARRAY && out_list && max_count > 0) {
    for (i = 0; i < arr->arr_len && n < max_count; ++i) {
      const JsonVal*    r = arr->arr[i];
      MixrResourceItem* item = &out_list[n++];
      memset(item, 0, sizeof(*item));
      copy_str(item->name, sizeof(item->name), json_str(json_get(r, SDK_STR("name")), ""));
      copy_str(item->filename, sizeof(item->filename), json_str(json_get(r, SDK_STR("filename")), ""));
      item->size = json_i64(json_get(r, SDK_STR("size")), 0);
      copy_str(item->md5, sizeof(item->md5), json_str(json_get(r, SDK_STR("md5")), ""));
      copy_str(item->sha256, sizeof(item->sha256), json_str(json_get(r, SDK_STR("sha256")), ""));
      copy_str(item->content_type, sizeof(item->content_type), json_str(json_get(r, SDK_STR("content_type")), ""));
      copy_str(item->remark, sizeof(item->remark), json_str(json_get(r, SDK_STR("remark")), ""));
      item->updated_at = json_i64(json_get(r, SDK_STR("updated_at")), 0);
    }
  }
  json_free(data);
  if (out_count) *out_count = n;
  return MIXRAUTH_OK;
}

static int file_sink(const uint8_t* data, size_t len, void* ctx) {
  HANDLE hf = (HANDLE)ctx;
  DWORD  written = 0;
  return WriteFile(hf, data, (DWORD)len, &written, NULL) && written == (DWORD)len;
}

static int mem_sink(const uint8_t* data, size_t len, void* ctx) {
  return db_append_mem((DynBuf*)ctx, data, len);
}

static int bytes_sha256_hex(const uint8_t* data, size_t len, char out_hex[65]) {
  uint8_t digest[32];
  if (!out_hex) return 0;
  out_hex[0] = '\0';
  if (len > 0 && !data) return 0;
  sha256_bytes(data, len, digest);
  bytes_to_hex(digest, 32, out_hex);
  return 1;
}

static volatile LONG64 g_tmp_file_seq = 0;

static int download_file_ex(
    const char*          url,
    const char*          save_path,
    const char*          expected_sha256,
    const char*          expected_md5,
    int                  require_hash,
    int64_t              max_bytes,
    int                  allow_redirect,
    MixrProgressCallback on_progress,
    void*                userdata) {
  SdkState*       st = state_get();
  HttpSessionRef* sess_ref = NULL;
  wchar_t*        wpath = NULL;
  wchar_t*        wtmp = NULL;
  size_t          wpath_len;
  HANDLE          hf = INVALID_HANDLE_VALUE;
  int             attempt;
  int             timeout_ms;
  char            srv_md5[65];
  char            srv_sha256[65];
  char            err[256];
  char            want_sha[65];
  char            want_md5[65];
  char            actual_sha[65];
  char            actual_md5[33];
  char*           tmp_u8 = NULL;

  if (!url || !url[0] || !save_path || !save_path[0]) {
    return set_last(MIXRAUTH_BAD_REQUEST, "下载地址与保存路径不能为空");
  }
  wpath = utf8_to_wide(save_path);
  if (!wpath) return set_last(MIXRAUTH_ERR_IO, "路径编码失败");

  /* 先写入同目录唯一临时文件（原子序号防 15ms 时钟粒度冲突），完整下载并通过哈希校验后再原子替换目标文件 */
  wpath_len = wcslen(wpath);
  wtmp = (wchar_t*)calloc(wpath_len + 96, sizeof(wchar_t));
  if (!wtmp) {
    free(wpath);
    return set_last(MIXRAUTH_ERR_IO, "内存不足");
  }
  for (attempt = 0; attempt < 8; ++attempt) {
    LONG64 seq = InterlockedIncrement64(&g_tmp_file_seq);
    swprintf(
        wtmp,
        wpath_len + 96,
        SDK_WSTR(L"%ls.dl_%lu_%llu_%lld.tmp"),
        wpath,
        (unsigned long)GetCurrentProcessId(),
        (unsigned long long)sdk_mono_ms(),
        (long long)seq);
    hf = CreateFileW(wtmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf != INVALID_HANDLE_VALUE) break;
    if (GetLastError() != ERROR_FILE_EXISTS) break;
  }
  if (hf == INVALID_HANDLE_VALUE) {
    free(wtmp);
    free(wpath);
    return set_last(MIXRAUTH_ERR_IO, "无法创建临时下载文件");
  }

  timeout_ms = 15000;
  EnterCriticalSection(&st->mu);
  {
    SdkCoreVault v;
    if (vault_open_locked(st, &v) && v.timeout_ms > 0) {
      timeout_ms = v.timeout_ms;
    }
    SecureZeroMemory(&v, sizeof(v));
  }
  LeaveCriticalSection(&st->mu);

  sess_ref = http_session_acquire(st);
  if (!sess_ref) {
    CloseHandle(hf);
    DeleteFileW(wtmp);
    free(wtmp);
    free(wpath);
    return set_last(MIXRAUTH_ERR_NETWORK, "初始化网络会话失败");
  }

  if (!http_download_stream(
          sess_ref->handle, url, timeout_ms, max_bytes, allow_redirect, file_sink, hf, on_progress, userdata, srv_md5, srv_sha256, err)) {
    http_session_release(sess_ref);
    CloseHandle(hf);
    DeleteFileW(wtmp);
    free(wtmp);
    free(wpath);
    return set_last(MIXRAUTH_ERR_NETWORK, err);
  }
  http_session_release(sess_ref);
  CloseHandle(hf);

  /* 资源下载（require_hash=1）仅认已验签的预期摘要；通用下载（require_hash=0）优先调用方摘要，无则按 SHA-256 > MD5 校验响应头 */
  if (require_hash) {
    copy_str(want_sha, sizeof(want_sha), (expected_sha256 && expected_sha256[0]) ? expected_sha256 : "");
    copy_str(want_md5, sizeof(want_md5), (expected_md5 && expected_md5[0]) ? expected_md5 : "");
  } else if (expected_sha256 && expected_sha256[0]) {
    copy_str(want_sha, sizeof(want_sha), expected_sha256);
    want_md5[0] = '\0';
  } else if (expected_md5 && expected_md5[0]) {
    want_sha[0] = '\0';
    copy_str(want_md5, sizeof(want_md5), expected_md5);
  } else {
    copy_str(want_sha, sizeof(want_sha), srv_sha256);
    copy_str(want_md5, sizeof(want_md5), srv_sha256[0] ? "" : srv_md5);
  }
  to_lower_ascii(want_sha);
  to_lower_ascii(want_md5);

  if (require_hash && !want_sha[0] && !want_md5[0]) {
    DeleteFileW(wtmp);
    free(wtmp);
    free(wpath);
    return set_last(MIXRAUTH_ERR_HASH, SDK_STR("数据验证失败"));
  }

  tmp_u8 = wide_to_utf8(wtmp);
  if (want_sha[0]) {
    if (!tmp_u8 || !mixrauth_file_sha256(tmp_u8, actual_sha) || strcmp(actual_sha, want_sha) != 0) {
      free(tmp_u8);
      DeleteFileW(wtmp);
      free(wtmp);
      free(wpath);
      return set_last(MIXRAUTH_ERR_HASH, SDK_STR("数据验证失败"));
    }
  } else if (want_md5[0]) {
    if (!tmp_u8 || !mixrauth_file_md5(tmp_u8, actual_md5) || strcmp(actual_md5, want_md5) != 0) {
      free(tmp_u8);
      DeleteFileW(wtmp);
      free(wtmp);
      free(wpath);
      return set_last(MIXRAUTH_ERR_HASH, SDK_STR("数据验证失败"));
    }
  }
  free(tmp_u8);

  if (!MoveFileExW(wtmp, wpath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(wtmp);
    free(wtmp);
    free(wpath);
    return set_last(MIXRAUTH_ERR_IO, "写入目标文件失败");
  }
  free(wtmp);
  free(wpath);
  return set_last(MIXRAUTH_OK, "下载完成");
}

static int download_mem_ex(
    const char*          url,
    uint8_t**            out_data,
    size_t*              out_len,
    const char*          expected_sha256,
    const char*          expected_md5,
    int                  require_hash,
    int64_t              max_bytes,
    int                  allow_redirect,
    MixrProgressCallback on_progress,
    void*                userdata) {
  SdkState*       st = state_get();
  HttpSessionRef* sess_ref = NULL;
  DynBuf          buf;
  int             timeout_ms;
  char            srv_md5[65];
  char            srv_sha256[65];
  char            err[256];
  char            want_sha[65];
  char            want_md5[65];
  char            actual_sha[65];
  char            actual_md5[33];
  int64_t         cap = (max_bytes >= 0 && max_bytes <= MIXRAUTH_MAX_MEM_DOWNLOAD_BYTES)
                            ? max_bytes
                            : MIXRAUTH_MAX_MEM_DOWNLOAD_BYTES;

  if (!url || !url[0] || !out_data || !out_len) {
    return set_last(MIXRAUTH_BAD_REQUEST, "参数不能为空");
  }
  *out_data = NULL;
  *out_len = 0;

  timeout_ms = 15000;
  EnterCriticalSection(&st->mu);
  {
    SdkCoreVault v;
    if (vault_open_locked(st, &v) && v.timeout_ms > 0) {
      timeout_ms = v.timeout_ms;
    }
    SecureZeroMemory(&v, sizeof(v));
  }
  LeaveCriticalSection(&st->mu);

  sess_ref = http_session_acquire(st);
  if (!sess_ref) {
    return set_last(MIXRAUTH_ERR_NETWORK, "初始化网络会话失败");
  }

  db_init(&buf);
  if (!http_download_stream(
          sess_ref->handle, url, timeout_ms, cap, allow_redirect, mem_sink, &buf, on_progress, userdata, srv_md5, srv_sha256, err)) {
    http_session_release(sess_ref);
    db_free(&buf);
    return set_last(MIXRAUTH_ERR_NETWORK, err);
  }
  http_session_release(sess_ref);

  if (require_hash) {
    copy_str(want_sha, sizeof(want_sha), (expected_sha256 && expected_sha256[0]) ? expected_sha256 : "");
    copy_str(want_md5, sizeof(want_md5), (expected_md5 && expected_md5[0]) ? expected_md5 : "");
  } else if (expected_sha256 && expected_sha256[0]) {
    copy_str(want_sha, sizeof(want_sha), expected_sha256);
    want_md5[0] = '\0';
  } else if (expected_md5 && expected_md5[0]) {
    want_sha[0] = '\0';
    copy_str(want_md5, sizeof(want_md5), expected_md5);
  } else {
    copy_str(want_sha, sizeof(want_sha), srv_sha256);
    copy_str(want_md5, sizeof(want_md5), srv_sha256[0] ? "" : srv_md5);
  }
  to_lower_ascii(want_sha);
  to_lower_ascii(want_md5);

  if (require_hash && !want_sha[0] && !want_md5[0]) {
    db_free(&buf);
    return set_last(MIXRAUTH_ERR_HASH, SDK_STR("数据验证失败"));
  }

  if (want_sha[0]) {
    if (!bytes_sha256_hex((const uint8_t*)(buf.data ? buf.data : ""), buf.len, actual_sha) || strcmp(actual_sha, want_sha) != 0) {
      db_free(&buf);
      return set_last(MIXRAUTH_ERR_HASH, SDK_STR("数据验证失败"));
    }
  } else if (want_md5[0]) {
    if (!mixrauth_bytes_md5((const uint8_t*)(buf.data ? buf.data : ""), buf.len, actual_md5) || strcmp(actual_md5, want_md5) != 0) {
      db_free(&buf);
      return set_last(MIXRAUTH_ERR_HASH, SDK_STR("数据验证失败"));
    }
  }

  /* 即使是 0 字节文件也分配 1 字节返回非 NULL 指针，避免调用方误判 */
  if (!buf.data) {
    buf.data = (char*)calloc(1, 1);
    if (!buf.data) return set_last(MIXRAUTH_ERR_BUFFER, "内存不足");
  }
  *out_data = (uint8_t*)buf.data;
  *out_len = buf.len;
  return set_last(MIXRAUTH_OK, "下载完成");
}

int mixrauth_download_file(
    const char*          url,
    const char*          save_path,
    const char*          expected_md5,
    MixrProgressCallback on_progress,
    void*                userdata) {
  return download_file_ex(url, save_path, NULL, expected_md5, 0, -1, 1, on_progress, userdata);
}

int mixrauth_download_mem(
    const char*          url,
    uint8_t**            out_data,
    size_t*              out_len,
    const char*          expected_md5,
    MixrProgressCallback on_progress,
    void*                userdata) {
  return download_mem_ex(url, out_data, out_len, NULL, expected_md5, 0, MIXRAUTH_MAX_MEM_DOWNLOAD_BYTES, 1, on_progress, userdata);
}

int mixrauth_download_resource(
    const char*          name,
    const char*          save_path,
    MixrProgressCallback on_progress,
    void*                userdata) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  DynBuf       body;
  int          first = 1;
  JsonVal*     tok = NULL;
  int          code;
  char         base[512];
  char         url[2048];
  char         md5[65];
  char         sha256[65];
  int64_t      size;

  if (!name || !name[0]) return set_last(MIXRAUTH_BAD_REQUEST, "缺少资源名");
  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("name"), name) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造资源请求失败（内存不足）");
  }

  code = post_signed(SDK_STR("/api/v1/resource-token"), body.data, 1, &tok);
  db_free(&body);
  if (code != MIXRAUTH_OK) {
    json_free(tok);
    return code;
  }

  base[0] = '\0';
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    copy_str(base, sizeof(base), v.server_url);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  if (!resolve_download_url(base, json_str(json_get(tok, SDK_STR("url")), ""), url, sizeof(url))) {
    json_free(tok);
    return set_last(MIXRAUTH_BAD_REQUEST, "下载地址无效或过长");
  }
  copy_str(md5, sizeof(md5), json_str(json_get(tok, SDK_STR("md5")), ""));
  copy_str(sha256, sizeof(sha256), json_str(json_get(tok, SDK_STR("sha256")), ""));
  size = json_i64(json_get(tok, SDK_STR("size")), -1);
  json_free(tok);
  return download_file_ex(url, save_path, sha256, md5, 1, size >= 0 ? size : -1, 0, on_progress, userdata);
}

int mixrauth_download_resource_mem(
    const char*          name,
    uint8_t**            out_data,
    size_t*              out_len,
    MixrProgressCallback on_progress,
    void*                userdata) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  DynBuf       body;
  int          first = 1;
  JsonVal*     tok = NULL;
  int          code;
  char         base[512];
  char         url[2048];
  char         md5[65];
  char         sha256[65];
  int64_t      size;
  int64_t      cap;

  if (!name || !name[0]) return set_last(MIXRAUTH_BAD_REQUEST, "缺少资源名");
  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("name"), name) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造资源请求失败（内存不足）");
  }

  code = post_signed(SDK_STR("/api/v1/resource-token"), body.data, 1, &tok);
  db_free(&body);
  if (code != MIXRAUTH_OK) {
    json_free(tok);
    return code;
  }

  base[0] = '\0';
  EnterCriticalSection(&st->mu);
  if (vault_open_locked(st, &v)) {
    copy_str(base, sizeof(base), v.server_url);
  }
  SecureZeroMemory(&v, sizeof(v));
  LeaveCriticalSection(&st->mu);

  if (!resolve_download_url(base, json_str(json_get(tok, SDK_STR("url")), ""), url, sizeof(url))) {
    json_free(tok);
    return set_last(MIXRAUTH_BAD_REQUEST, "下载地址无效或过长");
  }
  copy_str(md5, sizeof(md5), json_str(json_get(tok, SDK_STR("md5")), ""));
  copy_str(sha256, sizeof(sha256), json_str(json_get(tok, SDK_STR("sha256")), ""));
  size = json_i64(json_get(tok, SDK_STR("size")), -1);
  json_free(tok);
  if (size > MIXRAUTH_MAX_MEM_DOWNLOAD_BYTES) {
    return set_last(MIXRAUTH_ERR_BUFFER, "资源超过内存下载大小上限，请改用磁盘下载");
  }
  cap = (size >= 0) ? size : MIXRAUTH_MAX_MEM_DOWNLOAD_BYTES;
  return download_mem_ex(url, out_data, out_len, sha256, md5, 1, cap, 0, on_progress, userdata);
}

void mixrauth_free(void* ptr) {
  free(ptr);
}

int mixrauth_report(const char* type, const char* reason, const char* detail, int ban_card) {
  SdkState*    st = state_get();
  SdkCoreVault v;
  DynBuf       body;
  int          first = 1;
  JsonVal*     data = NULL;
  uint64_t     req_gen = 0;
  int          code;
  int          banned = 0;

  db_init(&body);
  if (!db_append_ch(&body, '{') ||
      !jb_field_str(&body, &first, SDK_STR("type"), (type && type[0]) ? type : SDK_STR("warn")) ||
      !jb_field_str(&body, &first, SDK_STR("reason"), reason ? reason : "") ||
      (detail && detail[0] && !jb_field_str(&body, &first, SDK_STR("detail"), detail)) ||
      (ban_card && !jb_field_bool(&body, &first, SDK_STR("ban_card"), 1)) ||
      !db_append_ch(&body, '}')) {
    db_free(&body);
    return set_last(MIXRAUTH_ERR_BUFFER, "构造上报请求失败（内存不足）");
  }

  code = post_signed_gen(SDK_STR("/api/v1/report"), body.data, 1, &data, &req_gen);
  db_free(&body);
  if (code == MIXRAUTH_OK && data) {
    banned = json_bool(json_get(data, SDK_STR("banned")), 0);
  }
  json_free(data);

  /* 若服务端已按策略封禁当前卡密，同步停止后台心跳并清理本地会话 */
  if (banned) {
    mixrauth_stop_heartbeat();
    EnterCriticalSection(&st->mu);
    if (vault_open_locked(st, &v) && v.session_gen == req_gen) {
      state_invalidate_vault_locked(st, &v);
    }
    SecureZeroMemory(&v, sizeof(v));
    LeaveCriticalSection(&st->mu);
  }
  return code;
}

/* ==================== 本地格式化 / 摘要 ==================== */

const char* mixrauth_format_duration(int64_t seconds, char* out_buf, size_t buf_size) {
  int64_t days;
  int64_t hours;
  int64_t mins;
  if (!out_buf || buf_size == 0) return "";
  if (seconds < 0) {
    copy_str(out_buf, buf_size, "永久");
    return out_buf;
  }
  if (seconds == 0) {
    copy_str(out_buf, buf_size, "已到期");
    return out_buf;
  }
  days = seconds / 86400;
  hours = (seconds % 86400) / 3600;
  mins = (seconds % 3600) / 60;
  if (days > 0) {
    if (hours > 0) snprintf(out_buf, buf_size, "%lld天 %lld小时", (long long)days, (long long)hours);
    else snprintf(out_buf, buf_size, "%lld天", (long long)days);
  } else if (hours > 0) {
    if (mins > 0) snprintf(out_buf, buf_size, "%lld小时 %lld分", (long long)hours, (long long)mins);
    else snprintf(out_buf, buf_size, "%lld小时", (long long)hours);
  } else if (mins > 0) {
    snprintf(out_buf, buf_size, "%lld分钟", (long long)mins);
  } else {
    snprintf(out_buf, buf_size, "%lld秒", (long long)seconds);
  }
  return out_buf;
}

const char* mixrauth_format_time(int64_t ms_timestamp, char* out_buf, size_t buf_size) {
  time_t    t;
  struct tm tm_buf;
  if (!out_buf || buf_size == 0) return "";
  if (ms_timestamp <= 0) {
    copy_str(out_buf, buf_size, "永久");
    return out_buf;
  }
  t = (time_t)(ms_timestamp / 1000);
  if (localtime_s(&tm_buf, &t) != 0) {
    snprintf(out_buf, buf_size, "%lld", (long long)ms_timestamp);
    return out_buf;
  }
  snprintf(
      out_buf,
      buf_size,
      "%04d-%02d-%02d %02d:%02d:%02d",
      tm_buf.tm_year + 1900,
      tm_buf.tm_mon + 1,
      tm_buf.tm_mday,
      tm_buf.tm_hour,
      tm_buf.tm_min,
      tm_buf.tm_sec);
  return out_buf;
}

int mixrauth_file_sha256(const char* path, char out_hex[65]) {
  if (!out_hex) return 0;
  out_hex[0] = '\0';
  if (!path || !path[0]) return 0;
  return sha256_file_hex(path, out_hex);
}

int mixrauth_self_sha256(char out_hex[65]) {
  DWORD    cap = 512;
  wchar_t* wbuf = NULL;
  char*    u8 = NULL;
  int      ok = 0;

  if (!out_hex) return 0;
  out_hex[0] = '\0';

  while (cap <= 32768u) {
    DWORD n;
    wbuf = (wchar_t*)malloc((size_t)cap * sizeof(wchar_t));
    if (!wbuf) return 0;
    n = GetModuleFileNameW(NULL, wbuf, cap);
    if (n == 0) {
      free(wbuf);
      return 0;
    }
    if (n < cap) break;
    free(wbuf);
    wbuf = NULL;
    cap *= 2;
  }
  if (!wbuf) return 0;

  u8 = wide_to_utf8(wbuf);
  free(wbuf);
  if (!u8) return 0;
  ok = mixrauth_file_sha256(u8, out_hex);
  free(u8);
  return ok;
}

int mixrauth_file_md5(const char* path, char out_hex[33]) {
  if (!out_hex) return 0;
  out_hex[0] = '\0';
  if (!path || !path[0]) return 0;
  return cng_hash_file(SDK_WSTR(L"MD5"), path, out_hex, 33);
}

int mixrauth_bytes_md5(const uint8_t* data, size_t len, char out_hex[33]) {
  uint8_t digest[16];
  DWORD   dlen = 0;
  if (!out_hex) return 0;
  out_hex[0] = '\0';
  if (len > 0 && !data) return 0;
  if (!cng_hash(SDK_WSTR(L"MD5"), data, len, digest, sizeof(digest), &dlen) || dlen != 16) return 0;
  bytes_to_hex(digest, 16, out_hex);
  return 1;
}

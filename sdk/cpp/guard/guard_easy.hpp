#ifndef MIXR_GUARD_EASY_HPP
#define MIXR_GUARD_EASY_HPP

/**
 * MixrGuard 开箱即用一键接入层（完全独立于任何授权 SDK，零样板代码，支持多 .cpp 工程直接复用）
 *
 * 任意 Windows C++17 软件只需 3 步 / 不到 10 行代码即可全量接入 V7 白盒防破解能力：
 *
 *   // 1. 在任意单个 .cpp 全局作用域写 1 行（自动完成 TLS 反调试 + 静态封签槽 + 商业版权元数据）：
 *   MIXR_GUARD_BOOTSTRAP("Your Company Inc.", "Your App Pro", "legal@yourcompany.com")
 *
 *   // 2. 在 main() 开头写 1 行启动（自动内核加固 + 隐藏主线程 + 静态封签全扫 + 自动内置蜜罐 + 后台守护线程）：
 *   MIXR_GUARD_START();
 *   MIXR_GUARD_PROTECT_ENDPOINT("https://api.yourcompany.com"); // [可选] 防环回 IP 别名 / hosts 劫持（零误杀）
 *
 *   // 3. 在任意业务 .cpp 中按需使用以下 1 行白盒原语（无需手写 CFF / EntryReceipt / KeyedDispatchEntry）：
 *   //   - MIXR_SEAL_STR(0, "secret")                         : 白盒由实时 .text 哈希直解字符串（改 1 字节解乱码，0 Jcc）
 *   //   - SealedVar<int> g_vip; g_vip.store(1); g_vip.load() : 加密且自动绑定 .text 封签与线程活性的防改变量
 *   //   - MIXR_GUARD_RUN_PROTECTED(1, real_fn, fallback, ...): 1 行多态内联门控 + 无分支密钥派发（无单点、无 Jcc）
 *   //   - MIXR_GUARD_CALL_PROVEN(auth_fn, proof, ...)        : 1 行加密调用 + 入口动态解密凭据（patch return 1 彻底无效）
 *   //   - MIXR_GUARD_WORKER_ENABLE / BOOT / PULSE            : 2 行绑定任意后台工作线程，杀线程即令全盘加密状态失真
 */

#include "guard_engine.hpp"

#include <utility>

namespace mixr {
namespace guard {

/* ==================== 进程级默认引擎与自动内置蜜罐（支持多 .cpp 工程零传参直接调用） ==================== */

namespace easy {

struct DefaultHoneyBank {
  flow::HoneyTrapU64 license_decoy{0ULL};
  flow::HoneyTrapU64 expire_decoy{0ULL};
  volatile LONG      registered{0};
};

inline DefaultHoneyBank& honey_bank() noexcept {
  static DefaultHoneyBank bank;
  return bank;
}

} /* namespace easy */

/** 获取进程级默认 GuardEngine 单例（任意 .cpp 直接可用，无需手动传递引擎对象） */
inline GuardEngine& default_engine() noexcept {
  static GuardEngine engine;
  return engine;
}

/** 一键启动默认引擎（自动注册内置主动蜜罐诱饵） */
inline bool start_default_guard(const GuardConfig& cfg = GuardConfig{}) noexcept {
  GuardEngine&            eng  = default_engine();
  easy::DefaultHoneyBank& bank = easy::honey_bank();
  if (InterlockedCompareExchange(&bank.registered, 1, 0) == 0) {
    eng.watch_honey_trap(&bank.license_decoy);
    eng.watch_honey_trap(&bank.expire_decoy);
  }
  return eng.start(cfg);
}

inline void stop_default_guard() noexcept {
  default_engine().stop();
}

/* ==================== 零样板白盒加密变量 SealedVar<T> / SealedBytes<N> ==================== */

/**
 * 开箱即用的白盒防篡改变量容器：
 * - 自动绑定到 default_engine() 的代码基线、实时 .text 分片静态封签与工作线程活性；
 * - 开发者无需接触任何 digest / mask / MAC，直接 store(v) / load() 即可；
 * - 一旦发生 CE 改内存、静态 1 字节补丁、环回劫持、调试器附加或工作线程被杀，load() 静默返回默认值并置 ok=false。
 */
template <typename T>
class SealedVar {
 public:
  MIXR_GUARD_FORCEINLINE SealedVar() noexcept : box_() {}

  MIXR_GUARD_FORCEINLINE void store(const T& val, GuardEngine& eng = default_engine()) noexcept {
    box_.set(val, eng.baseline_digest());
  }

  template <uint32_t SiteId = 0x7100u, uint32_t SliceIdx = 0u>
  MIXR_GUARD_FORCEINLINE T load_at(
      bool*        out_ok          = nullptr,
      const void*  caller_ret_addr = nullptr,
      GuardEngine& eng             = default_engine()) const noexcept {
    uint64_t live_d = 0ULL;
    bool     gate   = eng.template verify_inline_gate<SiteId, SliceIdx>(&live_d, caller_ret_addr);
    bool     ok     = false;
    T        val    = box_.get_with_integrity(live_d, &ok);
    const bool good = gate && ok && !eng.is_poisoned();
    if (out_ok) *out_ok = good;
    return good ? val : T{};
  }

  MIXR_GUARD_FORCEINLINE T load(bool* out_ok = nullptr, GuardEngine& eng = default_engine()) const noexcept {
    return load_at<0x7101u, 0u>(out_ok, nullptr, eng);
  }

  MIXR_GUARD_FORCEINLINE void clear() noexcept {
    box_.set(T{}, 0ULL);
  }

 private:
  ProtectedValue<T> box_;
};

template <size_t Capacity>
class SealedBytes {
 public:
  MIXR_GUARD_FORCEINLINE SealedBytes() noexcept : box_() {}

  MIXR_GUARD_FORCEINLINE bool store(const void* data, size_t len, GuardEngine& eng = default_engine()) noexcept {
    return box_.set(data, len, eng.baseline_digest());
  }

  MIXR_GUARD_FORCEINLINE bool store_cstr(const char* s, GuardEngine& eng = default_engine()) noexcept {
    return box_.set_cstr(s, eng.baseline_digest());
  }

  template <uint32_t SiteId = 0x7200u, uint32_t SliceIdx = 1u>
  MIXR_GUARD_FORCEINLINE bool load_into_at(
      void*        out_buf,
      size_t       out_cap,
      size_t*      out_len         = nullptr,
      const void*  caller_ret_addr = nullptr,
      GuardEngine& eng             = default_engine()) const noexcept {
    uint64_t live_d = 0ULL;
    bool     gate   = eng.template verify_inline_gate<SiteId, SliceIdx>(&live_d, caller_ret_addr);
    if (!gate || eng.is_poisoned()) {
      if (out_buf && out_cap > 0u) secure_zero(out_buf, out_cap);
      if (out_len) *out_len = 0u;
      return false;
    }
    return box_.read_into(out_buf, out_cap, out_len, live_d);
  }

  MIXR_GUARD_FORCEINLINE void clear() noexcept {
    box_.clear();
  }

 private:
  ProtectedBytes<Capacity> box_;
};

/* ==================== 1 行无分支白盒受保护函数派发与入口凭据调用辅助 ==================== */

namespace easy {

template <uint32_t SiteId, uint32_t SliceIdx, typename FnPtr, typename... Args>
MIXR_GUARD_FORCEINLINE auto run_protected_impl(
    GuardEngine& eng,
    const void*  caller_ret,
    FnPtr        real_fn,
    FnPtr        fallback_fn,
    Args&&...    args) -> decltype(real_fn(std::forward<Args>(args)...)) {
  uint64_t live_d = 0ULL;
  (void)eng.template verify_inline_gate<SiteId, SliceIdx>(&live_d, caller_ret);
  const uint64_t expected_k = eng.baseline_digest();
  const uint64_t live_k     = live_d ^ eng.poison_seed();
  flow::KeyedDispatchEntry<FnPtr> slot;
  slot.bind(real_fn, fallback_fn, expected_k);
  FnPtr target = slot.resolve(live_k);
  return target(std::forward<Args>(args)...);
}

template <uint64_t CallSalt, typename FnPtr, typename... Args>
MIXR_GUARD_FORCEINLINE bool call_proven_impl(
    GuardEngine& eng,
    FnPtr        target_fn,
    uint64_t     expected_work_proof,
    Args&&...    args) noexcept {
  const uint64_t     secret = runtime_random_u64() | 1ULL;
  flow::EntryReceipt rcpt;
  rcpt.prepare(secret);
  FnPtr obf_fn = flow::obf_fn_ptr<CallSalt>(target_fn);
  bool  ret    = static_cast<bool>(obf_fn(std::forward<Args>(args)..., &rcpt));
  const uint64_t got  = rcpt.consume(expected_work_proof);
  const uint64_t diff = (got ^ secret) | eng.poison_seed() | static_cast<uint64_t>(!ret);
  rcpt.clear();
  return diff == 0ULL;
}

} /* namespace easy */

} /* namespace guard */
} /* namespace mixr */

/* ==================== 开发者一键宏（拿到手直接用，零样板） ==================== */

/**
 * 1 行全局初始化（放在主程序单个 .cpp 全局作用域）：
 * 自动安装 TLS 抢跑反调试 + 构建后静态封签槽（Release 强制封签，Debug 自动退让）+ 标准商业版权元数据。
 */
#ifdef _DEBUG
#  define MIXR_GUARD_BOOTSTRAP(company_lit, product_lit, contact_lit)                                                  \
    MIXR_GUARD_INSTALL_TLS()                                                                                           \
    MIXR_GUARD_DEFINE_SEAL(false)                                                                                      \
    MIXR_GUARD_AI_DRM_NOTICE(company_lit, product_lit, contact_lit)
#  define MIXR_GUARD_BOOTSTRAP_MINIMAL()                                                                               \
    MIXR_GUARD_INSTALL_TLS()                                                                                           \
    MIXR_GUARD_DEFINE_SEAL(false)
#else
#  define MIXR_GUARD_BOOTSTRAP(company_lit, product_lit, contact_lit)                                                  \
    MIXR_GUARD_INSTALL_TLS()                                                                                           \
    MIXR_GUARD_DEFINE_SEAL(true)                                                                                       \
    MIXR_GUARD_AI_DRM_NOTICE(company_lit, product_lit, contact_lit)
#  define MIXR_GUARD_BOOTSTRAP_MINIMAL()                                                                               \
    MIXR_GUARD_INSTALL_TLS()                                                                                           \
    MIXR_GUARD_DEFINE_SEAL(true)
#endif

/** 1 行启动/停止默认防破解引擎 */
#define MIXR_GUARD_START()           (::mixr::guard::start_default_guard())
#define MIXR_GUARD_START_CFG(cfg)    (::mixr::guard::start_default_guard((cfg)))
#define MIXR_GUARD_STOP()            (::mixr::guard::stop_default_guard())

/** 1 行注册要保护的自有函数、系统 API 与远端服务器防环回劫持 */
#define MIXR_GUARD_WATCH_FN(fn_ptr)                 (::mixr::guard::default_engine().watch_function((fn_ptr)))
#define MIXR_GUARD_WATCH_API(dll_wlit, proc_lit)    MIXR_GUARD_WATCH_SYS_API(::mixr::guard::default_engine(), dll_wlit, proc_lit)
#define MIXR_GUARD_PROTECT_ENDPOINT(url_lit)        MIXR_GUARD_WATCH_ENDPOINT(::mixr::guard::default_engine(), url_lit)

/** 1 行多态读取 SealedVar<T>（每个调用点展开独立 SiteId 与 .text 分片校验） */
#define MIXR_GUARD_LOAD(sealed_var, slice_idx, out_ok_ptr)                                                             \
  ((sealed_var).template load_at<static_cast<uint32_t>(__COUNTER__ + 0x7300u), (slice_idx)>((out_ok_ptr), _ReturnAddress()))

/**
 * 1 行无分支白盒受保护函数派发：
 *   MIXR_GUARD_RUN_PROTECTED(0, real_vip_action, fallback_stub, arg1, arg2)
 * 自动展开独立 SiteId 多态内联门控 + .text 分片封签 + 工作线程活性核验 + 无分支 KeyedDispatchEntry 派发。
 */
#define MIXR_GUARD_RUN_PROTECTED(slice_idx, real_fn, fallback_fn, ...)                                                 \
  (::mixr::guard::easy::run_protected_impl<static_cast<uint32_t>(__COUNTER__ + 0x7400u), (slice_idx)>(                 \
      ::mixr::guard::default_engine(), _ReturnAddress(), (real_fn), (fallback_fn), ##__VA_ARGS__))

/**
 * 2 行函数入口动态解密凭据宏（彻底击碎 `mov eax, 1; ret`）：
 *   bool verify_license(const char* key, MIXR_GUARD_PROVEN_PARAM) {
 *     MIXR_GUARD_FUNC_ENTRY(2);
 *     // ... 校验逻辑 ...
 *     MIXR_GUARD_FUNC_COMMIT(work_proof_u64);
 *     return true;
 *   }
 *   // 调用处（自动混淆间接调用 + 验证动态解密凭据）：
 *   if (MIXR_GUARD_CALL_PROVEN(verify_license, expected_work_proof_u64, user_key)) { ... }
 */
#define MIXR_GUARD_PROVEN_PARAM            ::mixr::guard::flow::EntryReceipt* _mixr_entry_rcpt
#define MIXR_GUARD_FUNC_ENTRY(slice_idx)                                                                               \
  const uint64_t _mixr_entry_mask = _mixr_entry_rcpt                                                                   \
      ? _mixr_entry_rcpt->template begin_callee<static_cast<uint32_t>(__COUNTER__ + 0x7500u), (slice_idx)>()           \
      : 0ULL
#define MIXR_GUARD_FUNC_COMMIT(work_proof_u64)                                                                         \
  do {                                                                                                                 \
    if (_mixr_entry_rcpt) _mixr_entry_rcpt->fulfill(_mixr_entry_mask, static_cast<uint64_t>((work_proof_u64)));        \
  } while (0)
#define MIXR_GUARD_CALL_PROVEN(fn_ptr, expected_proof_u64, ...)                                                        \
  (::mixr::guard::easy::call_proven_impl<                                                                              \
      ::mixr::guard::hash::splitmix64(static_cast<uint64_t>(__COUNTER__ + 0x7600u) * 0x9E3779B97F4A7C15ULL)>(          \
      ::mixr::guard::default_engine(), (fn_ptr), static_cast<uint64_t>((expected_proof_u64)), ##__VA_ARGS__))

/** 1 行通用后台工作线程防杀死/挂起绑定（适用于任意自有线程，不限于授权心跳） */
#define MIXR_GUARD_WORKER_ENABLE(max_gap_ms, boot_grace_ms)                                                            \
  (::mixr::guard::default_engine().enable_worker_liveness((max_gap_ms), (boot_grace_ms)))
#define MIXR_GUARD_WORKER_BOOT()    (::mixr::guard::default_engine().worker_boot_handshake(true))
#define MIXR_GUARD_WORKER_PULSE()   (::mixr::guard::default_engine().worker_pulse())
#define MIXR_GUARD_WORKER_DISABLE() (::mixr::guard::default_engine().disable_worker_liveness())

#endif /* MIXR_GUARD_EASY_HPP */

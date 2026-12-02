#ifndef MIXR_GUARD_ENGINE_HPP
#define MIXR_GUARD_ENGINE_HPP

/**
 * MixrGuard 开箱即用通用防破解运行时引擎（GuardEngine）
 *
 * 设计目标：
 *   - 100% 独立于任何授权 SDK（零 mixrauth / WinHTTP / BCrypt / 第三方库依赖）；
 *   - 任意 Windows C++17 软件（控制台 / Win32 / Qt / ImGui / 游戏 / 商业客户端）只需包含
 *     `#include "guard/mixrguard.hpp"`，即可用 5~10 行代码获得全套商业级运行时防破解能力：
 *       1. 可选 1 行 `MIXR_GUARD_INSTALL_TLS()`：自动注册 main() 前 TLS 反调试探针，并内置防 PE 头清零 TLS 目录证明；
 *       2. `start(cfg)` 一键完成：内核进程加固 + 主线程隐藏 + TLS 证明核验 + 隐藏后台守护线程（动态解析 CreateThread）；
 *       3. `watch_function(fn)` / `MIXR_GUARD_WATCH_SYS_API(engine, dll, proc)`：任意业务函数入口/CoW/动态代码指纹保护，
 *          以及任意系统 DLL API 的磁盘原件只读校验（API 名称密文存储，不留 .rdata 与堆明文）；
 *       4. 双向线程存活互锁：`enable_peer_watchdog()` + `peer_ping()`，守护线程与宿主业务/心跳线程互相盯防，
 *          挂起或 patch 任意一方都会被另一方和主门控立刻捕获；
 *       5. `MIXR_GUARD_GATE(engine, &live_digest)`：业务关键路径一行门控，融合调用者来源、全 .text CoW、
 *          全线程硬件断点、双时钟防变速、AI-MCP 管道审计与随机延迟静默处置。
 */

#include "guard_common.hpp"
#include "obf_string.hpp"
#include "api_resolver.hpp"
#include "opaque_mba.hpp"
#include "protected_mem.hpp"
#include "process_hardening.hpp"
#include "anti_debug.hpp"
#include "anti_hook.hpp"
#include "anti_tooling.hpp"

#include <new>

namespace mixr {
namespace guard {

/* ==================== 全局 TLS 启动抢跑与防 PE 头清零证明槽位 ==================== */

namespace detail {

constexpr uint64_t kEngineTlsProofSalt = 0x7B3E91C4D5A208F6ULL;

struct TlsProofState {
  volatile uint32_t early_flags;
  volatile uint64_t ran_proof;
  volatile LONG     installed;
};

inline TlsProofState& tls_proof_state() noexcept {
  static TlsProofState s{THREAT_NONE, 0ULL, 0};
  return s;
}

inline uint64_t expected_tls_proof() noexcept {
  return hash::splitmix64(kEngineTlsProofSalt ^ static_cast<uint64_t>(GetCurrentProcessId()));
}

inline void on_engine_tls_probe(uint32_t flags) noexcept {
  TlsProofState& s = tls_proof_state();
  s.early_flags |= flags;
  s.ran_proof = expected_tls_proof();
}

struct TlsInstallMarker {
  TlsInstallMarker() noexcept {
    InterlockedExchange(&tls_proof_state().installed, 1);
  }
};

} /* namespace detail */

/* ==================== 回调签名与通用配置 ==================== */

/* 首次命中威胁时的静默告警回调（适合上报到开发者自有风控/日志/授权后端） */
using EngineThreatCallback  = void (*)(uint32_t flags, const char* reason, void* userdata);
/* 延迟处置窗口到期时的最终处置回调（如清理业务内存、提示网络断开并退出） */
using EngineEnforceCallback = void (*)(uint32_t flags, void* userdata);

struct GuardConfig {
  /* 巡检档位：默认 POLICY_BALANCED（商业软件零误杀）；可选 POLICY_STRICT / POLICY_PARANOID */
  ScanPolicy policy = POLICY_BALANCED;

  /* 触发延迟处置的威胁位掩码（默认覆盖全部硬实锤 + AI-MCP 管道 + 注入模块） */
  uint32_t enforce_mask = (THREAT_HARD_MASK | THREAT_MCP_PIPE | THREAT_INJECTED_MODULE);

  /* 内核进程加固选项（harden_on_start == true 时在 start() 自动应用） */
  bool          harden_on_start = true;
  HardenOptions harden{};

  /* 是否对调用 start() 的主线程施加 ThreadHideFromDebugger */
  bool hide_main_thread = true;

  /* 后台隐藏守护线程配置 */
  bool     enable_watchdog      = true;
  uint32_t watchdog_interval_ms = 2000u;
  uint64_t watchdog_timeout_ms  = 15000ULL;

  /* 若程序使用了 MIXR_GUARD_INSTALL_TLS()，是否强制校验 TLS 回调在 main() 前确实运行（防 PE 头清零） */
  bool verify_tls_if_installed = true;

  /* 随机延迟静默处置窗口（毫秒）：打断逆向人员与 AI Agent 的试错定位闭环 */
  uint64_t min_enforce_delay_ms = 4000ULL;
  uint64_t max_enforce_delay_ms = 10000ULL;

  /* 处置窗口到期时若未提供 on_enforce 或 on_enforce 返回后，是否自动 ExitProcess */
  bool     exit_on_enforce   = true;
  uint32_t enforce_exit_code = 2u;

  /* Debug 构建开关：默认 false 自动退让方便 VS F5 调试；单测可设为 true 强制启用 */
  bool force_in_debug = false;

  /* 开发者自定义告警与处置回调 */
  EngineThreatCallback  on_threat  = nullptr;
  EngineEnforceCallback on_enforce = nullptr;
  void*                 userdata   = nullptr;
};

/* ==================== GuardEngine：通用一站式防破解运行时引擎 ==================== */

class GuardEngine {
 public:
  static constexpr size_t kMaxWatchedFunctions = 16u;
  static constexpr size_t kMaxWatchedSysApis   = 16u;

  GuardEngine() noexcept
      : mu_inited_(false),
        started_(0),
        stopping_(0),
        enforced_(0),
        watchdog_booted_(0),
        peer_enabled_(0),
        watchdog_spawn_ms_(0ULL),
        peer_max_gap_ms_(120000ULL),
        ptr_mask_(0u),
        async_flags_(THREAT_NONE),
        stop_event_(nullptr),
        watchdog_thread_(nullptr),
        watched_fn_count_(0u),
        watched_api_count_(0u),
        fn_fp_salt_(0ULL),
        fn_fp_baseline_(0ULL),
        pending_threat_fire_(0),
        pending_threat_flags_(THREAT_NONE),
        enforcer_(nullptr),
        cfg_{} {
    InitializeCriticalSection(&mu_);
    mu_inited_ = true;
    ptr_mask_  = static_cast<uintptr_t>(runtime_random_u64());
    for (size_t i = 0; i < kMaxWatchedFunctions; ++i) {
      watched_fns_[i] = 0u;
    }
  }

  ~GuardEngine() noexcept {
    stop();
    if (mu_inited_) {
      DeleteCriticalSection(&mu_);
      mu_inited_ = false;
    }
  }

  GuardEngine(const GuardEngine&)            = delete;
  GuardEngine& operator=(const GuardEngine&) = delete;

  /**
   * 注册任意需要重点看护的函数指针（如登录校验、算法核心、收费判断、SDK 关键接口）。
   * 建议在 start() 之前注册；注册后引擎将持续校验其函数头、CoW 物理页与动态代码指纹。
   */
  bool watch_address(const void* fn_addr) noexcept {
    if (!fn_addr) return false;
    EnterCriticalSection(&mu_);
    bool ok = false;
    if (watched_fn_count_ < kMaxWatchedFunctions) {
      watched_fns_[watched_fn_count_++] = reinterpret_cast<uintptr_t>(fn_addr) ^ ptr_mask_;
      if (InterlockedCompareExchange(&started_, 0, 0) != 0) {
        fn_fp_salt_     = runtime_random_u64();
        fn_fp_baseline_ = compute_watched_fn_fp_locked(fn_fp_salt_);
      }
      ok = true;
    }
    LeaveCriticalSection(&mu_);
    return ok;
  }

  template <typename FnPtr>
  bool watch_function(FnPtr fn) noexcept {
    return watch_address(reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(fn)));
  }

  /**
   * 注册需要持续校验磁盘原件一致性的系统 DLL 导出 API（如 winhttp.dll / ws2_32.dll / d3d11.dll）。
   * 建议配合 MIXR_GUARD_WATCH_SYS_API(engine, L"dll", "Proc") 宏调用，确保编译期与运行期均无明文残留。
   */
  bool watch_system_api(const wchar_t* dll_name, const char* proc_name) noexcept {
    if (!dll_name || !dll_name[0] || !proc_name || !proc_name[0]) return false;
    EnterCriticalSection(&mu_);
    bool ok = false;
    if (watched_api_count_ < kMaxWatchedSysApis) {
      WatchedSysApi& slot = watched_apis_[watched_api_count_];
      size_t         wlen = (wcslen(dll_name) + 1u) * sizeof(wchar_t);
      if (wlen <= slot.dll_w.capacity() && slot.dll_w.set(dll_name, wlen, 0ULL) && slot.proc_a.set_cstr(proc_name, 0ULL)) {
        watched_api_count_++;
        ok = true;
      }
    }
    LeaveCriticalSection(&mu_);
    return ok;
  }

  /** 启动防破解引擎（内核加固 + 主线程隐藏 + 基线建立 + TLS 证明核验 + 隐藏后台守护线程） */
  bool start(const GuardConfig& cfg = GuardConfig{}) noexcept {
    if (InterlockedCompareExchange(&started_, 0, 0) != 0) return true;

    EnterCriticalSection(&mu_);
    cfg_ = cfg;
    InterlockedExchange(&stopping_, 0);
    InterlockedExchange(&enforced_, 0);
    InterlockedExchange(&watchdog_booted_, 0);
    InterlockedExchange(&peer_enabled_, 0);
    async_flags_ = THREAT_NONE;

    if (is_active_mode() && cfg_.harden_on_start) {
      HardenOptions hopts = cfg_.harden;
      hopts.force_in_debug = cfg_.force_in_debug;
      (void)harden_process(hopts);
    }

    uint32_t init_flags = THREAT_NONE;
    if (is_active_mode() && cfg_.hide_main_thread) {
      init_flags |= debug::hide_thread_from_debugger(GetCurrentThread(), nullptr, cfg_.force_in_debug);
    }

    guard_.init();
    fn_fp_salt_     = runtime_random_u64();
    fn_fp_baseline_ = compute_watched_fn_fp_locked(fn_fp_salt_);

    if (enforcer_) {
      delete enforcer_;
      enforcer_ = nullptr;
    }
    enforcer_ = new (std::nothrow) DelayedEnforcer(
        cfg_.min_enforce_delay_ms,
        cfg_.max_enforce_delay_ms,
        cfg_.enforce_mask,
        &GuardEngine::enforcer_threat_thunk,
        this);

    /* 录入 TLS 启动前抢跑结果，并核验 TLS 回调是否被清零 PE 头绕过 */
    detail::TlsProofState& tls = detail::tls_proof_state();
    if (tls.early_flags != THREAT_NONE) {
      init_flags |= tls.early_flags;
    }
    if (is_active_mode() && cfg_.verify_tls_if_installed && InterlockedCompareExchange(&tls.installed, 0, 0) != 0) {
      if (opaque_barrier(tls.ran_proof) != opaque_barrier(detail::expected_tls_proof())) {
        init_flags |= THREAT_CODE_TAMPER;
      }
    }
    if (enforcer_ && init_flags != THREAT_NONE) {
      enforcer_->record(init_flags);
    }

    stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (cfg_.enable_watchdog && stop_event_) {
      using PfnCreateThread = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD);
      auto pCreateThread    = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CreateThread", PfnCreateThread);
      watchdog_spawn_ms_    = kuser::interrupt_time_ms();
      watchdog_alive_ms_.set(watchdog_spawn_ms_, guard_.baseline_digest());
      watchdog_thread_ = pCreateThread ? pCreateThread(nullptr, 0u, &GuardEngine::watchdog_proc_thunk, this, 0u, nullptr) : nullptr;
      if (!watchdog_thread_ && is_active_mode() && enforcer_) {
        enforcer_->record(THREAT_THREAD_UNHIDDEN);
      }
    }

    InterlockedExchange(&started_, 1);
    LeaveCriticalSection(&mu_);
    flush_pending_threat_callback();
    return true;
  }

  /** 安全停止后台守护线程并清理所有敏感状态 */
  void stop() noexcept {
    if (InterlockedCompareExchange(&started_, 0, 0) == 0) return;

    InterlockedExchange(&stopping_, 1);
    InterlockedExchange(&peer_enabled_, 0);
    if (stop_event_) SetEvent(stop_event_);

    HANDLE th = nullptr;
    EnterCriticalSection(&mu_);
    th               = watchdog_thread_;
    watchdog_thread_ = nullptr;
    LeaveCriticalSection(&mu_);

    if (th) {
      if (GetCurrentThreadId() != GetThreadId(th)) {
        WaitForSingleObject(th, 4000u);
      }
      CloseHandle(th);
    }

    EnterCriticalSection(&mu_);
    if (stop_event_) {
      CloseHandle(stop_event_);
      stop_event_ = nullptr;
    }
    watchdog_alive_ms_.set(0ULL, 0ULL);
    peer_alive_ms_.set(0ULL, 0ULL);
    if (enforcer_) {
      delete enforcer_;
      enforcer_ = nullptr;
    }
    InterlockedExchange(&started_, 0);
    LeaveCriticalSection(&mu_);
  }

  /**
   * 启用与外部工作线程（如心跳线程、定时任务线程、渲染线程）的双向存活互锁。
   * 启用后该外部线程需在每 max_gap_ms 内至少调用一次 peer_ping()；若外部线程被挂起/patch，守护线程将捕获。
   */
  void enable_peer_watchdog(uint64_t max_gap_ms = 120000ULL) noexcept {
    EnterCriticalSection(&mu_);
    peer_max_gap_ms_ = (max_gap_ms >= 5000ULL) ? max_gap_ms : 5000ULL;
    peer_alive_ms_.set(kuser::interrupt_time_ms(), guard_.baseline_digest());
    InterlockedExchange(&peer_enabled_, 1);
    LeaveCriticalSection(&mu_);
  }

  void disable_peer_watchdog() noexcept {
    InterlockedExchange(&peer_enabled_, 0);
  }

  /**
   * 供外部工作/心跳线程每次健康执行时打卡调用：
   * - 刷新自身存活戳（防被守护线程判定为已死）；
   * - 反向核验守护线程是否仍活跃（若守护线程被挂起或强杀，立即触发告警与处置）。
   * 返回 true 表示双方均健康；false 表示检测到异常或需要中止。
   */
  bool peer_ping(uint64_t next_max_gap_ms = 0ULL) noexcept {
    if (InterlockedCompareExchange(&started_, 0, 0) == 0) return true;

    bool trigger_enforce = false;
    uint32_t enforce_flags = THREAT_NONE;

    EnterCriticalSection(&mu_);
    uint64_t base_d = guard_.baseline_digest();
    peer_alive_ms_.set(kuser::interrupt_time_ms(), base_d);
    if (next_max_gap_ms >= 5000ULL) {
      peer_max_gap_ms_ = next_max_gap_ms;
    }
    if (is_active_mode()) {
      uint32_t wd_flags = check_liveness_locked(base_d, true, false);
      if (wd_flags != THREAT_NONE) {
        async_flags_ |= wd_flags;
        if (enforcer_) enforcer_->record(wd_flags);
        trigger_enforce = true;
        enforce_flags   = enforcer_ ? enforcer_->accumulated_flags() : wd_flags;
      }
    }
    LeaveCriticalSection(&mu_);
    flush_pending_threat_callback();

    if (trigger_enforce) {
      run_enforce_once(enforce_flags);
      return false;
    }
    return true;
  }

  /** 对当前外部工作线程施加 ThreadHideFromDebugger，若被 Hook 假吞则自动录入引擎风控 */
  void hide_current_thread() noexcept {
    if (!is_active_mode()) return;
    uint32_t f = debug::hide_thread_from_debugger(GetCurrentThread(), nullptr, cfg_.force_in_debug);
    if (f != THREAT_NONE) {
      EnterCriticalSection(&mu_);
      async_flags_ |= f;
      if (enforcer_) enforcer_->record(f);
      LeaveCriticalSection(&mu_);
      flush_pending_threat_callback();
    }
  }

  /** 获取当前完整性基线摘要（可用于 ProtectedValue::set / ProtectedBytes::set） */
  uint64_t baseline_digest() const noexcept {
    return guard_.baseline_digest();
  }

  /** 获取累计命中的全部威胁标志位 */
  uint32_t accumulated_flags() noexcept {
    EnterCriticalSection(&mu_);
    uint32_t f = enforcer_ ? enforcer_->accumulated_flags() : THREAT_NONE;
    LeaveCriticalSection(&mu_);
    return f;
  }

  /** 是否已进入强制处置状态 */
  bool is_enforced() const noexcept {
    return InterlockedCompareExchange(const_cast<volatile LONG*>(&enforced_), 0, 0) != 0;
  }

  /**
   * 业务关键路径门控校验（推荐通过 MIXR_GUARD_GATE(engine, &digest) 宏调用，自动捕获外层返回地址）。
   * 返回 true 表示当前运行环境健康，且 *out_live_digest 等于 baseline_digest()；
   * 返回 false 表示已触发处置（或校验失败）。
   */
  MIXR_GUARD_NOINLINE bool verify_gate_ex(
      uint64_t*   out_live_digest = nullptr,
      const void* caller_ret_addr = nullptr,
      bool        check_watchdog  = true) noexcept {
    if (out_live_digest) *out_live_digest = 0ULL;
    if (InterlockedCompareExchange(&started_, 0, 0) == 0) return false;

    uint32_t caller_flag = THREAT_NONE;
    if (is_active_mode() && caller_ret_addr) {
      caller_flag = hook::is_address_in_legit_image(caller_ret_addr) ? THREAT_NONE : THREAT_FOREIGN_CALLER;
    }

    uint32_t enforce_flags = THREAT_NONE;
    bool     should_kill   = false;
    uint64_t live_digest   = 0ULL;

    EnterCriticalSection(&mu_);
    uint32_t pulse_flags = THREAT_NONE;
    live_digest = guard_.pulse(cfg_.policy, &pulse_flags, cfg_.enforce_mask, cfg_.force_in_debug);

    uint32_t extra_flags = THREAT_NONE;
    if (is_active_mode()) {
      extra_flags |= check_watched_targets_locked();
      extra_flags |= check_liveness_locked(live_digest, check_watchdog, true);
      extra_flags |= async_flags_;
    }

    uint32_t all_flags = caller_flag | pulse_flags | extra_flags;
    if ((extra_flags & cfg_.enforce_mask) != 0u || caller_flag != THREAT_NONE) {
      live_digest ^= hash::splitmix64(all_flags);
    }
    if (enforcer_ && all_flags != THREAT_NONE) {
      enforcer_->record(all_flags);
    }

    should_kill = (enforcer_ && enforcer_->should_enforce());
    if (should_kill) {
      enforce_flags = enforcer_->accumulated_flags();
    } else if (all_flags == THREAT_NONE && is_active_mode()) {
      /* 健康门控：动态轮换受保护时间戳的掩码 */
      if (watchdog_thread_) watchdog_alive_ms_.rotate(live_digest);
      if (InterlockedCompareExchange(&peer_enabled_, 0, 0) != 0) peer_alive_ms_.rotate(live_digest);
    }
    LeaveCriticalSection(&mu_);
    flush_pending_threat_callback();

    if (out_live_digest) *out_live_digest = live_digest;
    if (should_kill) {
      run_enforce_once(enforce_flags);
      return false;
    }
    return true;
  }

 private:
  struct WatchedSysApi {
    ProtectedBytes<128> dll_w;
    ProtectedBytes<128> proc_a;
  };

  MIXR_GUARD_FORCEINLINE bool is_active_mode() const noexcept {
#if MIXR_GUARD_ENABLED
    return true;
#else
    return cfg_.force_in_debug;
#endif
  }

  static void enforcer_threat_thunk(uint32_t flags, void* ud) noexcept {
    auto* self = static_cast<GuardEngine*>(ud);
    if (!self) return;
    self->pending_threat_flags_ |= flags;
    InterlockedExchange(&self->pending_threat_fire_, 1);
  }

  /* 锁外派发首次告警回调，防止开发者回调内做网络 I/O 或反调引擎导致持锁阻塞/死锁 */
  void flush_pending_threat_callback() noexcept {
    if (InterlockedCompareExchange(&pending_threat_fire_, 0, 1) != 1) return;
    if (!cfg_.on_threat) return;
    uint32_t flags = pending_threat_flags_;
    char     reason[160];
    format_threat_reason(flags, reason, sizeof(reason));
    cfg_.on_threat(flags, reason, cfg_.userdata);
    secure_zero(reason, sizeof(reason));
  }

  uint64_t compute_watched_fn_fp_locked(uint64_t salt) const noexcept {
    uint64_t h = hash::splitmix64(salt ^ 0xCBF29CE484222325ULL);
    for (size_t i = 0; i < watched_fn_count_; ++i) {
      const void* fn = reinterpret_cast<const void*>(watched_fns_[i] ^ ptr_mask_);
      if (!fn) continue;
      MEMORY_BASIC_INFORMATION mbi{};
      if (VirtualQuery(fn, &mbi, sizeof(mbi)) == 0u ||
          mbi.State != MEM_COMMIT ||
          (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) {
        continue;
      }
      uintptr_t reg_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
      uintptr_t p_addr  = reinterpret_cast<uintptr_t>(fn);
      size_t    avail   = (reg_end > p_addr) ? (reg_end - p_addr) : 0u;
      size_t    take    = (avail > 256u) ? 256u : avail;
      h = hash::fnv1a_64_bytes(fn, take, h);
      h = hash::splitmix64(h ^ salt);
    }
    return h;
  }

  uint32_t check_watched_targets_locked() noexcept {
    uint32_t flags = THREAT_NONE;

    for (size_t i = 0; i < watched_fn_count_; ++i) {
      const void* fn = reinterpret_cast<const void*>(watched_fns_[i] ^ ptr_mask_);
      if (!fn) continue;
      flags |= hook::check_function_prologue(fn);
      bool checked = false;
      if (hook::is_page_cow_modified(fn, &checked) && checked) {
        flags |= THREAT_CODE_TAMPER;
      }
    }

    if (watched_fn_count_ > 0u) {
      uint64_t live_fp = compute_watched_fn_fp_locked(fn_fp_salt_);
      if (opaque_barrier(live_fp) != opaque_barrier(fn_fp_baseline_)) {
        flags |= THREAT_CODE_TAMPER;
      } else {
        /* 健康时轮换下次指纹盐 */
        fn_fp_salt_     = runtime_random_u64();
        fn_fp_baseline_ = compute_watched_fn_fp_locked(fn_fp_salt_);
      }
    }

    for (size_t i = 0; i < watched_api_count_; ++i) {
      wchar_t dll_buf[64];
      char    proc_buf[128];
      size_t  wlen = 0u;
      size_t  alen = 0u;
      if (watched_apis_[i].dll_w.read_into(dll_buf, sizeof(dll_buf), &wlen, 0ULL) &&
          watched_apis_[i].proc_a.read_into(proc_buf, sizeof(proc_buf), &alen, 0ULL) &&
          wlen >= sizeof(wchar_t) && alen >= 1u) {
        dll_buf[63]   = L'\0';
        proc_buf[127] = '\0';
        flags |= hook::verify_system_api_clean(dll_buf, proc_buf);
      } else {
        flags |= THREAT_MEM_TAMPER;
      }
      secure_zero(dll_buf, sizeof(dll_buf));
      secure_zero(proc_buf, sizeof(proc_buf));
    }

    return flags;
  }

  uint32_t check_liveness_locked(uint64_t live_digest, bool check_watchdog, bool check_peer) noexcept {
    using PfnGetExitCodeThread = BOOL(WINAPI*)(HANDLE, LPDWORD);

    uint32_t flags  = THREAT_NONE;
    uint64_t now_ms = kuser::interrupt_time_ms();

    /* 1. TLS 执行证明复核 */
    detail::TlsProofState& tls = detail::tls_proof_state();
    if (cfg_.verify_tls_if_installed && InterlockedCompareExchange(&tls.installed, 0, 0) != 0) {
      if (opaque_barrier(tls.ran_proof) != opaque_barrier(detail::expected_tls_proof())) {
        flags |= THREAT_CODE_TAMPER;
      }
    }

    /* 2. 守护线程活跃与启动握手校验 */
    if (check_watchdog && cfg_.enable_watchdog) {
      if (!watchdog_thread_) {
        flags |= THREAT_THREAD_UNHIDDEN;
      } else {
        auto  pGetExit = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "GetExitCodeThread", PfnGetExitCodeThread);
        DWORD ec       = STILL_ACTIVE;
        if (pGetExit && pGetExit(watchdog_thread_, &ec) && ec != STILL_ACTIVE) {
          flags |= THREAT_THREAD_UNHIDDEN;
        }
        if (InterlockedCompareExchange(&watchdog_booted_, 0, 0) == 0 &&
            now_ms > watchdog_spawn_ms_ + 3000ULL) {
          flags |= THREAT_THREAD_UNHIDDEN;
        }
        bool     wd_ok = false;
        uint64_t wd_ms = watchdog_alive_ms_.get_with_integrity(live_digest, &wd_ok);
        if (!wd_ok || (now_ms > wd_ms && (now_ms - wd_ms) > cfg_.watchdog_timeout_ms)) {
          flags |= THREAT_THREAD_UNHIDDEN;
        }
      }
    }

    /* 3. 外部业务/心跳线程存活校验 */
    if (check_peer && InterlockedCompareExchange(&peer_enabled_, 0, 0) != 0) {
      bool     p_ok = false;
      uint64_t p_ms = peer_alive_ms_.get_with_integrity(live_digest, &p_ok);
      if (!p_ok || (now_ms > p_ms && (now_ms - p_ms) > peer_max_gap_ms_)) {
        flags |= THREAT_THREAD_UNHIDDEN;
      }
    }

    return flags;
  }

  void run_enforce_once(uint32_t flags) noexcept {
    if (InterlockedCompareExchange(&enforced_, 1, 0) != 0) return;
    InterlockedExchange(&stopping_, 1);
    if (stop_event_) SetEvent(stop_event_);

    if (cfg_.on_enforce) {
      cfg_.on_enforce(flags, cfg_.userdata);
    }
    if (cfg_.exit_on_enforce) {
      ExitProcess(cfg_.enforce_exit_code);
    }
  }

  static DWORD WINAPI watchdog_proc_thunk(LPVOID param) noexcept {
    auto* self = static_cast<GuardEngine*>(param);
    return self ? self->watchdog_loop() : 0u;
  }

  DWORD watchdog_loop() noexcept {
    InterlockedExchange(&watchdog_booted_, 1);
    if (is_active_mode()) {
      uint32_t hf = debug::hide_thread_from_debugger(GetCurrentThread(), nullptr, cfg_.force_in_debug);
      if (hf != THREAT_NONE) {
        EnterCriticalSection(&mu_);
        async_flags_ |= hf;
        LeaveCriticalSection(&mu_);
      }
    }

    DWORD interval = (cfg_.watchdog_interval_ms >= 200u) ? cfg_.watchdog_interval_ms : 200u;
    while (stop_event_ && WaitForSingleObject(stop_event_, interval) == WAIT_TIMEOUT) {
      if (InterlockedCompareExchange(&stopping_, 0, 0) != 0) break;

      uint64_t live_d = 0ULL;
      if (!verify_gate_ex(&live_d, nullptr, false)) {
        break;
      }

      EnterCriticalSection(&mu_);
      if (live_d == guard_.baseline_digest()) {
        watchdog_alive_ms_.set(kuser::interrupt_time_ms(), live_d);
      }
      LeaveCriticalSection(&mu_);
    }
    return 0u;
  }

  CRITICAL_SECTION         mu_;
  bool                     mu_inited_;
  volatile LONG            started_;
  volatile LONG            stopping_;
  volatile LONG            enforced_;
  volatile LONG            watchdog_booted_;
  volatile LONG            peer_enabled_;
  uint64_t                 watchdog_spawn_ms_;
  uint64_t                 peer_max_gap_ms_;
  uintptr_t                ptr_mask_;
  volatile uint32_t        async_flags_;
  HANDLE                   stop_event_;
  HANDLE                   watchdog_thread_;

  uintptr_t                watched_fns_[kMaxWatchedFunctions];
  size_t                   watched_fn_count_;
  WatchedSysApi            watched_apis_[kMaxWatchedSysApis];
  size_t                   watched_api_count_;
  uint64_t                 fn_fp_salt_;
  uint64_t                 fn_fp_baseline_;
  volatile LONG            pending_threat_fire_;
  volatile uint32_t        pending_threat_flags_;

  InterlockedGuard         guard_;
  DelayedEnforcer*         enforcer_;
  ProtectedValue<uint64_t> watchdog_alive_ms_;
  ProtectedValue<uint64_t> peer_alive_ms_;
  GuardConfig              cfg_;
};

} /* namespace guard */
} /* namespace mixr */

/* ==================== 开发者一键接入宏 ==================== */

/** 放在主程序单个 .cpp 文件的全局作用域：自动注册启动前 TLS 反调试探针并绑定防 PE 头清零证明 */
#if defined(_MSC_VER)
#  define MIXR_GUARD_INSTALL_TLS()                                                                                     \
    MIXR_GUARD_REGISTER_TLS_PROBE(::mixr::guard::detail::on_engine_tls_probe)                                          \
    static const ::mixr::guard::detail::TlsInstallMarker _mixr_guard_tls_installed_marker{};
#else
#  define MIXR_GUARD_INSTALL_TLS()
#endif

/** 业务关键路径门控：自动捕获外层返回地址（防未背书 shellcode/注入代码直接调用业务函数） */
#define MIXR_GUARD_GATE(engine_obj, out_digest_ptr)                                                                    \
  ((engine_obj).verify_gate_ex((out_digest_ptr), _ReturnAddress(), true))

/** 加密注册受监控的系统 DLL 导出 API（编译期与运行期均无明文残留） */
#define MIXR_GUARD_WATCH_SYS_API(engine_obj, dll_wlit, proc_lit)                                                       \
  ((engine_obj).watch_system_api(MIXR_WSTR(dll_wlit).c_str(), MIXR_STR(proc_lit).c_str()))

#endif /* MIXR_GUARD_ENGINE_HPP */

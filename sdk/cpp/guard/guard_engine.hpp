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
 *       2. 可选 1 行 `MIXR_GUARD_DEFINE_SEAL(true)` + 构建后 `mixr_seal.exe`：构建后 PE 静态完整性封签，封死静态补丁导出新 EXE；
 *       3. `start(cfg)` 一键完成：内核进程加固 + 主线程隐藏 + 静态封签核验 + 网络环回劫持核验 + TLS 证明核验 + 隐藏后台守护线程；
 *       4. `watch_function(fn)` / `MIXR_GUARD_WATCH_SYS_API(...)` / `watch_endpoint(...)` / `watch_honey_trap(...)`；
 *       5. 双向线程存活互锁：`enable_peer_watchdog()` + `peer_ping()`；
 *       6. 去中心化多态强制内联门控 `MIXR_GUARD_INLINE_GATE(engine, SiteId, SliceIdx, &digest)`：
 *          每个业务调用点独立展开不同的 .text 分片静态封签校验与无分支密钥折叠，彻底消灭单一门控函数，并支持静默延迟毒化。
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
#include "binary_seal.hpp"
#include "anti_net.hpp"
#include "obf_flow.hpp"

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
  static constexpr size_t kMaxHoneyTraps       = 8u;

  GuardEngine() noexcept
      : mu_inited_(false),
        started_(0),
        stopping_(0),
        enforced_(0),
        watchdog_booted_(0),
        peer_enabled_(0),
        worker_enabled_(0),
        endpoint_watched_(0),
        watchdog_spawn_ms_(0ULL),
        wd_last_ms_atomic_(0LL),
        peer_last_ms_atomic_(0LL),
        peer_max_gap_ms_(120000ULL),
        worker_start_ms_(0LL),
        worker_pulse_ms_(0LL),
        worker_boot_proof_(0LL),
        worker_expect_proof_(0LL),
        worker_boot_grace_ms_(3000ULL),
        worker_max_gap_ms_(15000ULL),
        ptr_mask_(0u),
        async_flags_(THREAT_NONE),
        poison_seed_(0ULL),
        stop_event_(nullptr),
        watchdog_thread_(nullptr),
        watched_fn_count_(0u),
        watched_api_count_(0u),
        honey_trap_count_(0u),
        fn_fp_salt_(0ULL),
        fn_fp_baseline_(0ULL),
        pending_threat_fire_(0),
        pending_threat_flags_(THREAT_NONE),
        enforcer_(nullptr),
        cfg_{} {
    InitializeCriticalSection(&mu_);
    mu_inited_ = true;
    ptr_mask_  = static_cast<uintptr_t>(runtime_random_u64());
    for (size_t i = 0; i < kMaxWatchedFunctions; ++i) watched_fns_[i] = 0u;
    for (size_t i = 0; i < kMaxHoneyTraps; ++i) honey_traps_[i] = 0u;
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

  /**
   * 注册受保护的远端服务端 URL 或主机（用于零误报捕获环回 IP 别名劫持 / hosts 重定向 mock.py）。
   * 内部加密保存，不留明文；若本身为 localhost/127.x/::1 则自动豁免不误伤测试。
   */
  bool watch_endpoint(const char* url_or_host) noexcept {
    if (!url_or_host || !url_or_host[0]) return false;
    EnterCriticalSection(&mu_);
    bool ok = watched_endpoint_.set_cstr(url_or_host, 0ULL);
    if (ok) InterlockedExchange(&endpoint_watched_, 1);
    LeaveCriticalSection(&mu_);
    return ok;
  }

  /** 注册主动蜜罐诱饵（捕获 memscan.py / CE / 静态补丁篡改假授权变量） */
  bool watch_honey_trap(const flow::HoneyTrapU64* trap) noexcept {
    if (!trap) return false;
    EnterCriticalSection(&mu_);
    bool ok = false;
    if (honey_trap_count_ < kMaxHoneyTraps) {
      honey_traps_[honey_trap_count_++] = reinterpret_cast<uintptr_t>(trap) ^ ptr_mask_;
      ok = true;
    }
    LeaveCriticalSection(&mu_);
    return ok;
  }

  /** 启动防破解引擎（内核加固 + 主线程隐藏 + 静态封签核验 + 网络劫持核验 + TLS 证明核验 + 隐藏后台守护线程） */
  bool start(const GuardConfig& cfg = GuardConfig{}) noexcept {
    if (InterlockedCompareExchange(&started_, 0, 0) != 0) return true;

    EnterCriticalSection(&mu_);
    cfg_ = cfg;
    InterlockedExchange(&stopping_, 0);
    InterlockedExchange(&enforced_, 0);
    InterlockedExchange(&watchdog_booted_, 0);
    InterlockedExchange(&peer_enabled_, 0);
    async_flags_ = THREAT_NONE;
    InterlockedExchange64(&poison_seed_, 0LL);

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

    /* 1. 录入 TLS 启动前抢跑结果，并核验 TLS 回调是否被清零 PE 头绕过 */
    detail::TlsProofState& tls = detail::tls_proof_state();
    if (tls.early_flags != THREAT_NONE) {
      init_flags |= tls.early_flags;
    }
    if (is_active_mode() && cfg_.verify_tls_if_installed && InterlockedCompareExchange(&tls.installed, 0, 0) != 0) {
      if (opaque_barrier(tls.ran_proof) != opaque_barrier(detail::expected_tls_proof())) {
        init_flags |= THREAT_CODE_TAMPER;
      }
    }

    /* 2. 启动期首次静态封签全量核验 + 远端端点环回劫持核验 + 蜜罐核验 */
    if (is_active_mode()) {
      if (seal::verify_all_slices_delta<0x9001u>(cfg_.force_in_debug) != 0ULL) {
        init_flags |= THREAT_CODE_TAMPER;
      }
      init_flags |= check_endpoint_and_honey_locked();
    }

    if (init_flags != THREAT_NONE) {
      record_threat_locked(init_flags);
    }

    stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (cfg_.enable_watchdog && stop_event_) {
      using PfnCreateThread = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD);
      auto pCreateThread    = MIXR_RESOLVE_SYS_API(L"kernel32.dll", "CreateThread", PfnCreateThread);
      watchdog_spawn_ms_    = kuser::interrupt_time_ms();
      InterlockedExchange64(&wd_last_ms_atomic_, static_cast<LONG64>(watchdog_spawn_ms_));
      watchdog_alive_ms_.set(watchdog_spawn_ms_, guard_.baseline_digest());
      watchdog_thread_ = pCreateThread ? pCreateThread(nullptr, 0u, &GuardEngine::watchdog_proc_thunk, this, 0u, nullptr) : nullptr;
      if (!watchdog_thread_ && is_active_mode()) {
        record_threat_locked(THREAT_THREAD_UNHIDDEN);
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
    InterlockedExchange(&worker_enabled_, 0);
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
    watched_endpoint_.clear();
    InterlockedExchange(&endpoint_watched_, 0);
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
    uint64_t now_m   = kuser::interrupt_time_ms();
    peer_max_gap_ms_ = (max_gap_ms >= 5000ULL) ? max_gap_ms : 5000ULL;
    peer_alive_ms_.set(now_m, guard_.baseline_digest());
    InterlockedExchange64(&peer_last_ms_atomic_, static_cast<LONG64>(now_m));
    InterlockedExchange(&peer_enabled_, 1);
    LeaveCriticalSection(&mu_);
  }

  void disable_peer_watchdog() noexcept {
    InterlockedExchange(&peer_enabled_, 0);
  }

  /**
   * 通用无分支工作线程防杀死/防挂起绑定（完全独立于任何 SDK，适用于任意后台定时/心跳/渲染线程）：
   * - 启动工作线程前调用 enable_worker_liveness(...)；
   * - 工作线程入口第一行调用 worker_boot_handshake()，循环中调用 worker_pulse()；
   * - 若攻击者把工作线程入口 patch 为 `ret` 使其永不启动或挂起该线程，
   *   所有去中心化内联门控、SealedVar 与白盒派发将无分支静默失真（0 条 Jcc 可 NOP）。
   */
  void enable_worker_liveness(uint64_t max_pulse_gap_ms = 15000ULL, uint64_t boot_grace_ms = 3000ULL) noexcept {
    const uint64_t now_m   = kuser::interrupt_time_ms();
    const uint64_t exp_prf = runtime_random_u64() | 1ULL;
    worker_max_gap_ms_     = (max_pulse_gap_ms >= 2000ULL) ? max_pulse_gap_ms : 2000ULL;
    worker_boot_grace_ms_  = (boot_grace_ms >= 500ULL) ? boot_grace_ms : 500ULL;
    InterlockedExchange64(&worker_expect_proof_, static_cast<LONG64>(exp_prf));
    InterlockedExchange64(&worker_boot_proof_, 0LL);
    InterlockedExchange64(&worker_start_ms_, static_cast<LONG64>(now_m));
    InterlockedExchange64(&worker_pulse_ms_, static_cast<LONG64>(now_m));
    InterlockedExchange(&worker_enabled_, 1);
  }

  void disable_worker_liveness() noexcept {
    InterlockedExchange(&worker_enabled_, 0);
    InterlockedExchange64(&worker_boot_proof_, 0LL);
    InterlockedExchange64(&worker_expect_proof_, 0LL);
  }

  /* 放在受保护工作线程入口：写入加密启动证明、刷新首跳并隐藏当前线程防调试 */
  void worker_boot_handshake(bool hide_thread = true) noexcept {
    const LONG64 exp_prf = InterlockedCompareExchange64(&worker_expect_proof_, 0LL, 0LL);
    if (exp_prf != 0LL) {
      InterlockedExchange64(&worker_boot_proof_, exp_prf);
      InterlockedExchange64(&worker_pulse_ms_, static_cast<LONG64>(kuser::interrupt_time_ms()));
    }
    if (hide_thread) {
      hide_current_thread();
    }
  }

  /* 放在受保护工作线程主循环中周期打卡（无锁原子更新） */
  void worker_pulse() noexcept {
    InterlockedExchange64(&worker_pulse_ms_, static_cast<LONG64>(kuser::interrupt_time_ms()));
  }

  /* 纯无分支计算工作线程活性故障掩码（0ULL=健康，~0ULL=工作线程入口被杀或挂起） */
  MIXR_GUARD_FORCEINLINE uint64_t worker_fault_mask_branchless() const noexcept {
    const uint64_t en = static_cast<uint64_t>(
        static_cast<uint32_t>(InterlockedCompareExchange(const_cast<volatile LONG*>(&worker_enabled_), 0, 0)));
    const uint64_t en_mask  = 0ULL - ((en | (0ULL - en)) >> 63);
    const uint64_t now_m    = kuser::interrupt_time_ms();
    const uint64_t start_m  = static_cast<uint64_t>(InterlockedCompareExchange64(const_cast<volatile LONG64*>(&worker_start_ms_), 0LL, 0LL));
    const uint64_t pulse_m  = static_cast<uint64_t>(InterlockedCompareExchange64(const_cast<volatile LONG64*>(&worker_pulse_ms_), 0LL, 0LL));
    const uint64_t boot_p   = static_cast<uint64_t>(InterlockedCompareExchange64(const_cast<volatile LONG64*>(&worker_boot_proof_), 0LL, 0LL));
    const uint64_t exp_p    = static_cast<uint64_t>(InterlockedCompareExchange64(const_cast<volatile LONG64*>(&worker_expect_proof_), 0LL, 0LL));

    const uint64_t dt_start  = now_m - start_m;
    const uint64_t past_boot = ((worker_boot_grace_ms_ - dt_start) >> 63) & (1ULL - (dt_start >> 63)) &
                               ((start_m | (0ULL - start_m)) >> 63);
    const uint64_t prf_diff  = boot_p ^ exp_p;
    const uint64_t bad_prf   = ((prf_diff | (0ULL - prf_diff)) >> 63) | (1ULL - ((boot_p | (0ULL - boot_p)) >> 63));
    const uint64_t f_boot    = past_boot & bad_prf;

    const uint64_t dt_pulse  = now_m - pulse_m;
    const uint64_t f_pulse   = ((worker_max_gap_ms_ - dt_pulse) >> 63) & (1ULL - (dt_pulse >> 63)) &
                               ((pulse_m | (0ULL - pulse_m)) >> 63);
    return (0ULL - ((f_boot | f_pulse) & 1ULL)) & en_mask;
  }

  /**
   * 供外部工作/心跳线程每次健康执行时打卡调用：
   * - 刷新自身存活戳（防被守护线程判定为已死）；
   * - 反向核验守护线程是否仍活跃（若守护线程被挂起或强杀，立即触发告警与处置）。
   */
  bool peer_ping(uint64_t next_max_gap_ms = 0ULL) noexcept {
    if (InterlockedCompareExchange(&started_, 0, 0) == 0) return true;

    bool     trigger_enforce = false;
    uint32_t enforce_flags   = THREAT_NONE;

    EnterCriticalSection(&mu_);
    uint64_t base_d = guard_.baseline_digest();
    uint64_t now_m  = kuser::interrupt_time_ms();
    peer_alive_ms_.set(now_m, base_d);
    InterlockedExchange64(&peer_last_ms_atomic_, static_cast<LONG64>(now_m));
    if (next_max_gap_ms >= 5000ULL) {
      peer_max_gap_ms_ = next_max_gap_ms;
    }
    if (is_active_mode()) {
      uint32_t wd_flags = check_liveness_locked(base_d, true, false);
      if (seal::verify_slice_delta<0x9002u, 3u>(cfg_.force_in_debug) != 0ULL) {
        wd_flags |= THREAT_CODE_TAMPER;
      }
      if (wd_flags != THREAT_NONE) {
        async_flags_ |= wd_flags;
        record_threat_locked(wd_flags);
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
      record_threat_locked(f);
      LeaveCriticalSection(&mu_);
      flush_pending_threat_callback();
    }
  }

  /** 主动上报外部或内联校验捕获的威胁（如去中心化分片校验发现静态补丁） */
  void record_external_threat(uint32_t flags) noexcept {
    if (flags == THREAT_NONE || InterlockedCompareExchange(&started_, 0, 0) == 0) return;
    EnterCriticalSection(&mu_);
    async_flags_ |= flags;
    record_threat_locked(flags);
    LeaveCriticalSection(&mu_);
    flush_pending_threat_callback();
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

  /** 是否已进入静默毒化态（命中威胁且正在延迟窗口内：可用于静默污染计算/派发而不打印报错） */
  MIXR_GUARD_FORCEINLINE bool is_poisoned() const noexcept {
    return InterlockedCompareExchange64(const_cast<volatile LONG64*>(&poison_seed_), 0LL, 0LL) != 0LL;
  }

  /** 获取非零静默毒化扰动因子（健康时严格为 0ULL） */
  MIXR_GUARD_FORCEINLINE uint64_t poison_seed() const noexcept {
    return static_cast<uint64_t>(InterlockedCompareExchange64(const_cast<volatile LONG64*>(&poison_seed_), 0LL, 0LL));
  }

  /** 是否已进入强制处置状态 */
  bool is_enforced() const noexcept {
    return InterlockedCompareExchange(const_cast<volatile LONG*>(&enforced_), 0, 0) != 0;
  }

  /**
   * 兼容型门控校验（推荐在新业务代码中使用下方的去中心化内联门控 MIXR_GUARD_INLINE_GATE 消灭单一校验点）。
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
      extra_flags |= check_endpoint_and_honey_locked();
      extra_flags |= check_liveness_locked(live_digest, check_watchdog, true);
      extra_flags |= async_flags_;
    }

    uint32_t all_flags = caller_flag | pulse_flags | extra_flags;
    if ((all_flags & cfg_.enforce_mask) != 0u || caller_flag != THREAT_NONE) {
      live_digest ^= hash::splitmix64(all_flags);
    }
    if (all_flags != THREAT_NONE) {
      record_threat_locked(all_flags);
    }

    should_kill = (enforcer_ && enforcer_->should_enforce());
    if (should_kill) {
      enforce_flags = enforcer_->accumulated_flags();
    } else if (all_flags == THREAT_NONE && is_active_mode()) {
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

  /**
   * 真正去中心化多态强制内联门控（彻底脱离 verify_gate_ex 单一入口，0 临界区、0 门控 Jcc 分支）：
   * - 不调用 verify_gate_ex，不会形成被调用 8 次的单一 data_fetch 入口；
   * - 每个业务点按 SiteId % 4 编译期展开完全不同的内联安全探针组合 + 不同 .text 分片静态封签；
   * - 全部检测结果与无锁守护/心跳线程时间戳、主动蜜罐及静默毒化因子经纯位算术无分支折叠入 *out_live_digest。
   */
  template <uint32_t SiteId, uint32_t SliceIdx>
  MIXR_GUARD_FORCEINLINE bool verify_inline_gate(
      uint64_t*   out_live_digest,
      const void* caller_ret_addr) noexcept {
    if (out_live_digest) *out_live_digest = 0ULL;
    const LONG started_now = InterlockedCompareExchange(&started_, 0, 0);
    if (started_now == 0) return false;

    uint64_t digest = guard_.baseline_digest();
    if (!is_active_mode()) {
      if (out_live_digest) *out_live_digest = digest;
      return true;
    }

    /* 1. 调用点本地独立静态封签分片核验（无分支计算差值） */
    const uint64_t seal_delta = seal::verify_slice_delta<SiteId, SliceIdx>(cfg_.force_in_debug);
    uint32_t       local_flag = static_cast<uint32_t>(0u - static_cast<uint32_t>((seal_delta | (0ULL - seal_delta)) >> 63)) &
                                THREAT_CODE_TAMPER;

    /* 2. 四态编译期多态内联探针（不同调用点生成不同机器码结构，消灭统一模式扫描） */
    if constexpr ((SiteId & 3u) == 0u) {
      local_flag |= debug::check_basic();
      local_flag |= (caller_ret_addr && !hook::is_address_in_legit_image(caller_ret_addr)) ? THREAT_FOREIGN_CALLER : THREAT_NONE;
      local_flag |= check_honey_inline_lockfree();
      local_flag |= check_watchdog_atomic_inline();
    } else if constexpr ((SiteId & 3u) == 1u) {
      local_flag |= debug::check_hardware_breakpoints();
      local_flag |= hook::scan_text_section_cow();
      local_flag |= check_honey_inline_lockfree();
      local_flag |= check_peer_atomic_inline();
    } else if constexpr ((SiteId & 3u) == 2u) {
      local_flag |= debug::check_page_guard();
      local_flag |= hook::check_iat_integrity();
      local_flag |= check_tls_proof_inline();
      local_flag |= check_watchdog_atomic_inline();
    } else {
      local_flag |= debug::check_timing_step();
      local_flag |= (caller_ret_addr && !hook::is_address_in_legit_image(caller_ret_addr)) ? THREAT_FOREIGN_CALLER : THREAT_NONE;
      local_flag |= check_honey_inline_lockfree();
      local_flag |= check_peer_atomic_inline();
    }

    /* 3. 无锁异步上报命中标志与装填静默毒化因子（不进 CriticalSection，不弹任何报错） */
    const uint32_t hard_or_masked = local_flag & cfg_.enforce_mask;
    if (local_flag != THREAT_NONE) {
      InterlockedOr(reinterpret_cast<volatile LONG*>(&async_flags_), static_cast<LONG>(local_flag));
      if (hard_or_masked != 0u && InterlockedCompareExchange64(&poison_seed_, 0LL, 0LL) == 0LL) {
        InterlockedCompareExchange64(&poison_seed_, static_cast<LONG64>(runtime_random_u64() | 1ULL), 0LL);
      }
    }

    /* 4. 100% 纯无分支差值密钥折叠（0 条 Jcc 条件跳转可被 NOP） */
    const uint64_t wk_fault  = worker_fault_mask_branchless();
    const uint64_t fault_acc = seal_delta |
                               wk_fault |
                               static_cast<uint64_t>(hard_or_masked) |
                               static_cast<uint64_t>(static_cast<uint32_t>(async_flags_) & cfg_.enforce_mask) |
                               poison_seed();
    digest = seal::fold_delta_branchless<SiteId>(digest, fault_acc);
    if (out_live_digest) *out_live_digest = digest;

    return InterlockedCompareExchange(&enforced_, 0, 0) == 0;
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

  /* 无锁内联蜜罐核验（供多态内联门控调用，不进临界区） */
  MIXR_GUARD_FORCEINLINE uint32_t check_honey_inline_lockfree() const noexcept {
    uint32_t flags = THREAT_NONE;
    const size_t n = honey_trap_count_;
    for (size_t i = 0u; i < n && i < kMaxHoneyTraps; ++i) {
      const auto* trap = reinterpret_cast<const flow::HoneyTrapU64*>(honey_traps_[i] ^ ptr_mask_);
      if (trap) flags |= trap->check();
    }
    return flags;
  }

  /* 无锁内联 TLS 启动证明核验（无分支计算） */
  MIXR_GUARD_FORCEINLINE uint32_t check_tls_proof_inline() const noexcept {
    if (!cfg_.verify_tls_if_installed) return THREAT_NONE;
    detail::TlsProofState& tls = detail::tls_proof_state();
    if (InterlockedCompareExchange(&tls.installed, 0, 0) == 0) return THREAT_NONE;
    uint64_t d = opaque_barrier(tls.ran_proof) ^ opaque_barrier(detail::expected_tls_proof());
    uint32_t m = 0u - static_cast<uint32_t>((d | (0ULL - d)) >> 63);
    return m & THREAT_CODE_TAMPER;
  }

  /* 无锁无分支守护线程活性检查（消除固定的时间多跳模式） */
  MIXR_GUARD_FORCEINLINE uint32_t check_watchdog_atomic_inline() const noexcept {
    if (!cfg_.enable_watchdog) return THREAT_NONE;
    const uint64_t now_ms = kuser::interrupt_time_ms();
    const uint64_t last_m = static_cast<uint64_t>(
        InterlockedCompareExchange64(const_cast<volatile LONG64*>(&wd_last_ms_atomic_), 0LL, 0LL));
    const uint64_t elapsed = (now_ms >= last_m) ? (now_ms - last_m) : 0ULL;
    const uint64_t over    = (cfg_.watchdog_timeout_ms - elapsed) >> 63;
    const uint64_t unboot  = (InterlockedCompareExchange(const_cast<volatile LONG*>(&watchdog_booted_), 0, 0) == 0 &&
                              now_ms > watchdog_spawn_ms_ + 3000ULL)
                                 ? 1ULL
                                 : 0ULL;
    const uint32_t mask    = 0u - static_cast<uint32_t>((over | unboot) & 1ULL);
    return mask & THREAT_THREAD_UNHIDDEN;
  }

  /* 无锁无分支外部工作/心跳线程活性检查 */
  MIXR_GUARD_FORCEINLINE uint32_t check_peer_atomic_inline() const noexcept {
    if (InterlockedCompareExchange(const_cast<volatile LONG*>(&peer_enabled_), 0, 0) == 0) return THREAT_NONE;
    const uint64_t now_ms  = kuser::interrupt_time_ms();
    const uint64_t last_m  = static_cast<uint64_t>(
        InterlockedCompareExchange64(const_cast<volatile LONG64*>(&peer_last_ms_atomic_), 0LL, 0LL));
    const uint64_t elapsed = (now_ms >= last_m) ? (now_ms - last_m) : 0ULL;
    const uint64_t over    = (peer_max_gap_ms_ - elapsed) >> 63;
    const uint32_t mask    = 0u - static_cast<uint32_t>(over & 1ULL);
    return mask & THREAT_THREAD_UNHIDDEN;
  }

  void record_threat_locked(uint32_t flags) noexcept {
    if (flags == THREAT_NONE) return;
    if (enforcer_) {
      enforcer_->record(flags);
    }
    if ((flags & cfg_.enforce_mask) != 0u) {
      if (InterlockedCompareExchange64(&poison_seed_, 0LL, 0LL) == 0LL) {
        uint64_t s = runtime_random_u64() | 1ULL;
        InterlockedCompareExchange64(&poison_seed_, static_cast<LONG64>(s), 0LL);
      }
    }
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

  uint32_t check_endpoint_and_honey_locked() noexcept {
    uint32_t flags = THREAT_NONE;

    /* 1. 零误报远端端点环回 IP 别名 / hosts 劫持核验 */
    if (InterlockedCompareExchange(&endpoint_watched_, 0, 0) != 0) {
      char   ep[256];
      size_t ep_len = 0u;
      if (watched_endpoint_.read_into(ep, sizeof(ep), &ep_len, 0ULL) && ep_len > 0u) {
        ep[sizeof(ep) - 1u] = '\0';
        flags |= net::check_endpoint_hijack(ep, cfg_.force_in_debug);
      } else {
        flags |= THREAT_MEM_TAMPER;
      }
      secure_zero(ep, sizeof(ep));
    }

    /* 2. 主动蜜罐诱饵核验 */
    for (size_t i = 0; i < honey_trap_count_; ++i) {
      const auto* trap = reinterpret_cast<const flow::HoneyTrapU64*>(honey_traps_[i] ^ ptr_mask_);
      if (trap) {
        flags |= trap->check();
      }
    }
    return flags;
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

    /* 4. 通用工作线程防杀死/挂起活性核验 */
    if (worker_fault_mask_branchless() != 0ULL) {
      flags |= THREAT_THREAD_UNHIDDEN;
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
        record_threat_locked(hf);
        LeaveCriticalSection(&mu_);
      }
    }

    DWORD    interval = (cfg_.watchdog_interval_ms >= 200u) ? cfg_.watchdog_interval_ms : 200u;
    uint32_t tick     = 0u;
    while (stop_event_ && WaitForSingleObject(stop_event_, interval) == WAIT_TIMEOUT) {
      if (InterlockedCompareExchange(&stopping_, 0, 0) != 0) break;

      /* 守护线程自身额外执行静态封签全量轮检，防补丁绕过单点 */
      if (is_active_mode() && (tick++ & 1u) == 0u) {
        if (seal::verify_all_slices_delta<0x9003u>(cfg_.force_in_debug) != 0ULL) {
          record_external_threat(THREAT_CODE_TAMPER);
        }
      }

      uint64_t live_d = 0ULL;
      if (!verify_gate_ex(&live_d, nullptr, false)) {
        break;
      }

      EnterCriticalSection(&mu_);
      if (live_d == guard_.baseline_digest()) {
        uint64_t now_m = kuser::interrupt_time_ms();
        watchdog_alive_ms_.set(now_m, live_d);
        InterlockedExchange64(&wd_last_ms_atomic_, static_cast<LONG64>(now_m));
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
  volatile LONG            worker_enabled_;
  volatile LONG            endpoint_watched_;
  uint64_t                 watchdog_spawn_ms_;
  volatile LONG64          wd_last_ms_atomic_;
  volatile LONG64          peer_last_ms_atomic_;
  uint64_t                 peer_max_gap_ms_;
  volatile LONG64          worker_start_ms_;
  volatile LONG64          worker_pulse_ms_;
  volatile LONG64          worker_boot_proof_;
  volatile LONG64          worker_expect_proof_;
  uint64_t                 worker_boot_grace_ms_;
  uint64_t                 worker_max_gap_ms_;
  uintptr_t                ptr_mask_;
  volatile uint32_t        async_flags_;
  volatile LONG64          poison_seed_;
  HANDLE                   stop_event_;
  HANDLE                   watchdog_thread_;

  uintptr_t                watched_fns_[kMaxWatchedFunctions];
  size_t                   watched_fn_count_;
  WatchedSysApi            watched_apis_[kMaxWatchedSysApis];
  size_t                   watched_api_count_;
  uintptr_t                honey_traps_[kMaxHoneyTraps];
  size_t                   honey_trap_count_;
  ProtectedBytes<256>      watched_endpoint_;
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

/** 兼容型门控宏：自动捕获外层返回地址 */
#define MIXR_GUARD_GATE(engine_obj, out_digest_ptr)                                                                    \
  ((engine_obj).verify_gate_ex((out_digest_ptr), _ReturnAddress(), true))

/**
 * 去中心化多态内联门控宏（推荐替代单一门控函数）：
 * - 每个业务函数传入不同的 site_id（如 0x101u..0x108u）和 slice_idx（0u..7u），
 *   编译期强制内联展开为完全不同的静态封签校验代码，彻底消除单点门控。
 */
#define MIXR_GUARD_INLINE_GATE(engine_obj, site_id, slice_idx, out_digest_ptr)                                         \
  ((engine_obj).verify_inline_gate<(site_id), (slice_idx)>((out_digest_ptr), _ReturnAddress()))

/** 加密注册受监控的系统 DLL 导出 API（编译期与运行期均无明文残留） */
#define MIXR_GUARD_WATCH_SYS_API(engine_obj, dll_wlit, proc_lit)                                                       \
  ((engine_obj).watch_system_api(MIXR_WSTR(dll_wlit).c_str(), MIXR_STR(proc_lit).c_str()))

/** 加密注册受保护远端服务端地址（零误报捕获环回 IP 别名 / hosts 劫持） */
#define MIXR_GUARD_WATCH_ENDPOINT(engine_obj, url_lit)                                                                 \
  ((engine_obj).watch_endpoint(MIXR_STR(url_lit).c_str()))

#endif /* MIXR_GUARD_ENGINE_HPP */

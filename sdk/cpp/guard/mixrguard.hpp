#ifndef MIXR_GUARD_HPP
#define MIXR_GUARD_HPP

/**
 * MixrGuard 独立防破解模块一键聚合入口（Header-Only，C++17，零第三方依赖，与 mixrauth 双向零依赖）
 *
 * 完整覆盖八大防御维度：
 *   1. OS 内核级进程加固（process_hardening.hpp）
 *   2. 静态反逆向 / 防 AI-IDA MCP（obf_string.hpp / api_resolver.hpp / opaque_mba.hpp）
 *   3. 多维原生反调试 & TLS 启动抢跑（anti_debug.hpp）
 *   4. 防 API Hook / CoW 改页 / 防注入 / 代码自完整性（anti_hook.hpp）
 *   5. 动态随机掩码内存容器（protected_mem.hpp）
 *   6. 反模拟与符号执行（opaque_mba.hpp + KUSER_SHARED_DATA 环境绑定）
 *   7. AI-MCP 命名管道与逆向工具环境探针（anti_tooling.hpp）
 *   8. 互锁 Guard 网络、校验值密钥派生耦合与延迟静默处置（本文件）
 *
 * 业务对接方式：
 *   在 GuardEngine::on_threat 或 DelayedEnforcer 回调里上报至你自己的风控日志/后端即可，
 *   本模块完全独立、不依赖任何外部授权 SDK。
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
#include "anti_ai.hpp"
#include "binary_seal.hpp"
#include "anti_net.hpp"
#include "obf_flow.hpp"

namespace mixr {
namespace guard {

/* ==================== 扫描策略档位 ==================== */

enum ScanPolicy : uint32_t {
  /* 平衡档（默认推荐，对正常客户机零误杀）：反调试 + IAT + .text 基线 + 时钟防变速 + 线程入口 + MCP 管道 + 注入模块 */
  POLICY_BALANCED = 0u,
  /* 严格档：在平衡档基础上追加核心系统 API 磁盘原件只读比对与 Manual-Map 反射注入扫描 */
  POLICY_STRICT   = 1u,
  /* 强力档：在严格档基础上追加 CE/隐藏器内核驱动与本机分析工具进程扫描（开发机请慎用） */
  POLICY_PARANOID = 2u
};

/* ==================== 加密来源的威胁原因标签格式化（不向 .rdata 泄漏明文标签） ==================== */

namespace detail {

MIXR_GUARD_FORCEINLINE void append_tag(char* out, size_t cap, size_t* pos, const char* tag) noexcept {
  if (!out || cap == 0u || !pos || !tag) return;
  if (*pos > 0u && *pos + 1u < cap) {
    out[(*pos)++] = '|';
  }
  while (*tag != '\0' && *pos + 1u < cap) {
    out[(*pos)++] = *tag++;
  }
  out[*pos] = '\0';
}

} /* namespace detail */

/**
 * 将 ThreatFlag 位掩码格式化为紧凑 ASCII 原因串（例如 "dbg_nt|code_tamper"），
 * 可直接传给风控日志或任意后端上报接口；内部标签均经编译期加密，不在 .rdata 留明文。
 */
inline const char* format_threat_reason(uint32_t flags, char* out_buf, size_t buf_size) noexcept {
  if (!out_buf || buf_size == 0u) return "";
  out_buf[0] = '\0';
  if (flags == THREAT_NONE) return out_buf;

  size_t pos = 0u;
  if (flags & THREAT_DEBUGGER_PEB)    detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("dbg_peb").c_str());
  if (flags & THREAT_DEBUGGER_KERNEL) detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("dbg_kern").c_str());
  if (flags & THREAT_DEBUGGER_NT)     detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("dbg_nt").c_str());
  if (flags & THREAT_HW_BREAKPOINT)   detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("hwbp").c_str());
  if (flags & THREAT_PAGE_GUARD)      detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("page_guard").c_str());
  if (flags & THREAT_SEH_TRAP)        detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("seh_trap").c_str());
  if (flags & THREAT_TIMING_STEP)     detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("timing").c_str());
  if (flags & THREAT_CODE_TAMPER)     detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("code_tamper").c_str());
  if (flags & THREAT_MEM_TAMPER)      detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("mem_tamper").c_str());
  if (flags & THREAT_IAT_HOOK)        detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("iat_hook").c_str());
  if (flags & THREAT_DLL_HIJACK)      detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("dll_hijack").c_str());
  if (flags & THREAT_SPEEDHACK)       detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("speedhack").c_str());
  if (flags & THREAT_FOREIGN_CALLER)  detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("foreign_caller").c_str());
  if (flags & THREAT_THREAD_UNHIDDEN) detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("unhidden").c_str());
  if (flags & THREAT_NET_HIJACK)      detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("net_hijack").c_str());
  if (flags & THREAT_HONEY_TRIGGERED) detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("honey").c_str());
  if (flags & THREAT_SYS_API_HOOK)    detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("sys_hook").c_str());
  if (flags & THREAT_MCP_PIPE)        detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("mcp_pipe").c_str());
  if (flags & THREAT_INJECTED_MODULE) detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("inj_mod").c_str());
  if (flags & THREAT_TOOL_DRIVER)     detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("tool_drv").c_str());
  if (flags & THREAT_TOOL_PROCESS)    detail::append_tag(out_buf, buf_size, &pos, MIXR_STR("tool_proc").c_str());
  return out_buf;
}

/* ==================== 延迟静默处置器（打断人工与 AI Agent 试错定位闭环） ==================== */

class DelayedEnforcer {
 public:
  MIXR_GUARD_FORCEINLINE explicit DelayedEnforcer(
      uint64_t       min_delay_ms   = 3000ULL,
      uint64_t       max_delay_ms   = 12000ULL,
      uint32_t       enforce_mask   = (THREAT_HARD_MASK | THREAT_MCP_PIPE | THREAT_INJECTED_MODULE),
      ThreatCallback on_first_hit   = nullptr,
      void*          userdata       = nullptr) noexcept
      : min_delay_ms_(min_delay_ms),
        max_delay_ms_(max_delay_ms >= min_delay_ms ? max_delay_ms : min_delay_ms),
        enforce_mask_(enforce_mask),
        on_first_hit_(on_first_hit),
        userdata_(userdata),
        armed_(0),
        reported_(0),
        accum_flags_(THREAT_NONE),
        deadline_ms_(0ULL) {}

  /* 录入一次检测结果：首次命中即刻静默触发回调（可用于上报服务端），但本地不立即拦截，而是装填随机延迟窗口 */
  MIXR_GUARD_FORCEINLINE void record(uint32_t flags) noexcept {
    if (flags == THREAT_NONE) return;

    bool     ok  = false;
    uint32_t cur = accum_flags_.get(&ok);
    if (!ok) {
      cur = flags | THREAT_MEM_TAMPER;
    } else {
      cur |= flags;
    }
    accum_flags_.set(cur);

    if (on_first_hit_ && !reported_) {
      reported_ = 1;
      on_first_hit_(cur, userdata_);
    }

    if ((cur & enforce_mask_) != 0u && !armed_) {
      uint64_t now  = kuser::interrupt_time_ms();
      uint64_t span = max_delay_ms_ - min_delay_ms_;
      uint64_t jitter = (span > 0ULL) ? (runtime_random_u64() % (span + 1ULL)) : 0ULL;
      deadline_ms_.set(now + min_delay_ms_ + jitter);
      armed_ = 1;
    }
  }

  /* 仅当装填的随机延迟窗口到期（或自身状态遭内存篡改）时才返回 true */
  MIXR_GUARD_FORCEINLINE bool should_enforce() const noexcept {
    if (!accum_flags_.is_intact() || !deadline_ms_.is_intact()) {
      return true;
    }
    if (!armed_) return false;
    bool     ok       = false;
    uint64_t deadline = deadline_ms_.get(&ok);
    if (!ok) return true;
    return kuser::interrupt_time_ms() >= deadline;
  }

  MIXR_GUARD_FORCEINLINE bool is_armed() const noexcept { return armed_ != 0; }

  MIXR_GUARD_FORCEINLINE uint32_t accumulated_flags() const noexcept {
    bool     ok = false;
    uint32_t f  = accum_flags_.get(&ok);
    return ok ? f : (THREAT_MEM_TAMPER);
  }

 private:
  uint64_t                 min_delay_ms_;
  uint64_t                 max_delay_ms_;
  uint32_t                 enforce_mask_;
  ThreatCallback           on_first_hit_;
  void*                    userdata_;
  int                      armed_;
  int                      reported_;
  ProtectedValue<uint32_t> accum_flags_;
  ProtectedValue<uint64_t> deadline_ms_;
};

/* ==================== 互锁 Guard 网络 + 校验值密钥派生源（Chang-Atallah / Arxan 理念） ==================== */

class InterlockedGuard {
 public:
  MIXR_GUARD_FORCEINLINE InterlockedGuard() noexcept
      : initialized_(false),
        base_digest_(0ULL),
        secret_salt_(0ULL),
        last_flags_(THREAT_NONE) {}

  /**
   * 初始化互锁 Guard 基线：
   * - 默认对当前主 EXE 的 .text 段建立完整性基线，也可传入自定义关键函数区间 (code_addr, code_len)；
   * - 返回的 baseline_digest() 可直接传给 ProtectedValue::bind_integrity(...) 实现校验值密钥派生耦合。
   */
  MIXR_GUARD_FORCEINLINE bool init(const void* code_addr = nullptr, size_t code_len = 0u) noexcept {
    bool ok = (code_addr && code_len > 0u) ? text_guard_.init_range(code_addr, code_len)
                                           : text_guard_.init_module_text();
    if (!ok) return false;

    clock_guard_.reset();
    secret_salt_ = runtime_random_u64();
    uint64_t d   = derive_digest(text_guard_.current_digest(), THREAT_NONE);
    base_digest_ = d;

    /* 互锁令牌绑定到实时代码摘要，并在后续每次健康 pulse 时校验并轮换 */
    health_token_.set(d ^ 0xA5A55A5AF00DF00DULL, text_guard_.current_digest());
    last_flags_  = THREAT_NONE;
    initialized_ = true;
    return true;
  }

  MIXR_GUARD_FORCEINLINE uint64_t baseline_digest() const noexcept { return base_digest_; }
  MIXR_GUARD_FORCEINLINE uint32_t last_flags() const noexcept { return last_flags_; }

  /**
   * 执行一次综合巡检脉冲，并返回实时完整性摘要（供 ProtectedValue::get_with_integrity 使用）：
   * - 环境健康且代码/内存完好时，返回精确的 baseline_digest() 并轮换内部互锁令牌；
   * - 一旦命中任何威胁（或 .text / 互锁令牌遭篡改），返回静默偏离的摘要值，
   *   使绑定到此摘要的业务 ProtectedValue / ProtectedBytes 静默读取失败。
   */
  MIXR_GUARD_FORCEINLINE uint64_t pulse(
      ScanPolicy policy           = POLICY_BALANCED,
      uint32_t*  out_flags        = nullptr,
      uint32_t   poison_mask      = THREAT_HARD_MASK,
      bool       force_in_debug   = false) noexcept {
    if (!initialized_) {
      if (out_flags) *out_flags = THREAT_NONE;
      return 0ULL;
    }

#if !MIXR_GUARD_ENABLED
    if (!force_in_debug) {
      if (out_flags) *out_flags = THREAT_NONE;
      return base_digest_;
    }
#else
    (void)force_in_debug;
#endif

    uint32_t flags = THREAT_NONE;

    /* 1. 代码段基线复核 + 全 .text 写时复制（CoW）批扫 + 构建后静态封签核验 + 互锁令牌交叉核验 */
    uint64_t live_text = text_guard_.current_digest();
    if (opaque_barrier(live_text) != opaque_barrier(text_guard_.baseline_digest())) {
      flags |= THREAT_CODE_TAMPER;
    }
    flags |= hook::scan_text_section_cow();
    if (seal::verify_all_slices_delta<0x9010u>(force_in_debug) != 0ULL) {
      flags |= THREAT_CODE_TAMPER;
    }
    bool     tok_ok = false;
    uint64_t tok    = health_token_.get_with_integrity(live_text, &tok_ok);
    if (!tok_ok || opaque_barrier(tok) != opaque_barrier(base_digest_ ^ 0xA5A55A5AF00DF00DULL)) {
      flags |= THREAT_MEM_TAMPER;
    }

    /* 2. 反调试多维扫描 */
    flags |= debug::scan_all(nullptr, true, true);

    /* 3. 反 Hook、时钟防变速与线程审计 */
    flags |= hook::check_iat_integrity();
    flags |= clock_guard_.check();
    flags |= hook::audit_process_threads();

    /* 4. 严格档追加核心系统 API 磁盘原件只读比对与 Manual-Map 扫描 */
    if (policy >= POLICY_STRICT) {
      flags |= MIXR_VERIFY_SYS_API_CLEAN(L"ntdll.dll", "NtQueryInformationProcess");
      flags |= MIXR_VERIFY_SYS_API_CLEAN(L"kernel32.dll", "GetTickCount64");
      flags |= MIXR_VERIFY_SYS_API_CLEAN(L"kernel32.dll", "VirtualProtect");
      flags |= hook::scan_manual_mapped_images();
    }

    /* 5. MCP 管道与注入模块审计（强力档追加驱动与工具进程） */
    flags |= tooling::scan_all(policy >= POLICY_PARANOID, true);

    last_flags_ = flags;
    if (out_flags) *out_flags = flags;

    uint32_t poison_bits = flags & poison_mask;
    if (poison_bits == 0u && tok_ok) {
      /* 健康脉冲：轮换互锁令牌的内存随机掩码 */
      health_token_.rotate(live_text);
      return derive_digest(live_text, THREAT_NONE);
    }
    /* 异常脉冲：将命中的威胁位混入摘要，使下游绑定容器静默解密失败 */
    return derive_digest(live_text, poison_bits | THREAT_CODE_TAMPER);
  }

 private:
  MIXR_GUARD_FORCEINLINE uint64_t derive_digest(uint64_t text_digest, uint32_t poison_bits) const noexcept {
    uint64_t mixed = hash::splitmix64(text_digest ^ secret_salt_);
    if (poison_bits != 0u) {
      mixed ^= hash::splitmix64(static_cast<uint64_t>(poison_bits) * 0x9E3779B97F4A7C15ULL);
    }
    return mixed;
  }

  bool                     initialized_;
  hook::CodeRegionGuard    text_guard_;
  hook::ClockWatchdog      clock_guard_;
  ProtectedValue<uint64_t> health_token_;
  uint64_t                 base_digest_;
  uint64_t                 secret_salt_;
  uint32_t                 last_flags_;
};

} /* namespace guard */
} /* namespace mixr */

/* 开箱即用通用运行时门面（GuardEngine）与零样板一键接入层（MIXR_GUARD_BOOTSTRAP / START / RUN_PROTECTED / SealedVar） */
#include "guard_engine.hpp"
#include "guard_easy.hpp"

#endif /* MIXR_GUARD_HPP */

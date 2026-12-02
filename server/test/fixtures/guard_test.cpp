/**
 * MixrGuard 独立防破解模块自动化测试驱动（全 4 阶段：8 大防御维度全覆盖）
 * - 完全不引入 mixrauth.h，仅依赖默认 kernel32.lib，验证双向零依赖；
 * - 通过一键聚合总头 guard/mixrguard.hpp 覆盖全部 8 个维度。
 */
#define MIXR_GUARD_ENABLED 1

#include "guard/mixrguard.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace mixr::guard;

MIXR_GUARD_INSTALL_TLS()
MIXR_GUARD_DEFINE_SEAL(true)

static int g_dispatch_hit = 0;
static void test_real_handler(int v) noexcept { g_dispatch_hit = v + 100; }
static void test_poison_handler(int v) noexcept { g_dispatch_hit = -(v + 1); }

static int fail(const char* tag, const char* detail) {
  std::fprintf(stderr, "[GUARD_FAIL] %s: %s\n", tag, detail ? detail : "");
  return 1;
}

struct DemoPod {
  uint32_t level;
  uint64_t quota;
};

struct HideThreadResult {
  uint32_t flags;
  bool     verified;
};

static DWORD WINAPI hide_worker_proc(LPVOID param) {
  HideThreadResult* res = static_cast<HideThreadResult*>(param);
  res->flags            = debug::hide_thread_from_debugger(GetCurrentThread(), &res->verified);
  return 0;
}

MIXR_GUARD_NOINLINE static uint32_t verify_legit_caller_fn(void) noexcept {
  return MIXR_VERIFY_CALLER_LEGIT();
}

MIXR_GUARD_NOINLINE static int patchable_target_fn(int x) noexcept {
  volatile int v = x * 3 + 7;
  v ^= 0x5A;
  v += 11;
  return v;
}

int main(int argc, char** argv) {
  /* 独立子模式：实测开启 ProhibitDynamicCode 后，内核直接拦截 RWX 动态代码页分配 */
  if (argc >= 2 && std::strcmp(argv[1], "--strict-dyn") == 0) {
    HardenOptions opts{};
    opts.prohibit_dynamic_code = true;
    HardenReport rep = harden_process(opts);
    if (!rep.cwd_dll_search_disabled || !rep.image_load_policy_applied || !rep.extension_points_disabled ||
        !rep.dacl_restricted || !rep.dynamic_code_prohibited) {
      return fail("harden_strict_dyn", "expected all kernel mitigations including ProhibitDynamicCode to succeed");
    }
    void* rwx = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (rwx != nullptr) {
      VirtualFree(rwx, 0, MEM_RELEASE);
      return fail("harden_rwx_not_blocked", "VirtualAlloc(RWX) should have been blocked by OS kernel");
    }
    std::printf("GUARD_STRICT_DYN_OK\n");
    return 0;
  }

  /* 独立子模式：在被外部测试静态篡改 .text 1 字节后运行，验证构建后静态封签与 GuardEngine 静默毒化精准捕获 */
  if (argc >= 2 && std::strcmp(argv[1], "--expect-seal-tamper") == 0) {
    if (!seal::is_sealed()) {
      return fail("seal_tamper_not_sealed", "expected sealed binary");
    }
    if (seal::verify_all_slices_delta<0x7777u>(true) == 0ULL) {
      return fail("seal_tamper_missed", "static 1-byte .text patch was NOT detected by binary_seal");
    }
    GuardEngine eng;
    GuardConfig ecfg{};
    ecfg.policy          = POLICY_BALANCED;
    ecfg.harden_on_start = false;
    ecfg.hide_main_thread = false;
    ecfg.enable_watchdog = false;
    ecfg.exit_on_enforce = false;
    eng.start(ecfg);
    bool     poisoned = eng.is_poisoned();
    uint32_t acc      = eng.accumulated_flags();
    eng.stop();
    if (!poisoned || (acc & THREAT_CODE_TAMPER) == 0u) {
      return fail("seal_tamper_engine", "GuardEngine did not poison on static .text patch");
    }
    /* 白盒核心实测：静态篡改 .text 分片 0 仅 1 字节后，MIXR_SEAL_STR(0u, ...) 必须无需任何条件判断直接解成乱码！ */
    constexpr uint32_t kWbExpHashTamper = hash::fnv1a_32("WHITEBOX_SEAL_SECRET_8842");
    auto               wb_tampered      = MIXR_SEAL_STR(0u, "WHITEBOX_SEAL_SECRET_8842");
    if (hash::fnv1a_32_rt(wb_tampered.c_str()) == kWbExpHashTamper) {
      return fail("seal_whitebox_not_corrupted", "MIXR_SEAL_STR still decrypted plaintext despite static .text slice 0 patch");
    }
    std::printf("GUARD_STATIC_PATCH_CAUGHT_OK\n");
    return 0;
  }

  /* 0. MIXR_GUARD_INSTALL_TLS() 的 TLS Callback 必须早于 main() 触发且正常环境下无误报 */
  if (detail::tls_proof_state().ran_proof != detail::expected_tls_proof()) {
    return fail("tls_not_executed", "TLS callback did not execute or proof mismatch before main()");
  }
  if (detail::tls_proof_state().early_flags != THREAT_NONE) {
    return fail("tls_false_positive", "TLS probe reported unexpected threat in clean run");
  }

  /* 1. guard_common: KUSER_SHARED_DATA 单调时钟 & 熵源 */
  {
    uint64_t t_api   = GetTickCount64();
    uint64_t t_kuser = kuser::tick_count_ms();
    uint64_t diff    = (t_api >= t_kuser) ? (t_api - t_kuser) : (t_kuser - t_api);
    if (diff > 100ULL) {
      return fail("kuser_tick_mismatch", "KUSER_SHARED_DATA tick diverged from GetTickCount64");
    }
    uint64_t it1 = kuser::interrupt_time_ms();
    Sleep(25);
    uint64_t it2 = kuser::interrupt_time_ms();
    if (it1 == 0ULL || it2 < it1 + 10ULL) {
      return fail("kuser_interrupt_time", "InterruptTime did not advance across Sleep");
    }
    if (kuser::tick_multiplier() == 0u || kuser::nt_major_version() < 6u) {
      return fail("kuser_meta", "unexpected KUSER_SHARED_DATA metadata");
    }
    uint64_t r1 = runtime_random_u64();
    uint64_t r2 = runtime_random_u64();
    uint64_t r3 = runtime_random_u64();
    if (r1 == 0ULL || r2 == 0ULL || r1 == r2 || r2 == r3) {
      return fail("runtime_random", "entropy outputs collided or zero");
    }
  }

  /* 2. obf_string: 运行期正确解密 + 析构后栈擦除（明文不落 .exe 由外层 Node 测试扫二进制校验） */
  {
    auto s1 = MIXR_STR("SECRET_MIXR_URL_998172");
    auto s2 = MIXR_STR("SUPER_SECRET_PUBKEY_XYZ");
    auto w1 = MIXR_WSTR(L"SECRET_WIDE_PATH_7741");

    constexpr uint32_t kExpS1 = hash::fnv1a_32("SECRET_MIXR_URL_998172");
    constexpr uint32_t kExpS2 = hash::fnv1a_32("SUPER_SECRET_PUBKEY_XYZ");
    constexpr uint32_t kExpW1 = hash::fnv1a_32_ci("SECRET_WIDE_PATH_7741");

    if (s1.size() != 22u || s1.c_str()[0] != 'S' || s1.c_str()[7] != 'M' || s1.c_str()[21] != '2') {
      return fail("obf_str_ascii1", s1.c_str());
    }
    if (hash::fnv1a_32_rt(s1.c_str()) != kExpS1) {
      return fail("obf_str_ascii1_hash", "hash mismatch");
    }
    if (hash::fnv1a_32_rt(s2.c_str()) != kExpS2) {
      return fail("obf_str_ascii2_hash", "hash mismatch");
    }
    if (w1.size() != 21u || w1.c_str()[0] != L'S' || w1.c_str()[12] != L'P' || w1.c_str()[20] != L'1') {
      return fail("obf_str_wide", "wide decrypt mismatch");
    }
    if (hash::fnv1a_32_ci_w(w1.c_str(), 64u) != kExpW1) {
      return fail("obf_str_wide_hash", "wide hash mismatch");
    }
  }

  /* 3. api_resolver: 加密名称动态解析（不进 IAT）+ System32 路径核验 */
  {
    using PfnNtQueryInformationProcess = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    using PfnGetCurrentProcessId       = DWORD(WINAPI*)(void);

    auto pNtQip = MIXR_RESOLVE_SYS_API(L"ntdll.dll", "NtQueryInformationProcess", PfnNtQueryInformationProcess);
    if (!pNtQip) {
      return fail("api_resolve_ntqip", "failed to resolve target nt api");
    }
    auto pGetPid = MIXR_LOAD_SYS_API(L"kernel32.dll", "GetCurrentProcessId", PfnGetCurrentProcessId);
    if (!pGetPid || pGetPid() != GetCurrentProcessId()) {
      return fail("api_resolve_getpid", "resolved GetCurrentProcessId mismatch");
    }

    auto ntdll_w = MIXR_WSTR(L"ntdll.dll");
    auto k32_w   = MIXR_WSTR(L"kernel32.dll");
    if (!api::verify_system_dll_path(ntdll_w.c_str()) || !api::verify_system_dll_path(k32_w.c_str())) {
      return fail("api_verify_sysdir_ok", "system DLL path unexpectedly rejected");
    }
    if (api::verify_module_in_system_dir(GetModuleHandleW(nullptr))) {
      return fail("api_verify_sysdir_reject_exe", "temp exe should not pass System32 check");
    }
  }

  /* 4. opaque_mba: MBA 算术等价性 + 环境绑定不透明谓词 */
  {
    const uint64_t cases[] = {
        0ULL, 1ULL, 2ULL, 7ULL, 0x123456789ABCDEF0ULL,
        0x7FFFFFFFFFFFFFFFULL, 0x8000000000000000ULL, 0xFFFFFFFFFFFFFFFFULL};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
      for (size_t j = 0; j < sizeof(cases) / sizeof(cases[0]); ++j) {
        uint64_t a = cases[i];
        uint64_t b = cases[j];
        if (mba::add64(a, b) != (a + b)) return fail("mba_add64", "mismatch");
        if (mba::sub64(a, b) != (a - b)) return fail("mba_sub64", "mismatch");
        if (mba::xor64(a, b) != (a ^ b)) return fail("mba_xor64", "mismatch");
      }
    }
    if (!mba::opaque_true<0x1122334455667788ULL>() || mba::opaque_false<0x8877665544332211ULL>()) {
      return fail("opaque_predicates", "invariant predicate failed");
    }
    int zero = opaque_barrier(0);
    int one  = opaque_barrier(1);
    if (!MIXR_OPAQUE_EQ(zero, 0) || MIXR_OPAQUE_EQ(zero, 1)) return fail("opaque_eq", "eq failed");
    if (!MIXR_OPAQUE_NEQ(zero, one) || MIXR_OPAQUE_NEQ(one, 1)) return fail("opaque_neq", "neq failed");
    if (!MIXR_OPAQUE_TRUE(one == 1) || MIXR_OPAQUE_TRUE(one == 0)) return fail("opaque_true", "truthy failed");
  }

  /* 5. protected_mem: 动态随机掩码 + 轮换 + 模拟 CE 内存篡改拦截 + 校验值密钥派生耦合 */
  {
    ProtectedValue<int> flag(1);
    bool                valid = false;
    if (!flag.is_intact() || flag.get(&valid) != 1 || !valid) {
      return fail("pmem_val_init", "initial read failed");
    }

    uint8_t snap1[sizeof(ProtectedValue<int>)];
    uint8_t snap2[sizeof(ProtectedValue<int>)];
    std::memcpy(snap1, &flag, sizeof(snap1));
    if (!flag.rotate()) return fail("pmem_rotate", "rotate failed");
    std::memcpy(snap2, &flag, sizeof(snap2));
    if (std::memcmp(snap1, snap2, sizeof(snap1)) == 0) {
      return fail("pmem_rotate_static", "raw bytes did not change after rotate()");
    }
    if (flag.get(&valid) != 1 || !valid) {
      return fail("pmem_after_rotate", "value corrupted after rotate");
    }

    const uint64_t good_digest = 0xDEADBEEFCAFE1234ULL;
    const uint64_t bad_digest  = 0xDEADBEEFCAFE1235ULL;
    if (!flag.bind_integrity(good_digest)) return fail("pmem_bind", "bind_integrity failed");

    uint8_t raw_obj[sizeof(ProtectedValue<int>)];
    std::memcpy(raw_obj, &flag, sizeof(raw_obj));
    for (size_t off = 0; off + sizeof(uint64_t) <= sizeof(raw_obj); ++off) {
      uint64_t w = 0;
      std::memcpy(&w, raw_obj + off, sizeof(w));
      if (w == good_digest) {
        return fail("pmem_digest_leak", "integrity digest leaked in plaintext inside object");
      }
    }
    if (flag.get_with_integrity(good_digest, &valid) != 1 || !valid) {
      return fail("pmem_coupled_ok", "expected valid read with matching digest");
    }
    if (flag.get_with_integrity(bad_digest, &valid) != 0 || valid) {
      return fail("pmem_coupled_tamper", "mismatched digest must silently fail");
    }

    volatile uint8_t* raw_ptr = reinterpret_cast<volatile uint8_t*>(&flag);
    raw_ptr[0] ^= 0x01u;
    if (flag.is_intact(good_digest)) {
      return fail("pmem_ce_tamper_intact", "tampered ProtectedValue reported intact");
    }
    if (flag.get_with_integrity(good_digest, &valid) != 0 || valid) {
      return fail("pmem_ce_tamper_read", "tampered ProtectedValue returned valid");
    }

    ProtectedValue<DemoPod> pod(DemoPod{7u, 9001ULL});
    DemoPod                 out_pod = pod.get(&valid);
    if (!valid || out_pod.level != 7u || out_pod.quota != 9001ULL) {
      return fail("pmem_pod", "POD roundtrip failed");
    }

    ProtectedBytes<96> secret_box;
    auto               secret_s = MIXR_STR("DEMO-SECRET-TOKEN-4421");
    if (!secret_box.set_cstr(secret_s.c_str(), good_digest)) {
      return fail("pbytes_set", "set_cstr failed");
    }
    if (!secret_box.rotate(good_digest)) {
      return fail("pbytes_rotate", "rotate failed");
    }
    char   out_buf[96];
    size_t out_len = 0;
    if (!secret_box.read_into(out_buf, sizeof(out_buf), &out_len, good_digest) ||
        out_len != secret_s.size() + 1u ||
        std::strcmp(out_buf, secret_s.c_str()) != 0) {
      return fail("pbytes_read_ok", "read_into mismatch");
    }
    secure_zero(out_buf, sizeof(out_buf));

    if (secret_box.read_into(out_buf, sizeof(out_buf), &out_len, bad_digest)) {
      return fail("pbytes_bad_digest", "mismatched digest should fail");
    }
    volatile uint8_t* box_ptr = reinterpret_cast<volatile uint8_t*>(&secret_box);
    box_ptr[3] ^= 0x80u;
    if (secret_box.is_intact(good_digest) || secret_box.read_into(out_buf, sizeof(out_buf), &out_len, good_digest)) {
      return fail("pbytes_ce_tamper", "tampered ProtectedBytes should fail");
    }
  }

  /* 6. 阶段 2: anti_debug 多维检测（正常环境零误报 + 模拟 PAGE_GUARD 精准捕获 + ThreadHideFromDebugger 反向核验） */
  {
    uint32_t dbg_flags = debug::scan_all(reinterpret_cast<const void*>(&main), true);
    if (dbg_flags != THREAT_NONE) {
      char em[64];
      std::snprintf(em, sizeof(em), "unexpected threat flags 0x%08X", dbg_flags);
      return fail("anti_debug_clean_run", em);
    }

    /* 实测模拟对内存页设置 PAGE_GUARD（VEH / 内存断点行为） */
    void* guard_page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!guard_page) return fail("page_guard_alloc", "VirtualAlloc failed");
    DWORD old_prot = 0;
    if (!VirtualProtect(guard_page, 4096, PAGE_READWRITE | PAGE_GUARD, &old_prot)) {
      VirtualFree(guard_page, 0, MEM_RELEASE);
      return fail("page_guard_protect", "VirtualProtect failed");
    }
    if (debug::check_page_guard(guard_page) != THREAT_PAGE_GUARD) {
      VirtualFree(guard_page, 0, MEM_RELEASE);
      return fail("page_guard_detect", "failed to detect PAGE_GUARD");
    }
    VirtualProtect(guard_page, 4096, PAGE_READWRITE, &old_prot);
    if (debug::check_page_guard(guard_page) != THREAT_NONE) {
      VirtualFree(guard_page, 0, MEM_RELEASE);
      return fail("page_guard_cleared", "PAGE_GUARD false positive after clear");
    }
    VirtualFree(guard_page, 0, MEM_RELEASE);

    /* 实测独立工作线程存活并发期间执行全线程 DR0-DR3 硬件断点扫描（零死锁、零误报） */
    HANDLE evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!evt) return fail("all_threads_evt", "CreateEventW failed");
    auto wait_proc = [](LPVOID p) -> DWORD {
      WaitForSingleObject(static_cast<HANDLE>(p), 5000);
      return 0;
    };
    HANDLE sibling = CreateThread(nullptr, 0, wait_proc, evt, 0, nullptr);
    if (!sibling) {
      CloseHandle(evt);
      return fail("all_threads_spawn", "CreateThread failed");
    }
    uint32_t hwbp_all = debug::check_all_threads_hardware_breakpoints();
    SetEvent(evt);
    WaitForSingleObject(sibling, 5000);
    CloseHandle(sibling);
    CloseHandle(evt);
    if (hwbp_all != THREAT_NONE) {
      return fail("all_threads_hwbp_clean", "unexpected HWBP hit on clean sibling thread");
    }

    /* 实测独立工作线程设置 ThreadHideFromDebugger 并反向核验置位成功 */
    HideThreadResult hres{0xFFFFFFFFu, false};
    HANDLE           ht = CreateThread(nullptr, 0, hide_worker_proc, &hres, 0, nullptr);
    if (!ht) return fail("hide_thread_spawn", "CreateThread failed");
    WaitForSingleObject(ht, 5000);
    CloseHandle(ht);
    if (hres.flags != THREAT_NONE || !hres.verified) {
      return fail("hide_thread_verify", "ThreadHideFromDebugger verify-back failed");
    }
  }

  /* 7. 阶段 3: anti_hook 全面实测（在 harden_process 禁用 RWX 前执行模拟攻击测试） */
  {
    /* 7a. 正常环境零误报：IAT / 系统 API 磁盘原件只读比对（含转发导出） / 返回地址 / 线程入口 / Manual-Map / 时钟 */
    if (hook::check_iat_integrity() != THREAT_NONE) {
      return fail("hook_iat_clean", "unexpected IAT anomaly on clean process");
    }
    if (MIXR_VERIFY_SYS_API_CLEAN(L"ntdll.dll", "NtQueryInformationProcess") != THREAT_NONE) {
      return fail("hook_sys_ntqip_clean", "clean ntdll API flagged as hooked");
    }
    if (MIXR_VERIFY_SYS_API_CLEAN(L"kernel32.dll", "GetTickCount64") != THREAT_NONE) {
      return fail("hook_sys_tick64_clean", "clean forwarded kernel32->kernelbase API flagged");
    }
    if (verify_legit_caller_fn() != THREAT_NONE) {
      return fail("hook_caller_legit", "legitimate caller rejected");
    }
    if (hook::audit_process_threads() != THREAT_NONE) {
      return fail("hook_audit_threads", "legitimate threads flagged");
    }
    if (hook::scan_manual_mapped_images() != THREAT_NONE) {
      return fail("hook_manual_map_clean", "false positive in manual-map scan");
    }
    if (hook::scan_text_section_cow() != THREAT_NONE) {
      return fail("hook_text_cow_clean", "false positive in full .text CoW scan before tamper");
    }

    /* 7a-2. 在永久触发 .text CoW 改页模拟之前，先验证干净进程下 InterlockedGuard 健康脉冲与活体 MCP 管道毒化 */
    {
      InterlockedGuard ig;
      if (!ig.init()) return fail("interlocked_init", "InterlockedGuard init failed");
      ProtectedValue<int> biz_tier(9, ig.baseline_digest());

      uint32_t pulse_flags = 0xFFFFFFFFu;
      uint64_t live_d      = ig.pulse(POLICY_STRICT, &pulse_flags);
      bool     tier_ok     = false;
      if (pulse_flags != THREAT_NONE || live_d != ig.baseline_digest() ||
          biz_tier.get_with_integrity(live_d, &tier_ok) != 9 || !tier_ok) {
        char em[64];
        std::snprintf(em, sizeof(em), "healthy pulse mismatch flags=0x%08X", pulse_flags);
        return fail("interlocked_healthy_pulse", em);
      }

      auto   fake_pipe_name = MIXR_WSTR(L"\\\\.\\pipe\\ce_mcp_test_probe_99");
      HANDLE hPipe          = CreateNamedPipeW(
          fake_pipe_name.c_str(),
          PIPE_ACCESS_INBOUND,
          PIPE_TYPE_BYTE | PIPE_NOWAIT,
          1,
          256,
          256,
          0,
          nullptr);
      if (hPipe == INVALID_HANDLE_VALUE) return fail("interlocked_pipe_create", "CreateNamedPipeW failed");
      uint64_t poisoned_d = ig.pulse(POLICY_BALANCED, &pulse_flags, THREAT_HARD_MASK | THREAT_MCP_PIPE);
      CloseHandle(hPipe);

      if ((pulse_flags & THREAT_MCP_PIPE) == 0u || poisoned_d == ig.baseline_digest()) {
        return fail("interlocked_poison_digest", "expected digest to diverge on MCP pipe hit");
      }
      if (biz_tier.get_with_integrity(poisoned_d, &tier_ok) != 0 || tier_ok) {
        return fail("interlocked_silent_fail", "bound ProtectedValue did not silently fail on poisoned digest");
      }
    }

    /* 7a-3. GuardEngine 通用独立引擎全流程验证（无 mixrauth 依赖：函数监控 + API 监控 + 守护线程 + peer_ping + 自动延迟处置） */
    {
      struct EngCbState {
        volatile LONG threat_hits;
        volatile LONG enforce_hits;
        uint32_t      threat_flags;
        uint32_t      enforce_flags;
      } st{0, 0, THREAT_NONE, THREAT_NONE};

      auto on_th = [](uint32_t f, const char* /*reason*/, void* ud) {
        auto* s = static_cast<EngCbState*>(ud);
        s->threat_flags |= f;
        InterlockedIncrement(&s->threat_hits);
      };
      auto on_en = [](uint32_t f, void* ud) {
        auto* s = static_cast<EngCbState*>(ud);
        s->enforce_flags |= f;
        InterlockedIncrement(&s->enforce_hits);
      };

      GuardEngine eng;
      if (!eng.watch_function(&patchable_target_fn)) {
        return fail("engine_watch_fn", "watch_function failed");
      }
      if (!MIXR_GUARD_WATCH_SYS_API(eng, L"ntdll.dll", "NtQueryInformationProcess")) {
        return fail("engine_watch_api", "MIXR_GUARD_WATCH_SYS_API failed");
      }

      GuardConfig ecfg{};
      ecfg.policy               = POLICY_STRICT;
      ecfg.harden_on_start      = false; /* 留待 7c 模拟 .text 修改后再于步骤 9 测试 harden_process */
      ecfg.hide_main_thread     = false;
      ecfg.enable_watchdog      = true;
      ecfg.watchdog_interval_ms = 200u;
      ecfg.min_enforce_delay_ms = 120ULL;
      ecfg.max_enforce_delay_ms = 200ULL;
      ecfg.exit_on_enforce      = false;
      ecfg.on_threat            = on_th;
      ecfg.on_enforce           = on_en;
      ecfg.userdata             = &st;
      if (!eng.start(ecfg)) return fail("engine_start", "GuardEngine start failed");

      eng.enable_peer_watchdog(60000ULL);
      if (!eng.peer_ping()) return fail("engine_peer_ping", "peer_ping failed on healthy engine");

      uint64_t live_d = 0ULL;
      if (!MIXR_GUARD_GATE(eng, &live_d) || live_d != eng.baseline_digest()) {
        eng.stop();
        return fail("engine_gate_healthy", "MIXR_GUARD_GATE failed on healthy process");
      }
      uint64_t inline_d = 0ULL;
      if (!MIXR_GUARD_INLINE_GATE(eng, 0x4101u, 2u, &inline_d) || inline_d != eng.baseline_digest() || eng.is_poisoned()) {
        eng.stop();
        return fail("engine_inline_gate_healthy", "MIXR_GUARD_INLINE_GATE failed on healthy process");
      }

      /* 模拟活体 CE-MCP 管道，验证独立后台隐藏守护线程在无主线程操作时自动捕获并延迟触发 on_enforce */
      auto   pipe_nm = MIXR_WSTR(L"\\\\.\\pipe\\ce_mcp_engine_e2e_88");
      HANDLE hp      = CreateNamedPipeW(
          pipe_nm.c_str(), PIPE_ACCESS_INBOUND, PIPE_TYPE_BYTE | PIPE_NOWAIT, 1, 256, 256, 0, nullptr);
      if (hp == INVALID_HANDLE_VALUE) {
        eng.stop();
        return fail("engine_pipe_create", "CreateNamedPipeW failed");
      }
      for (int wait_i = 0; wait_i < 25 && InterlockedCompareExchange(&st.enforce_hits, 0, 0) == 0; ++wait_i) {
        Sleep(100);
      }
      CloseHandle(hp);
      eng.stop();

      if (InterlockedCompareExchange(&st.threat_hits, 0, 0) != 1 || (st.threat_flags & THREAT_MCP_PIPE) == 0u) {
        return fail("engine_auto_threat", "watchdog did not fire on_threat for live MCP pipe");
      }
      if (InterlockedCompareExchange(&st.enforce_hits, 0, 0) != 1 || (st.enforce_flags & THREAT_MCP_PIPE) == 0u) {
        return fail("engine_auto_enforce", "watchdog did not fire delayed on_enforce for live MCP pipe");
      }
    }

    /* 7a-4. 阶段 5：静态封签完好核验 + anti_net 零误报防环回 IP 别名劫持 + obf_flow (ObfCall/KeyedDispatch/CFF/HoneyTrap) */
    {
      if (!seal::is_sealed()) {
        return fail("seal_not_applied", "guard_test.exe should have been sealed by mixr_seal");
      }
      if (seal::verify_slice_delta<0x3100u, 0u>(true) != 0ULL ||
          seal::verify_slice_delta<0x3101u, 5u>(true) != 0ULL ||
          seal::verify_all_slices_delta<0x3102u>(true) != 0ULL) {
        return fail("seal_clean_verify", "clean sealed binary failed verify_slice_delta");
      }

      /* 白盒代码哈希直解字符串（无条件跳转）：完好封签下准确还原，且二进制中零明文 */
      {
        constexpr uint32_t kWbExpHash = hash::fnv1a_32("WHITEBOX_SEAL_SECRET_8842");
        auto               wb_ok      = MIXR_SEAL_STR(0u, "WHITEBOX_SEAL_SECRET_8842");
        if (hash::fnv1a_32_rt(wb_ok.c_str()) != kWbExpHash) {
          return fail("seal_whitebox_str_ok", "MIXR_SEAL_STR failed to decrypt on intact sealed binary");
        }
        /* 若叠加非零 fault_mask，无分支自动解成乱码 */
        auto wb_bad = MIXR_SEAL_STR_EX(0u, "WHITEBOX_SEAL_SECRET_8842", 0x1ULL);
        if (hash::fnv1a_32_rt(wb_bad.c_str()) == kWbExpHash) {
          return fail("seal_whitebox_str_fault", "MIXR_SEAL_STR_EX did not corrupt on non-zero fault_mask");
        }
      }

      /* 函数入口动态解密凭据 flow::EntryReceipt：正常执行解出精确密钥；模拟入口 patch `return 1` 解不出密钥 */
      {
        const uint64_t exp_sec   = 0x9182736455A6B7C8ULL;
        const uint64_t work_prf  = 0xF0E1D2C3B4A59687ULL;
        flow::EntryReceipt rcpt;
        rcpt.prepare(exp_sec);
        /* 模拟入口被 patch 为 `mov eax, 1; ret`（未调用 begin_callee / fulfill） */
        if (rcpt.consume(work_prf) == exp_sec) {
          return fail("entry_receipt_bypass", "unfulfilled EntryReceipt unexpectedly matched secret");
        }
        /* 正常走完入口解算与业务履行 */
        uint64_t em = rcpt.begin_callee<0x3190u, 0u>(true);
        rcpt.fulfill(em, work_prf);
        if (rcpt.consume(work_prf) != exp_sec) {
          return fail("entry_receipt_ok", "fulfilled EntryReceipt failed to recover secret");
        }
        rcpt.clear();
      }

      /* anti_net：本地开发地址豁免（零误伤）、远端非本机公网 IP 放行、本机非环回网卡 IP 伪装远端立即触发 THREAT_NET_HIJACK */
      if (net::check_endpoint_hijack("http://127.0.0.1:8080", true) != THREAT_NONE ||
          net::check_endpoint_hijack("http://localhost:3000", true) != THREAT_NONE ||
          net::check_endpoint_hijack("http://203.0.113.99:80", true) != THREAT_NONE) {
        return fail("anti_net_clean", "false positive in check_endpoint_hijack");
      }
      /* 枚举当前主机真实存在的任一非 127.x 本机网卡 IP，模拟远端 IP 被绑到本机环回/网卡别名的场景 */
      {
        auto pGetIp = MIXR_LOAD_SYS_API(L"iphlpapi.dll", "GetIpAddrTable", net::detail::PfnGetIpAddrTable);
        if (pGetIp) {
          alignas(8) uint8_t buf[4096];
          ULONG              sz = static_cast<ULONG>(sizeof(buf));
          if (pGetIp(reinterpret_cast<net::detail::MibIpAddrTableMini*>(buf), &sz, FALSE) == NO_ERROR) {
            const auto* tbl = reinterpret_cast<const net::detail::MibIpAddrTableMini*>(buf);
            for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
              uint32_t ip = tbl->table[i].dwAddr;
              uint8_t  a  = static_cast<uint8_t>(ip & 0xFFu);
              uint8_t  b  = static_cast<uint8_t>((ip >> 8) & 0xFFu);
              uint8_t  c  = static_cast<uint8_t>((ip >> 16) & 0xFFu);
              uint8_t  d  = static_cast<uint8_t>((ip >> 24) & 0xFFu);
              if (a != 0u && a != 127u) {
                char fake_remote[64];
                std::snprintf(fake_remote, sizeof(fake_remote), "http://%u.%u.%u.%u:80", a, b, c, d);
                if (net::check_endpoint_hijack(fake_remote, true) != THREAT_NET_HIJACK) {
                  return fail("anti_net_local_alias", "failed to detect local-adapter IP alias hijack");
                }
                break;
              }
            }
          }
        }
      }

      /* obf_flow：MIXR_OBF_CALL + KeyedDispatchEntry 无分支切换 + MIXR_CFF 状态机 + HoneyTrapU64 蜜罐捕获 */
      if (MIXR_OBF_CALL(&patchable_target_fn, 0x1122334455667788ULL)(5) != patchable_target_fn(5)) {
        return fail("obf_call_roundtrip", "MIXR_OBF_CALL mismatch");
      }
      using TestFn = void (*)(int) noexcept;
      flow::KeyedDispatchEntry<TestFn> disp;
      disp.bind(&test_real_handler, &test_poison_handler, 0xCAFEBABE12345678ULL);
      g_dispatch_hit = 0;
      disp.resolve(0xCAFEBABE12345678ULL)(7);
      if (g_dispatch_hit != 107) return fail("keyed_dispatch_real", "expected real handler on matching key");
      disp.resolve(0xCAFEBABE12345679ULL)(7);
      if (g_dispatch_hit != -8) return fail("keyed_dispatch_poison", "expected poison handler on mismatched key");

      int cff_acc = 0;
      MIXR_CFF_BEGIN(0x51A7E1C3u, 10u)
        MIXR_CFF_CASE(10u) { cff_acc += 3; MIXR_CFF_NEXT(0x51A7E1C3u, 20u); }
        MIXR_CFF_CASE(20u) { cff_acc *= 4; MIXR_CFF_NEXT(0x51A7E1C3u, 30u); }
        MIXR_CFF_CASE(30u) { cff_acc += 5; MIXR_CFF_BREAK(0x51A7E1C3u); }
      MIXR_CFF_END()
      if (cff_acc != 17) return fail("obf_cff_machine", "MIXR_CFF state machine produced wrong value");

      flow::HoneyTrapU64 honey(0ULL);
      if (honey.check() != THREAT_NONE) return fail("honey_clean", "clean HoneyTrap flagged");
      volatile uint64_t* raw_honey = reinterpret_cast<volatile uint64_t*>(&honey);
      *raw_honey = 1ULL;
      if (honey.check() != THREAT_HONEY_TRIGGERED) return fail("honey_tamper", "tampered HoneyTrap missed");
      honey.reset(0ULL);
      if (honey.check() != THREAT_NONE) return fail("honey_reset", "reset HoneyTrap still flagged");
    }

    hook::ClockWatchdog cw;
    Sleep(30);
    if (cw.check(500ULL) != THREAT_NONE) {
      return fail("hook_clock_clean", "clean clock flagged as speedhack");
    }
    if (hook::ClockWatchdog::evaluate_drift(100ULL, 5000ULL, 500ULL) != THREAT_SPEEDHACK) {
      return fail("hook_clock_speedhack", "simulated speedhack missed");
    }

    /* 7b. 建立主模块 .text 代码基线 + 绑定到 ProtectedValue（校验值密钥派生耦合） */
    hook::CodeRegionGuard text_guard;
    if (!text_guard.init_module_text() || text_guard.check() != THREAT_NONE) {
      return fail("hook_text_guard_init", "CodeRegionGuard init_module_text failed");
    }
    ProtectedValue<int> coupled_vip(42, text_guard.current_digest());
    bool                vip_ok = false;
    if (coupled_vip.get_with_integrity(text_guard.current_digest(), &vip_ok) != 42 || !vip_ok) {
      return fail("hook_coupled_ok", "integrity-coupled ProtectedValue failed before tamper");
    }

    /* 确认干净函数与系统 API 的头部检测和 CoW 物理页均正常 */
    if (patchable_target_fn(5) != ((5 * 3 + 7) ^ 0x5A) + 11) {
      return fail("hook_target_sanity", "target sanity check failed");
    }
    if (hook::check_function_prologue(reinterpret_cast<const void*>(&patchable_target_fn)) != THREAT_NONE) {
      return fail("hook_prologue_clean", "clean function prologue flagged");
    }
    bool ws_checked = false;
    void* pNtQipAddr = MIXR_RESOLVE_SYS_API(L"ntdll.dll", "NtQueryInformationProcess", void*);
    if (pNtQipAddr && hook::is_page_cow_modified(pNtQipAddr, &ws_checked) && ws_checked) {
      return fail("hook_ntdll_cow_clean", "clean ntdll page unexpectedly marked non-shared");
    }

    /* 7c. 真实模拟攻击：对自身函数写入 0xCC 软断点与 12 字节 MinHook 跳板，验证 4 重防线同时抓获 */
    uint8_t* fn_bytes = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(&patchable_target_fn));
    uint8_t  orig_16[16];
    std::memcpy(orig_16, fn_bytes, sizeof(orig_16));
    DWORD old_prot = 0;
    if (!VirtualProtect(fn_bytes, sizeof(orig_16), PAGE_EXECUTE_READWRITE, &old_prot)) {
      return fail("hook_sim_vprot", "VirtualProtect failed for tamper simulation");
    }

    /* 模拟 0xCC INT3 软断点 */
    fn_bytes[0] = 0xCCu;
    FlushInstructionCache(GetCurrentProcess(), fn_bytes, sizeof(orig_16));
    if (hook::check_function_prologue(fn_bytes) != THREAT_CODE_TAMPER) {
      std::memcpy(fn_bytes, orig_16, sizeof(orig_16));
      VirtualProtect(fn_bytes, sizeof(orig_16), old_prot, &old_prot);
      return fail("hook_sim_int3", "0xCC software breakpoint not detected");
    }
    if (text_guard.check() != THREAT_CODE_TAMPER) {
      std::memcpy(fn_bytes, orig_16, sizeof(orig_16));
      VirtualProtect(fn_bytes, sizeof(orig_16), old_prot, &old_prot);
      return fail("hook_sim_text_hash", "CodeRegionGuard missed 1-byte .text patch");
    }
    /* 校验值密钥派生耦合：.text 仅被改 1 字节，加密业务变量静默失效 */
    if (coupled_vip.get_with_integrity(text_guard.current_digest(), &vip_ok) != 0 || vip_ok) {
      std::memcpy(fn_bytes, orig_16, sizeof(orig_16));
      VirtualProtect(fn_bytes, sizeof(orig_16), old_prot, &old_prot);
      return fail("hook_sim_coupled_fail", "integrity-coupled ProtectedValue did not poison on .text patch");
    }

    /* 模拟 MinHook / Frida 12 字节 mov rax, imm64; jmp rax 绝对跳板 */
    const uint8_t fake_trampoline[12] = {0x48u, 0xB8u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u, 0x00u, 0xFFu, 0xE0u};
    std::memcpy(fn_bytes, fake_trampoline, sizeof(fake_trampoline));
    FlushInstructionCache(GetCurrentProcess(), fn_bytes, sizeof(orig_16));
    if (hook::check_function_prologue(fn_bytes) != THREAT_CODE_TAMPER) {
      std::memcpy(fn_bytes, orig_16, sizeof(orig_16));
      VirtualProtect(fn_bytes, sizeof(orig_16), old_prot, &old_prot);
      return fail("hook_sim_trampoline", "12-byte inline hook trampoline not detected");
    }

    /* 恢复原字节与只读执行权限：哈希复原，但 QueryWorkingSetEx CoW 仍能捕获该页发生过写时复制！ */
    std::memcpy(fn_bytes, orig_16, sizeof(orig_16));
    FlushInstructionCache(GetCurrentProcess(), fn_bytes, sizeof(orig_16));
    VirtualProtect(fn_bytes, sizeof(orig_16), old_prot, &old_prot);

    if (text_guard.check() != THREAT_NONE ||
        coupled_vip.get_with_integrity(text_guard.current_digest(), &vip_ok) != 42 || !vip_ok) {
      return fail("hook_sim_restore", "integrity did not recover after restoring bytes");
    }
    bool cow_checked = false;
    bool cow_dirty   = hook::is_page_cow_modified(fn_bytes, &cow_checked);
    if (!cow_checked || !cow_dirty) {
      return fail("hook_sim_cow_detect", "QueryWorkingSetEx failed to detect CoW on written .text page");
    }
    if (hook::scan_text_section_cow() != THREAT_CODE_TAMPER) {
      return fail("hook_sim_full_text_cow", "scan_text_section_cow failed to detect restored-bytes .text tamper");
    }

    /* 7d. 真实模拟 Manual-Map 反射注入 PE（MEM_PRIVATE 可执行页内写入 MZ + PE\0\0） */
    void* fake_pe = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!fake_pe) return fail("hook_sim_mm_alloc", "VirtualAlloc failed");
    std::memset(fake_pe, 0, 4096);
    IMAGE_DOS_HEADER* fake_dos = static_cast<IMAGE_DOS_HEADER*>(fake_pe);
    fake_dos->e_magic          = IMAGE_DOS_SIGNATURE;
    fake_dos->e_lfanew         = 0x80;
    *reinterpret_cast<DWORD*>(static_cast<uint8_t*>(fake_pe) + 0x80) = IMAGE_NT_SIGNATURE;
    uint32_t mm_res = hook::scan_manual_mapped_images();
    VirtualFree(fake_pe, 0, MEM_RELEASE);
    if (mm_res != THREAT_FOREIGN_CALLER) {
      return fail("hook_sim_mm_detect", "Manual-Map PE in MEM_PRIVATE not detected");
    }
    if (hook::scan_manual_mapped_images() != THREAT_NONE) {
      return fail("hook_sim_mm_clean_after", "Manual-Map false positive after free");
    }
  }

  /* 8. 阶段 4: anti_tooling (AI-MCP 活体命名管道捕获) + InterlockedGuard 互锁静默毒化 + DelayedEnforcer 延迟处置 */
  {
    /* 8a. 干净环境无注入模块 */
    if (tooling::scan_loaded_modules() != THREAT_NONE) {
      return fail("tooling_mod_clean", "false positive in loaded modules audit");
    }

    /* 8b. 真实创建 CE MCP 命名管道，验证只读枚举 \\.\pipe\* 精准捕获且关闭后恢复干净 */
    auto   fake_pipe_name = MIXR_WSTR(L"\\\\.\\pipe\\ce_mcp_test_probe_99");
    HANDLE hPipe          = CreateNamedPipeW(
        fake_pipe_name.c_str(),
        PIPE_ACCESS_INBOUND,
        PIPE_TYPE_BYTE | PIPE_NOWAIT,
        1,
        256,
        256,
        0,
        nullptr);
    if (hPipe == INVALID_HANDLE_VALUE) {
      return fail("tooling_pipe_create", "CreateNamedPipeW failed");
    }
    uint32_t pipe_flags = tooling::scan_mcp_pipes();
    CloseHandle(hPipe);
    if ((pipe_flags & THREAT_MCP_PIPE) == 0u) {
      return fail("tooling_pipe_detect", "live CE MCP named pipe not detected");
    }
    if ((tooling::scan_mcp_pipes() & THREAT_MCP_PIPE) != 0u) {
      return fail("tooling_pipe_cleared", "MCP pipe still flagged after close");
    }

    /* 8c. format_threat_reason 加密标签拼接验证 */
    char reason_buf[128];
    format_threat_reason(THREAT_DEBUGGER_NT | THREAT_MCP_PIPE, reason_buf, sizeof(reason_buf));
    constexpr uint32_t kExpReasonHash = hash::fnv1a_32("dbg_nt|mcp_pipe");
    if (hash::fnv1a_32_rt(reason_buf) != kExpReasonHash) {
      return fail("format_threat_reason", reason_buf);
    }

    /* 8d. 确认经过 7c 改页后（即使已还原字节），InterlockedGuard 依然通过全 .text CoW 扫描精准留痕捕获 */
    {
      InterlockedGuard ig_dirty;
      if (!ig_dirty.init()) return fail("interlocked_dirty_init", "InterlockedGuard init failed");
      uint32_t dirty_flags = THREAT_NONE;
      uint64_t dirty_d     = ig_dirty.pulse(POLICY_BALANCED, &dirty_flags);
      if ((dirty_flags & THREAT_CODE_TAMPER) == 0u || dirty_d == ig_dirty.baseline_digest()) {
        return fail("interlocked_cow_forensic", "expected InterlockedGuard to flag previously CoW-dirtied .text");
      }
    }

    /* 8e. DelayedEnforcer: 首次命中立即静默回调一次，本地延迟窗口到期前不处置，到期后触发处置 */
    struct CbState {
      int      calls;
      uint32_t first_flags;
    } cb_state{0, 0u};

    auto on_hit = [](uint32_t f, void* ud) {
      CbState* st     = static_cast<CbState*>(ud);
      st->calls++;
      st->first_flags = f;
    };

    DelayedEnforcer enforcer(70ULL, 110ULL, THREAT_HARD_MASK | THREAT_MCP_PIPE, on_hit, &cb_state);
    if (enforcer.is_armed() || enforcer.should_enforce()) {
      return fail("enforcer_initial", "fresh enforcer should not be armed");
    }
    enforcer.record(THREAT_MCP_PIPE);
    if (cb_state.calls != 1 || cb_state.first_flags != THREAT_MCP_PIPE || !enforcer.is_armed() || enforcer.should_enforce()) {
      return fail("enforcer_first_hit", "expected single immediate callback and armed-but-delayed enforcement");
    }
    enforcer.record(THREAT_CODE_TAMPER);
    if (cb_state.calls != 1 || enforcer.accumulated_flags() != (THREAT_MCP_PIPE | THREAT_CODE_TAMPER)) {
      return fail("enforcer_accumulate", "expected no duplicate callback and accumulated flags");
    }
    Sleep(140);
    if (!enforcer.should_enforce()) {
      return fail("enforcer_deadline_expired", "expected should_enforce() == true after delay window");
    }
  }

  /* 9. 阶段 2: process_hardening 默认安全档（SetDllDirectoryW + 内核缓解策略 + DACL 收紧） */
  {
    HardenReport rep = harden_process();
    if (rep.skipped_in_debug || !rep.cwd_dll_search_disabled || !rep.image_load_policy_applied ||
        !rep.extension_points_disabled || !rep.dacl_restricted) {
      return fail("harden_default", "expected default process hardening policies to succeed");
    }
  }

  std::printf("GUARD_ALL_PHASES_OK\n");
  return 0;
}

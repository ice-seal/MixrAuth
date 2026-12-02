/**
 * MixrGuard 独立防破解模块自动化测试驱动（阶段 1）
 * - 完全不引入 mixrauth.h，仅依赖默认 kernel32.lib，验证双向零依赖；
 * - 覆盖 guard_common / obf_string / api_resolver / opaque_mba / protected_mem。
 */
#define MIXR_GUARD_ENABLED 1

#include "guard/guard_common.hpp"
#include "guard/obf_string.hpp"
#include "guard/api_resolver.hpp"
#include "guard/opaque_mba.hpp"
#include "guard/protected_mem.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace mixr::guard;

static int fail(const char* tag, const char* detail) {
  std::fprintf(stderr, "[GUARD_FAIL] %s: %s\n", tag, detail ? detail : "");
  return 1;
}

struct DemoPod {
  uint32_t level;
  uint64_t quota;
};

int main(void) {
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
    /* 本测试 EXE 位于临时目录，不应被误判为 System32 模块 */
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

    /* 校验值密钥派生耦合：绑定代码摘要 0xDEADBEEFCAFE1234ULL */
    const uint64_t good_digest = 0xDEADBEEFCAFE1234ULL;
    const uint64_t bad_digest  = 0xDEADBEEFCAFE1235ULL;
    if (!flag.bind_integrity(good_digest)) return fail("pmem_bind", "bind_integrity failed");

    /* 验证对象原始内存中绝不明文存放 good_digest */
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

    /* 模拟 Cheat Engine 翻转密文区 1 比特 */
    volatile uint8_t* raw_ptr = reinterpret_cast<volatile uint8_t*>(&flag);
    raw_ptr[0] ^= 0x01u;
    if (flag.is_intact(good_digest)) {
      return fail("pmem_ce_tamper_intact", "tampered ProtectedValue reported intact");
    }
    if (flag.get_with_integrity(good_digest, &valid) != 0 || valid) {
      return fail("pmem_ce_tamper_read", "tampered ProtectedValue returned valid");
    }

    /* POD 结构体容器验证 */
    ProtectedValue<DemoPod> pod(DemoPod{7u, 9001ULL});
    DemoPod                 out_pod = pod.get(&valid);
    if (!valid || out_pod.level != 7u || out_pod.quota != 9001ULL) {
      return fail("pmem_pod", "POD roundtrip failed");
    }

    /* ProtectedBytes 验证（含轮换、绑定摘要与 1 比特篡改检出） */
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

  std::printf("GUARD_PHASE1_OK\n");
  return 0;
}

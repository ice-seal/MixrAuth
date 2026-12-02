/**
 * mixr_seal — MixrGuard 零依赖构建后 PE 静态完整性与白盒桥接封签工具（独立通用，支持任意 x64 Windows EXE/DLL）
 *
 * 用法：
 *   mixr_seal.exe <target.exe> [--key 0x7F4A7C159E3779B9]
 *
 * 原理：
 *   1. 解析目标 PE 文件（.text 节、EntryPoint、ASLR 无关的 TLS 目录与回调 RVA、以及 .reloc 冲突校验）；
 *   2. 在非可执行只读节（.rdata 等）精确定位由 MIXR_GUARD_DEFINE_SEAL(...) 生成的 176 字节 SealManifest 占位槽；
 *   3. 用 Windows CSPRNG 生成 64 位随机 seal_nonce，计算 .text 8 等分切片摘要、聚合总摘要、TLS RVA 摘要，
 *      以及供 MIXR_SEAL_STR 白盒直解使用的 `slice_bridge_enc[0..7]`；
 *   4. 计算 Manifest MAC 并覆写清除原始占位魔数，防止破解者搜魔数重签。
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <bcrypt.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace {

static constexpr uint32_t kSliceCount     = 8u;
static constexpr uint64_t kUnsealedMagic0 = 0x4D585345414C3031ULL;
static constexpr uint64_t kUnsealedMagic1 = 0x91E4D2C7B8A563F0ULL;
static constexpr uint64_t kSealedTagMask  = 0x5A3C96E1D4B728F3ULL;
static constexpr uint64_t kDefaultKey     = 0x7F4A7C159E3779B9ULL;

#pragma pack(push, 8)
struct alignas(16) SealManifest {
  uint64_t tag0;
  uint64_t tag1;
  uint64_t seal_nonce;
  uint32_t text_rva_enc;
  uint32_t text_size_enc;
  uint64_t tls_hash_enc;
  uint64_t full_hash_enc;
  uint64_t slice_hash_enc[kSliceCount];
  uint64_t slice_bridge_enc[kSliceCount];
};
#pragma pack(pop)

static_assert(sizeof(SealManifest) == 176u, "Unexpected SealManifest size");

constexpr uint64_t splitmix64(uint64_t x) noexcept {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31);
}

constexpr uint64_t compile_bridge_const(uint32_t slot, uint64_t build_key) noexcept {
  return splitmix64(build_key ^
                    (static_cast<uint64_t>((slot % kSliceCount) + 0x51u) * 0x94D049BB133111EBULL) ^
                    0xC6BC279692B5C323ULL);
}

uint64_t derive_slot_mask(uint64_t nonce, uint64_t key, uint32_t slot) noexcept {
  return splitmix64(nonce ^ (key * 0x9E3779B97F4A7C15ULL) ^
                    (static_cast<uint64_t>(slot + 0x11u) * 0xBF58476D1CE4E5B9ULL));
}

uint64_t derive_live_master(uint64_t slice_hash, uint64_t tls_hash, uint64_t nonce, uint32_t slot) noexcept {
  return splitmix64(slice_hash ^ tls_hash ^ nonce ^
                    (static_cast<uint64_t>((slot % kSliceCount) + 1u) * 0xD6E8FEB86659FD93ULL));
}

uint64_t keyed_slice_hash(const uint8_t* data, size_t len, uint64_t nonce, uint64_t key, uint32_t slot) noexcept {
  uint64_t h = splitmix64(nonce ^ key ^ (static_cast<uint64_t>(slot + 1u) * 0x9E3779B97F4A7C15ULL));
  size_t   i = 0u;
  while (i + 8u <= len) {
    uint64_t w = 0ULL;
    std::memcpy(&w, data + i, 8u);
    h ^= w;
    h = (h * 0xBF58476D1CE4E5B9ULL) ^ (h >> 27);
    i += 8u;
  }
  if (i < len) {
    uint64_t tail = 0ULL;
    std::memcpy(&tail, data + i, len - i);
    h ^= tail ^ (static_cast<uint64_t>(len) << 32);
    h = (h * 0x94D049BB133111EBULL) ^ (h >> 31);
  }
  return splitmix64(h ^ key ^ static_cast<uint64_t>(len));
}

uint64_t compute_manifest_mac(const SealManifest& m, uint64_t key) noexcept {
  uint64_t h    = splitmix64(m.seal_nonce ^ key ^ 0xA3C59AC3D21E4F71ULL);
  uint64_t meta = (static_cast<uint64_t>(m.text_rva_enc) << 32) | static_cast<uint64_t>(m.text_size_enc);
  h             = splitmix64(h ^ meta);
  h             = splitmix64(h ^ m.tls_hash_enc);
  h             = splitmix64(h ^ m.full_hash_enc);
  for (uint32_t i = 0u; i < kSliceCount; ++i) {
    h = splitmix64(h ^ m.slice_hash_enc[i] ^ (static_cast<uint64_t>(i + 1u) * 0x9E3779B97F4A7C15ULL));
    h = splitmix64(h ^ m.slice_bridge_enc[i] ^ (static_cast<uint64_t>(i + 0x21u) * 0xBF58476D1CE4E5B9ULL));
  }
  return splitmix64(h ^ key);
}

bool rva_to_file_offset(
    const IMAGE_SECTION_HEADER* secs,
    WORD                        num_secs,
    uint64_t                    rva,
    size_t                      file_size,
    size_t*                     out_off) noexcept {
  for (WORD i = 0; i < num_secs; ++i) {
    uint64_t sec_rva  = secs[i].VirtualAddress;
    uint64_t sec_span = secs[i].Misc.VirtualSize ? secs[i].Misc.VirtualSize : secs[i].SizeOfRawData;
    if (rva >= sec_rva && rva < sec_rva + sec_span) {
      uint64_t delta = rva - sec_rva;
      if (delta >= secs[i].SizeOfRawData) return false;
      uint64_t off = static_cast<uint64_t>(secs[i].PointerToRawData) + delta;
      if (off >= file_size) return false;
      *out_off = static_cast<size_t>(off);
      return true;
    }
  }
  return false;
}

uint64_t compute_pe_tls_rva_hash_file(
    const std::vector<uint8_t>& buf,
    const IMAGE_NT_HEADERS64*   nt,
    const IMAGE_SECTION_HEADER* secs,
    WORD                        num_secs,
    uint64_t                    nonce,
    uint64_t                    key) noexcept {
  uint64_t h = splitmix64(nonce ^ key ^ 0x51F8A2C7E9046B13ULL);
  h          = splitmix64(h ^ static_cast<uint64_t>(nt->OptionalHeader.AddressOfEntryPoint));

  const IMAGE_DATA_DIRECTORY& tls_dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS];
  h = splitmix64(h ^ ((static_cast<uint64_t>(tls_dd.VirtualAddress) << 32) | static_cast<uint64_t>(tls_dd.Size)));

  if (tls_dd.VirtualAddress != 0u && tls_dd.Size >= sizeof(IMAGE_TLS_DIRECTORY64)) {
    size_t tls_off = 0u;
    if (rva_to_file_offset(secs, num_secs, tls_dd.VirtualAddress, buf.size(), &tls_off) &&
        tls_off + sizeof(IMAGE_TLS_DIRECTORY64) <= buf.size()) {
      IMAGE_TLS_DIRECTORY64 tls_dir{};
      std::memcpy(&tls_dir, buf.data() + tls_off, sizeof(tls_dir));

      const uint64_t img_base = nt->OptionalHeader.ImageBase;
      const uint64_t cb_va    = tls_dir.AddressOfCallBacks;
      const uint64_t cb_rva   = (cb_va > img_base && (cb_va - img_base) < nt->OptionalHeader.SizeOfImage)
                                    ? (cb_va - img_base)
                                    : 0ULL;
      h = splitmix64(h ^ cb_rva);

      if (cb_rva != 0ULL) {
        size_t cb_off = 0u;
        if (rva_to_file_offset(secs, num_secs, cb_rva, buf.size(), &cb_off)) {
          for (uint32_t i = 0u; i < 16u; ++i) {
            if (cb_off + (static_cast<size_t>(i) + 1u) * sizeof(uint64_t) > buf.size()) break;
            uint64_t fn_va = 0ULL;
            std::memcpy(&fn_va, buf.data() + cb_off + static_cast<size_t>(i) * sizeof(uint64_t), sizeof(fn_va));
            if (fn_va == 0ULL) break;
            uint64_t fn_rva = (fn_va > img_base && (fn_va - img_base) < nt->OptionalHeader.SizeOfImage)
                                  ? (fn_va - img_base)
                                  : 0xFFFFFFFFFFFFFFFFULL;
            h = splitmix64(h ^ fn_rva ^ (static_cast<uint64_t>(i + 1u) * 0x9E3779B97F4A7C15ULL));
          }
        }
      }
    }
  }
  return splitmix64(h ^ key);
}

bool check_text_has_no_relocs(
    const std::vector<uint8_t>& buf,
    const IMAGE_NT_HEADERS64*   nt,
    const IMAGE_SECTION_HEADER* secs,
    WORD                        num_secs,
    uint32_t                    text_rva,
    uint32_t                    text_size) noexcept {
  const IMAGE_DATA_DIRECTORY& rel_dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
  if (rel_dd.VirtualAddress == 0u || rel_dd.Size == 0u) return true;
  size_t rel_off = 0u;
  if (!rva_to_file_offset(secs, num_secs, rel_dd.VirtualAddress, buf.size(), &rel_off)) return true;

  size_t pos = 0u;
  while (pos + sizeof(IMAGE_BASE_RELOCATION) <= rel_dd.Size && rel_off + pos + sizeof(IMAGE_BASE_RELOCATION) <= buf.size()) {
    IMAGE_BASE_RELOCATION blk{};
    std::memcpy(&blk, buf.data() + rel_off + pos, sizeof(blk));
    if (blk.SizeOfBlock < sizeof(IMAGE_BASE_RELOCATION)) break;
    uint32_t blk_start = blk.VirtualAddress;
    uint32_t blk_end   = blk_start + 0x1000u;
    if (blk_end > text_rva && blk_start < text_rva + text_size) {
      size_t count = (blk.SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(uint16_t);
      for (size_t i = 0; i < count; ++i) {
        size_t eoff = rel_off + pos + sizeof(IMAGE_BASE_RELOCATION) + i * sizeof(uint16_t);
        if (eoff + 2u > buf.size()) break;
        uint16_t entry = 0u;
        std::memcpy(&entry, buf.data() + eoff, 2u);
        uint16_t type = entry >> 12;
        uint32_t rva  = blk.VirtualAddress + (entry & 0x0FFFu);
        if (type != IMAGE_REL_BASED_ABSOLUTE && rva >= text_rva && rva < text_rva + text_size) {
          return false;
        }
      }
    }
    pos += blk.SizeOfBlock;
  }
  return true;
}

uint64_t random_u64() noexcept {
  uint64_t v = 0ULL;
  if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&v), static_cast<ULONG>(sizeof(v)), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0 ||
      v == 0ULL) {
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    v = splitmix64(static_cast<uint64_t>(qpc.QuadPart) ^ static_cast<uint64_t>(GetCurrentProcessId()) ^ 0xA5A5F0F09E3779B9ULL);
  }
  return (v == 0ULL) ? 0x9E3779B97F4A7C15ULL : v;
}

} /* namespace */

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "Usage: mixr_seal <target.exe> [--key 0x...]\n");
    return 2;
  }

  const char* target_path = argv[1];
  uint64_t    build_key   = kDefaultKey;

  for (int i = 2; i < argc; ++i) {
    if (std::strcmp(argv[i], "--key") == 0 && i + 1 < argc) {
      char* endp = nullptr;
      build_key  = std::strtoull(argv[++i], &endp, 0);
      if (!endp || *endp != '\0' || build_key == 0ULL) {
        std::fprintf(stderr, "[mixr_seal] Invalid --key value.\n");
        return 2;
      }
    }
  }

  std::ifstream ifs(target_path, std::ios::binary | std::ios::ate);
  if (!ifs) {
    std::fprintf(stderr, "[mixr_seal] Failed to open %s\n", target_path);
    return 1;
  }
  std::streamsize fsize = ifs.tellg();
  if (fsize < static_cast<std::streamsize>(sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64))) {
    std::fprintf(stderr, "[mixr_seal] File too small: %s\n", target_path);
    return 1;
  }
  std::vector<uint8_t> buf(static_cast<size_t>(fsize));
  ifs.seekg(0, std::ios::beg);
  if (!ifs.read(reinterpret_cast<char*>(buf.data()), fsize)) {
    std::fprintf(stderr, "[mixr_seal] Failed to read %s\n", target_path);
    return 1;
  }
  ifs.close();

  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(buf.data());
  if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
      static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > buf.size()) {
    std::fprintf(stderr, "[mixr_seal] Not a valid PE file.\n");
    return 1;
  }
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(buf.data() + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
    std::fprintf(stderr, "[mixr_seal] Only x64 PE64 images are supported.\n");
    return 1;
  }

  const WORD                  num_secs = nt->FileHeader.NumberOfSections;
  const IMAGE_SECTION_HEADER* secs     = IMAGE_FIRST_SECTION(nt);
  const IMAGE_SECTION_HEADER* text_sec = nullptr;
  for (WORD i = 0; i < num_secs; ++i) {
    if ((secs[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0u &&
        (secs[i].Characteristics & IMAGE_SCN_MEM_WRITE) == 0u) {
      text_sec = &secs[i];
      break;
    }
  }
  if (!text_sec || text_sec->SizeOfRawData == 0u) {
    std::fprintf(stderr, "[mixr_seal] Executable read-only .text section not found.\n");
    return 1;
  }

  const uint32_t text_rva  = text_sec->VirtualAddress;
  const uint32_t text_vsz  = text_sec->Misc.VirtualSize ? text_sec->Misc.VirtualSize : text_sec->SizeOfRawData;
  const uint32_t text_size = (text_vsz < text_sec->SizeOfRawData) ? text_vsz : text_sec->SizeOfRawData;
  const size_t   text_off  = text_sec->PointerToRawData;
  if (text_off + text_size > buf.size()) {
    std::fprintf(stderr, "[mixr_seal] .text raw bounds exceed file size.\n");
    return 1;
  }

  if (!check_text_has_no_relocs(buf, nt, secs, num_secs, text_rva, text_size)) {
    std::fprintf(stderr, "[mixr_seal] Error: target .text section contains base relocations; cannot seal safely.\n");
    return 1;
  }

  size_t   manifest_off = 0u;
  uint32_t match_count  = 0u;
  uint8_t  pat[16];
  std::memcpy(pat, &kUnsealedMagic0, 8u);
  std::memcpy(pat + 8u, &kUnsealedMagic1, 8u);

  for (WORD i = 0; i < num_secs; ++i) {
    if ((secs[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0u) continue;
    size_t sec_start = secs[i].PointerToRawData;
    size_t sec_len   = secs[i].SizeOfRawData;
    if (sec_start + sec_len > buf.size() || sec_len < sizeof(SealManifest)) continue;
    for (size_t off = sec_start; off + sizeof(SealManifest) <= sec_start + sec_len; off += 8u) {
      if (std::memcmp(buf.data() + off, pat, sizeof(pat)) == 0) {
        manifest_off = off;
        match_count++;
      }
    }
  }

  if (match_count != 1u) {
    std::fprintf(stderr, "[mixr_seal] Expected exactly 1 unsealed SealManifest slot, found %u.\n", match_count);
    return 1;
  }

  const uint64_t nonce = random_u64();
  const uint64_t tls_h = compute_pe_tls_rva_hash_file(buf, nt, secs, num_secs, nonce, build_key);

  SealManifest m{};
  m.seal_nonce    = nonce;
  m.text_rva_enc  = text_rva ^ static_cast<uint32_t>(nonce & 0xFFFFFFFFULL);
  m.text_size_enc = text_size ^ static_cast<uint32_t>(nonce >> 32);
  m.tls_hash_enc  = tls_h ^ derive_slot_mask(nonce, build_key, kSliceCount);

  uint64_t agg = splitmix64(nonce ^ build_key ^ 0xC41B29384756A0E1ULL);
  for (uint32_t s = 0u; s < kSliceCount; ++s) {
    const size_t   start   = (static_cast<size_t>(text_size) * s) / kSliceCount;
    const size_t   end     = (static_cast<size_t>(text_size) * (s + 1u)) / kSliceCount;
    const uint64_t h       = keyed_slice_hash(buf.data() + text_off + start, end - start, nonce, build_key, s);
    m.slice_hash_enc[s]    = h ^ derive_slot_mask(nonce, build_key, s);
    const uint64_t master  = derive_live_master(h, tls_h, nonce, s);
    m.slice_bridge_enc[s]  = master ^ compile_bridge_const(s, build_key);
    agg                    = splitmix64(agg ^ h ^ (static_cast<uint64_t>(s + 1u) * 0x9E3779B97F4A7C15ULL));
  }
  m.full_hash_enc = agg ^ derive_slot_mask(nonce, build_key, kSliceCount + 1u);

  m.tag0 = nonce ^ kSealedTagMask;
  m.tag1 = compute_manifest_mac(m, build_key);

  std::memcpy(buf.data() + manifest_off, &m, sizeof(m));

  std::ofstream ofs(target_path, std::ios::binary | std::ios::trunc);
  if (!ofs || !ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
    std::fprintf(stderr, "[mixr_seal] Failed to write sealed binary: %s\n", target_path);
    return 1;
  }
  ofs.close();

  std::printf("[mixr_seal] Sealed %s (.text RVA=0x%X size=%u slices=%u whitebox=on manifest@0x%zX)\n",
              target_path, text_rva, text_size, kSliceCount, manifest_off);
  return 0;
}

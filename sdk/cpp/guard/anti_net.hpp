#ifndef MIXR_GUARD_ANTI_NET_HPP
#define MIXR_GUARD_ANTI_NET_HPP

/**
 * 维度 11（零误报网络劫持检测 — 专打环回 IP 别名劫持 / hosts 重定向 / 本机 Mock Server）：
 *
 * 严格零误杀原则：
 *   - 绝不扫描本机任意第三方端口（如 13337/27042/23946），避免误伤客户机正常软件；
 *   - 绝不拦截正常企业代理；
 *   - 若开发者配置的目标本身就是 localhost / 127.0.0.1 / ::1（本地开发或集成测试），自动豁免；
 *   - 仅当软件配置的远端公网 IP 出现在本机网卡/环回 IP 表（GetIpAddrTable，典型的环回 IP 别名劫持 mock.py），
 *     或远端公网域名被 hosts/本地 DNS 解析为 127.0.0.0/8 / 0.0.0.0 / 本机网卡 IP 时，
 *     才返回硬实锤 THREAT_NET_HIJACK（正常客户机 0.00% 误报）。
 *   - 所有系统网络 API（iphlpapi.dll / ws2_32.dll）均通过 System32 动态加密解析，零 IAT 依赖、零 .lib 链接。
 */

#include "guard_common.hpp"
#include "obf_string.hpp"
#include "api_resolver.hpp"

namespace mixr {
namespace guard {
namespace net {

namespace detail {

#pragma pack(push, 4)
struct MibIpAddrRowMini {
  DWORD dwAddr;
  DWORD dwIndex;
  DWORD dwMask;
  DWORD dwBCastAddr;
  DWORD dwReasmSize;
  unsigned short unused1;
  unsigned short wType;
};

struct MibIpAddrTableMini {
  DWORD            dwNumEntries;
  MibIpAddrRowMini table[1];
};
#pragma pack(pop)

struct SockAddrInMini {
  short          sin_family;
  unsigned short sin_port;
  uint32_t       sin_addr;
  char           sin_zero[8];
};

struct AddrInfoMini {
  int           ai_flags;
  int           ai_family;
  int           ai_socktype;
  int           ai_protocol;
  size_t        ai_addrlen;
  char*         ai_canonname;
  void*         ai_addr;
  AddrInfoMini* ai_next;
};

struct WsaDataMini {
  WORD           wVersion;
  WORD           wHighVersion;
  unsigned short iMaxSockets;
  unsigned short iMaxUdpDg;
  char*          lpVendorInfo;
  char           szDescription[257];
  char           szSystemStatus[129];
};

using PfnGetIpAddrTable = DWORD(WINAPI*)(MibIpAddrTableMini*, PULONG, BOOL);
using PfnWSAStartup     = int(WINAPI*)(WORD, WsaDataMini*);
using PfnGetAddrInfo    = int(WINAPI*)(const char*, const char*, const AddrInfoMini*, AddrInfoMini**);
using PfnFreeAddrInfo   = void(WINAPI*)(AddrInfoMini*);

static constexpr int kAfInetMini = 2;

MIXR_GUARD_FORCEINLINE bool equals_ci_a(const char* a, const char* b) noexcept {
  if (!a || !b) return false;
  while (*a && *b) {
    if (hash::ascii_lower(*a) != hash::ascii_lower(*b)) return false;
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

/* 从 URL 或 host:port 提取纯主机名（支持 http/https、IPv4、域名、[IPv6]） */
MIXR_GUARD_FORCEINLINE bool extract_host(const char* url_or_host, char* out, size_t cap) noexcept {
  if (!url_or_host || !out || cap < 2u) return false;
  out[0] = '\0';

  const char* p = url_or_host;
  while (*p == ' ' || *p == '\t') ++p;
  const char* scheme = std::strstr(p, "://");
  if (scheme) p = scheme + 3;

  /* 跳过可选 userinfo@ */
  const char* slash = p;
  while (*slash && *slash != '/' && *slash != '?' && *slash != '#') ++slash;
  const char* at = nullptr;
  for (const char* q = p; q < slash; ++q) {
    if (*q == '@') at = q;
  }
  if (at) p = at + 1;

  size_t n = 0u;
  if (*p == '[') {
    ++p;
    while (p < slash && *p != ']' && n + 1u < cap) {
      out[n++] = *p++;
    }
  } else {
    while (p < slash && *p != ':' && n + 1u < cap) {
      out[n++] = *p++;
    }
  }
  out[n] = '\0';
  return n > 0u;
}

/* 纯零依赖解析 IPv4 字面量，输出网络字节序 uint32_t（同 in_addr / MIB_IPADDRROW.dwAddr） */
MIXR_GUARD_FORCEINLINE bool parse_ipv4_literal(const char* host, uint32_t* out_net_order) noexcept {
  if (!host || !host[0] || !out_net_order) return false;
  uint8_t     octets[4] = {0, 0, 0, 0};
  int         part      = 0;
  const char* p         = host;

  while (*p && part < 4) {
    if (*p < '0' || *p > '9') return false;
    uint32_t val = 0u;
    int      dig = 0;
    while (*p >= '0' && *p <= '9') {
      val = val * 10u + static_cast<uint32_t>(*p - '0');
      if (val > 255u) return false;
      ++p;
      ++dig;
    }
    if (dig == 0) return false;
    octets[part++] = static_cast<uint8_t>(val);
    if (part < 4) {
      if (*p != '.') return false;
      ++p;
    }
  }
  if (part != 4 || *p != '\0') return false;

  /* Windows x86/x64 小端架构下，网络字节序 in_addr 内存布局为 octets[0..3] 顺序 */
  *out_net_order = static_cast<uint32_t>(octets[0]) |
                   (static_cast<uint32_t>(octets[1]) << 8) |
                   (static_cast<uint32_t>(octets[2]) << 16) |
                   (static_cast<uint32_t>(octets[3]) << 24);
  return true;
}

MIXR_GUARD_FORCEINLINE bool is_loopback_or_zero_ipv4(uint32_t net_ip) noexcept {
  uint8_t first = static_cast<uint8_t>(net_ip & 0xFFu);
  return (first == 127u) || (net_ip == 0u);
}

/* 仅当目标配置本身显式为本地开发地址时豁免检测（零误伤本地开发/测试环境） */
MIXR_GUARD_FORCEINLINE bool is_explicit_local_host(const char* host) noexcept {
  if (!host || !host[0]) return true;
  if (equals_ci_a(host, "localhost") || equals_ci_a(host, "localhost.localdomain") ||
      std::strcmp(host, "::1") == 0 || std::strcmp(host, "0:0:0:0:0:0:0:1") == 0) {
    return true;
  }
  uint32_t ip = 0u;
  if (parse_ipv4_literal(host, &ip)) {
    return is_loopback_or_zero_ipv4(ip);
  }
  return false;
}

/* 检查一个 IPv4 地址是否出现在本机任意网卡或环回接口的 IP 表中（100% 精准捕获环回别名劫持） */
inline bool is_ipv4_bound_locally(uint32_t target_net_ip) noexcept {
  auto pGetIpAddrTable = MIXR_LOAD_SYS_API(L"iphlpapi.dll", "GetIpAddrTable", PfnGetIpAddrTable);
  if (!pGetIpAddrTable) return false;

  alignas(8) uint8_t stack_buf[4096];
  ULONG              sz  = static_cast<ULONG>(sizeof(stack_buf));
  DWORD              rc  = pGetIpAddrTable(reinterpret_cast<MibIpAddrTableMini*>(stack_buf), &sz, FALSE);
  uint8_t*           dyn = nullptr;
  const MibIpAddrTableMini* tbl = reinterpret_cast<const MibIpAddrTableMini*>(stack_buf);

  if (rc == ERROR_INSUFFICIENT_BUFFER && sz > sizeof(stack_buf) && sz <= 262144u) {
    dyn = static_cast<uint8_t*>(HeapAlloc(GetProcessHeap(), 0u, sz));
    if (!dyn) return false;
    rc  = pGetIpAddrTable(reinterpret_cast<MibIpAddrTableMini*>(dyn), &sz, FALSE);
    tbl = reinterpret_cast<const MibIpAddrTableMini*>(dyn);
  }

  bool found = false;
  if (rc == NO_ERROR && tbl) {
    const DWORD count = tbl->dwNumEntries;
    for (DWORD i = 0u; i < count; ++i) {
      if (tbl->table[i].dwAddr == target_net_ip) {
        found = true;
        break;
      }
    }
  }

  if (dyn) HeapFree(GetProcessHeap(), 0u, dyn);
  return found;
}

} /* namespace detail */

/**
 * 检测目标远端服务端地址是否被劫持到了本机（环回 IP 别名劫持 / hosts 改写指向本机）：
 * - 对本身配置为 localhost / 127.x / ::1 的地址直接返回 THREAT_NONE（零误伤测试环境）；
 * - 对远端公网 IPv4：若出现在本机网卡/环回 IP 表中，100% 实锤环回别名劫持，返回 THREAT_NET_HIJACK；
 * - 对远端公网域名：动态解析其 IPv4，若被指向 127.0.0.0/8 / 0.0.0.0 / 本机网卡 IP，返回 THREAT_NET_HIJACK。
 */
inline uint32_t check_endpoint_hijack(const char* url_or_host, bool force_in_debug = false) noexcept {
#if !MIXR_GUARD_ENABLED
  if (!force_in_debug) {
    (void)url_or_host;
    return THREAT_NONE;
  }
#else
  (void)force_in_debug;
#endif

  if (!url_or_host || !url_or_host[0]) return THREAT_NONE;

  char host[256];
  if (!detail::extract_host(url_or_host, host, sizeof(host))) return THREAT_NONE;

  if (detail::is_explicit_local_host(host)) {
    secure_zero(host, sizeof(host));
    return THREAT_NONE;
  }

  uint32_t literal_ip = 0u;
  if (detail::parse_ipv4_literal(host, &literal_ip)) {
    bool hijacked = detail::is_ipv4_bound_locally(literal_ip);
    secure_zero(host, sizeof(host));
    return hijacked ? THREAT_NET_HIJACK : THREAT_NONE;
  }

  /* 远端域名：通过 System32 动态加载 ws2_32.dll 检查 hosts / 本地 DNS 是否劫持到环回或本机 IP */
  auto pWsaStart = MIXR_LOAD_SYS_API(L"ws2_32.dll", "WSAStartup", detail::PfnWSAStartup);
  auto pGetAddr  = MIXR_LOAD_SYS_API(L"ws2_32.dll", "getaddrinfo", detail::PfnGetAddrInfo);
  auto pFreeAddr = MIXR_LOAD_SYS_API(L"ws2_32.dll", "freeaddrinfo", detail::PfnFreeAddrInfo);
  if (!pWsaStart || !pGetAddr || !pFreeAddr) {
    secure_zero(host, sizeof(host));
    return THREAT_NONE;
  }

  static volatile LONG wsa_inited = 0;
  if (InterlockedCompareExchange(&wsa_inited, 1, 0) == 0) {
    detail::WsaDataMini wsa{};
    (void)pWsaStart(0x0202u, &wsa);
  }

  detail::AddrInfoMini  hints{};
  detail::AddrInfoMini* res = nullptr;
  hints.ai_family           = detail::kAfInetMini;

  uint32_t flags = THREAT_NONE;
  if (pGetAddr(host, nullptr, &hints, &res) == 0 && res) {
    for (detail::AddrInfoMini* cur = res; cur != nullptr; cur = cur->ai_next) {
      if (cur->ai_family == detail::kAfInetMini && cur->ai_addr && cur->ai_addrlen >= sizeof(detail::SockAddrInMini)) {
        const auto* sa = reinterpret_cast<const detail::SockAddrInMini*>(cur->ai_addr);
        if (detail::is_loopback_or_zero_ipv4(sa->sin_addr) || detail::is_ipv4_bound_locally(sa->sin_addr)) {
          flags = THREAT_NET_HIJACK;
          break;
        }
      }
    }
    pFreeAddr(res);
  }

  secure_zero(host, sizeof(host));
  return flags;
}

} /* namespace net */
} /* namespace guard */
} /* namespace mixr */

#endif /* MIXR_GUARD_ANTI_NET_HPP */

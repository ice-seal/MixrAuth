/**
 * MixrAuth C++17 客户端 SDK 实现（纯 Windows 系统库：WinHTTP + CNG BCrypt + AdvAPI32）
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "mixrauth.h"

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "advapi32.lib")

namespace mixrauth {

// ======================== Json 实现 ========================

int64_t Json::i64(int64_t def) const {
  if (type_ == Type::Int) return i_;
  if (type_ == Type::Double) return static_cast<int64_t>(d_);
  return def;
}

double Json::dbl(double def) const {
  if (type_ == Type::Double) return d_;
  if (type_ == Type::Int) return static_cast<double>(i_);
  return def;
}

const std::string& Json::str() const {
  static const std::string kEmpty;
  return type_ == Type::String ? s_ : kEmpty;
}

const Json& Json::at(const std::string& key) const {
  static const Json kNull;
  if (type_ != Type::Object) return kNull;
  auto it = o_.find(key);
  return it == o_.end() ? kNull : it->second;
}

Json& Json::operator[](const std::string& key) {
  if (type_ != Type::Object) {
    type_ = Type::Object;
    o_.clear();
  }
  return o_[key];
}

void Json::push_back(Json v) {
  if (type_ != Type::Array) {
    type_ = Type::Array;
    a_.clear();
  }
  a_.push_back(std::move(v));
}

namespace {

void appendEscaped(std::string& out, const std::string& s) {
  out.push_back('"');
  for (unsigned char c : s) {
    switch (c) {
      case '"':  out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  out.push_back('"');
}

void dumpJson(std::string& out, const Json& v) {
  switch (v.type()) {
    case Json::Type::Null: out += "null"; break;
    case Json::Type::Bool: out += (v.boolean() ? "true" : "false"); break;
    case Json::Type::Int: out += std::to_string(v.i64()); break;
    case Json::Type::Double: {
      double d = v.dbl();
      if (!std::isfinite(d)) {
        out += "null";
      } else {
        std::ostringstream oss;
        oss << std::setprecision(15) << d;
        out += oss.str();
      }
      break;
    }
    case Json::Type::String: appendEscaped(out, v.str()); break;
    case Json::Type::Array: {
      out.push_back('[');
      bool first = true;
      for (const auto& item : v.arr()) {
        if (!first) out.push_back(',');
        first = false;
        dumpJson(out, item);
      }
      out.push_back(']');
      break;
    }
    case Json::Type::Object: {
      out.push_back('{');
      bool first = true;
      for (const auto& kv : v.obj()) {
        if (!first) out.push_back(',');
        first = false;
        appendEscaped(out, kv.first);
        out.push_back(':');
        dumpJson(out, kv.second);
      }
      out.push_back('}');
      break;
    }
  }
}

struct JsonParser {
  const std::string& src;
  size_t pos = 0;

  void skipWs() {
    while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n')) ++pos;
  }

  bool parseVal(Json& out, int depth = 0) {
    if (depth > 64) return false;
    skipWs();
    if (pos >= src.size()) return false;
    char c = src[pos];
    if (c == 'n') return expect("null", out, Json(nullptr));
    if (c == 't') return expect("true", out, Json(true));
    if (c == 'f') return expect("false", out, Json(false));
    if (c == '"') {
      std::string s;
      if (!parseStr(s)) return false;
      out = Json(std::move(s));
      return true;
    }
    if (c == '[') return parseArr(out, depth + 1);
    if (c == '{') return parseObj(out, depth + 1);
    if (c == '-' || (c >= '0' && c <= '9')) return parseNum(out);
    return false;
  }

  bool expect(const char* lit, Json& out, Json val) {
    size_t n = std::strlen(lit);
    if (src.compare(pos, n, lit) != 0) return false;
    pos += n;
    out = std::move(val);
    return true;
  }

  static void encodeUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
      out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  bool parseHex4(uint32_t& v) {
    if (pos + 4 > src.size()) return false;
    v = 0;
    for (int i = 0; i < 4; ++i) {
      char ch = src[pos++];
      v <<= 4;
      if (ch >= '0' && ch <= '9') v |= static_cast<uint32_t>(ch - '0');
      else if (ch >= 'a' && ch <= 'f') v |= static_cast<uint32_t>(ch - 'a' + 10);
      else if (ch >= 'A' && ch <= 'F') v |= static_cast<uint32_t>(ch - 'A' + 10);
      else return false;
    }
    return true;
  }

  bool parseStr(std::string& out) {
    if (pos >= src.size() || src[pos++] != '"') return false;
    out.clear();
    while (pos < src.size()) {
      char c = src[pos++];
      if (c == '"') return true;
      if (c == '\\') {
        if (pos >= src.size()) return false;
        char e = src[pos++];
        switch (e) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            uint32_t cp = 0;
            if (!parseHex4(cp)) return false;
            if (cp >= 0xD800 && cp <= 0xDBFF && pos + 2 <= src.size() && src[pos] == '\\' && src[pos + 1] == 'u') {
              pos += 2;
              uint32_t low = 0;
              if (!parseHex4(low)) return false;
              if (low >= 0xDC00 && low <= 0xDFFF) cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
            }
            encodeUtf8(out, cp);
            break;
          }
          default: return false;
        }
      } else {
        out.push_back(c);
      }
    }
    return false;
  }

  bool parseNum(Json& out) {
    size_t start = pos;
    if (src[pos] == '-') ++pos;
    if (pos >= src.size() || !std::isdigit(static_cast<unsigned char>(src[pos]))) return false;
    while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
    bool isFloat = false;
    if (pos < src.size() && src[pos] == '.') {
      isFloat = true;
      ++pos;
      if (pos >= src.size() || !std::isdigit(static_cast<unsigned char>(src[pos]))) return false;
      while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
    }
    if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
      isFloat = true;
      ++pos;
      if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) ++pos;
      if (pos >= src.size() || !std::isdigit(static_cast<unsigned char>(src[pos]))) return false;
      while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
    }
    std::string sub = src.substr(start, pos - start);
    try {
      if (isFloat) out = Json(std::stod(sub));
      else out = Json(static_cast<int64_t>(std::stoll(sub)));
      return true;
    } catch (...) {
      return false;
    }
  }

  bool parseArr(Json& out, int depth) {
    ++pos;
    Json::Array arr;
    skipWs();
    if (pos < src.size() && src[pos] == ']') {
      ++pos;
      out = Json(std::move(arr));
      return true;
    }
    while (pos < src.size()) {
      Json elem;
      if (!parseVal(elem, depth)) return false;
      arr.push_back(std::move(elem));
      skipWs();
      if (pos < src.size() && src[pos] == ',') { ++pos; continue; }
      if (pos < src.size() && src[pos] == ']') { ++pos; out = Json(std::move(arr)); return true; }
      return false;
    }
    return false;
  }

  bool parseObj(Json& out, int depth) {
    ++pos;
    Json::Object obj;
    skipWs();
    if (pos < src.size() && src[pos] == '}') {
      ++pos;
      out = Json(std::move(obj));
      return true;
    }
    while (pos < src.size()) {
      skipWs();
      std::string key;
      if (!parseStr(key)) return false;
      skipWs();
      if (pos >= src.size() || src[pos++] != ':') return false;
      Json val;
      if (!parseVal(val, depth)) return false;
      obj[std::move(key)] = std::move(val);
      skipWs();
      if (pos < src.size() && src[pos] == ',') { ++pos; continue; }
      if (pos < src.size() && src[pos] == '}') { ++pos; out = Json(std::move(obj)); return true; }
      return false;
    }
    return false;
  }
};

// ======================== 编码 / 哈希 / CNG P-256 验签 ========================

std::wstring utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) return {};
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], n);
  return out;
}

std::string wideToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return {};
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &out[0], n, nullptr, nullptr);
  return out;
}

std::string toHex(const uint8_t* data, size_t len) {
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out.push_back(kHex[(data[i] >> 4) & 0xF]);
    out.push_back(kHex[data[i] & 0xF]);
  }
  return out;
}

bool base64Decode(const std::string& in, std::vector<uint8_t>& out) {
  static const int8_t kDec[256] = {
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-2,-1,-1,
      -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
      -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
  };
  out.clear();
  uint32_t val = 0;
  int valb = -8;
  for (unsigned char c : in) {
    if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
    int8_t d = kDec[c];
    if (d == -2) break;  // '='
    if (d < 0) return false;
    val = (val << 6) + static_cast<uint32_t>(d);
    valb += 6;
    if (valb >= 0) {
      out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
      valb -= 8;
    }
  }
  return true;
}

bool cngHash(LPCWSTR algId, const uint8_t* data, size_t len, std::vector<uint8_t>& digest) {
  BCRYPT_ALG_HANDLE hAlg = nullptr;
  BCRYPT_HASH_HANDLE hHash = nullptr;
  DWORD hashLen = 0, cbRes = 0;
  bool ok = false;
  if (BCryptOpenAlgorithmProvider(&hAlg, algId, nullptr, 0) == 0 &&
      BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cbRes, 0) == 0 &&
      BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
    if (len == 0 || BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0) {
      digest.resize(hashLen);
      if (BCryptFinishHash(hHash, digest.data(), hashLen, 0) == 0) ok = true;
    }
  }
  if (hHash) BCryptDestroyHash(hHash);
  if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
  return ok;
}

bool cngHashFile(LPCWSTR algId, const std::string& path, std::string& outHex) {
  std::wstring wpath = utf8ToWide(path);
  HANDLE hFile = CreateFileW(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hFile == INVALID_HANDLE_VALUE) return false;

  BCRYPT_ALG_HANDLE hAlg = nullptr;
  BCRYPT_HASH_HANDLE hHash = nullptr;
  DWORD hashLen = 0, cbRes = 0;
  bool ok = false;
  if (BCryptOpenAlgorithmProvider(&hAlg, algId, nullptr, 0) == 0 &&
      BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cbRes, 0) == 0 &&
      BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
    std::vector<uint8_t> buf(65536);
    DWORD read = 0;
    ok = true;
    while (ReadFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &read, nullptr) && read > 0) {
      if (BCryptHashData(hHash, buf.data(), read, 0) != 0) {
        ok = false;
        break;
      }
    }
    if (ok) {
      std::vector<uint8_t> digest(hashLen);
      ok = (BCryptFinishHash(hHash, digest.data(), hashLen, 0) == 0);
      if (ok) outHex = toHex(digest.data(), digest.size());
    }
  }
  if (hHash) BCryptDestroyHash(hHash);
  if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
  CloseHandle(hFile);
  return ok;
}

std::string randomNonceHex(size_t bytes = 12) {
  std::vector<uint8_t> buf(bytes);
  if (BCryptGenRandom(nullptr, buf.data(), static_cast<ULONG>(buf.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    for (size_t i = 0; i < bytes; ++i) buf[i] = static_cast<uint8_t>(GetTickCount64() ^ (i * 131));
  }
  return toHex(buf.data(), buf.size());
}

/** 验证 MixrAuth 响应签名（Windows CNG 原生 ECDSA P-256 + SHA-256 + IEEE P1363 64B） */
bool verifySignature(
    const std::string& pubB64,
    const std::string& appId,
    const std::string& endpoint,
    const std::string& nonce,
    const std::string& rawBody,
    const std::string& sigB64) {
  if (pubB64.empty() || sigB64.empty()) return false;
  std::vector<uint8_t> pub65, sig64;
  if (!base64Decode(pubB64, pub65) || pub65.size() != 65 || pub65[0] != 0x04) return false;
  if (!base64Decode(sigB64, sig64) || sig64.size() != 64) return false;

  std::string payload;
  payload.reserve(16 + appId.size() + endpoint.size() + nonce.size() + rawBody.size());
  payload += "MIXRAUTH-V1|";
  payload += appId;
  payload.push_back('|');
  payload += endpoint;
  payload.push_back('|');
  payload += nonce;
  payload.push_back('|');
  payload += rawBody;

  std::vector<uint8_t> digest;
  if (!cngHash(BCRYPT_SHA256_ALGORITHM, reinterpret_cast<const uint8_t*>(payload.data()), payload.size(), digest) || digest.size() != 32) {
    return false;
  }

  std::vector<uint8_t> blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64);
  auto* hdr = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data());
  hdr->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
  hdr->cbKey = 32;
  std::memcpy(blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), pub65.data() + 1, 64);

  BCRYPT_ALG_HANDLE hAlg = nullptr;
  BCRYPT_KEY_HANDLE hKey = nullptr;
  bool verified = false;
  if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0 &&
      BCryptImportKeyPair(hAlg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &hKey, blob.data(), static_cast<ULONG>(blob.size()), 0) == 0) {
    NTSTATUS st = BCryptVerifySignature(
        hKey, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
        sig64.data(), static_cast<ULONG>(sig64.size()), 0);
    verified = (st == 0);
  }
  if (hKey) BCryptDestroyKey(hKey);
  if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
  return verified;
}

// ======================== WinHTTP 封装 ========================

struct ParsedUrl {
  bool https = false;
  std::wstring host;
  INTERNET_PORT port = 80;
  std::wstring path;
};

bool parseUrl(const std::string& url, ParsedUrl& out) {
  std::wstring wurl = utf8ToWide(url);
  if (wurl.empty()) return false;
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  uc.dwHostNameLength = static_cast<DWORD>(-1);
  uc.dwUrlPathLength = static_cast<DWORD>(-1);
  uc.dwExtraInfoLength = static_cast<DWORD>(-1);
  if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) return false;
  if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) return false;
  out.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
  out.host.assign(uc.lpszHostName, uc.dwHostNameLength);
  out.port = uc.nPort;
  out.path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
  if (uc.dwExtraInfoLength > 0) out.path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
  if (out.path.empty()) out.path = L"/";
  return !out.host.empty();
}

std::string joinUrl(const std::string& base, const std::string& path) {
  if (path.rfind("http://", 0) == 0 || path.rfind("https://", 0) == 0) return path;
  std::string b = base;
  while (!b.empty() && b.back() == '/') b.pop_back();
  if (path.empty()) return b;
  if (path.front() == '/') return b + path;
  return b + "/" + path;
}

struct HttpResponse {
  int status = 0;
  std::string body;
  std::string x_sig;
  std::string x_md5;
};

std::string queryHeaderUtf8(HINTERNET hReq, const std::wstring& name) {
  DWORD size = 0;
  WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CUSTOM, name.c_str(), WINHTTP_NO_OUTPUT_BUFFER, &size, WINHTTP_NO_HEADER_INDEX);
  if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) return {};
  std::wstring buf(size / sizeof(wchar_t), L'\0');
  if (!WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CUSTOM, name.c_str(), &buf[0], &size, WINHTTP_NO_HEADER_INDEX)) return {};
  while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
  return wideToUtf8(buf);
}

bool httpPostJson(
    const std::string& fullUrl,
    const std::string& body,
    const std::vector<std::wstring>& headers,
    int timeoutMs,
    HttpResponse& resp,
    std::string& errOut) {
  ParsedUrl u;
  if (!parseUrl(fullUrl, u)) {
    errOut = "无效的服务端 URL: " + fullUrl;
    return false;
  }
  HINTERNET hSess = WinHttpOpen(L"MixrAuth-SDK/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSess) {
    errOut = "WinHttpOpen 失败";
    return false;
  }
  WinHttpSetTimeouts(hSess, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

  HINTERNET hConn = WinHttpConnect(hSess, u.host.c_str(), u.port, 0);
  HINTERNET hReq = nullptr;
  bool ok = false;
  if (hConn) {
    DWORD flags = u.https ? WINHTTP_FLAG_SECURE : 0;
    hReq = WinHttpOpenRequest(hConn, L"POST", u.path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (hReq) {
      std::wstring allHeaders = L"Content-Type: application/json; charset=utf-8\r\n";
      for (const auto& h : headers) {
        allHeaders += h;
        allHeaders += L"\r\n";
      }
      if (WinHttpSendRequest(
              hReq, allHeaders.c_str(), static_cast<DWORD>(allHeaders.size()),
              const_cast<char*>(body.data()), static_cast<DWORD>(body.size()),
              static_cast<DWORD>(body.size()), 0) &&
          WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        resp.status = static_cast<int>(status);
        resp.x_sig = queryHeaderUtf8(hReq, L"X-Sig");
        resp.body.clear();
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
          size_t oldSz = resp.body.size();
          resp.body.resize(oldSz + avail);
          DWORD read = 0;
          if (!WinHttpReadData(hReq, &resp.body[oldSz], avail, &read)) break;
          resp.body.resize(oldSz + read);
        }
        ok = true;
      } else {
        errOut = "网络请求失败 (WinHTTP error " + std::to_string(GetLastError()) + ")";
      }
    } else {
      errOut = "WinHttpOpenRequest 失败";
    }
  } else {
    errOut = "WinHttpConnect 失败";
  }

  if (hReq) WinHttpCloseHandle(hReq);
  if (hConn) WinHttpCloseHandle(hConn);
  WinHttpCloseHandle(hSess);
  return ok;
}

bool httpDownloadStream(
    const std::string& fullUrl,
    int timeoutMs,
    const std::function<bool(const uint8_t*, size_t)>& sink,
    ProgressCallback onProgress,
    std::string& serverMd5Out,
    std::string& errOut) {
  ParsedUrl u;
  if (!parseUrl(fullUrl, u)) {
    errOut = "无效的下载 URL";
    return false;
  }
  HINTERNET hSess = WinHttpOpen(L"MixrAuth-SDK/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSess) {
    errOut = "WinHttpOpen 失败";
    return false;
  }
  WinHttpSetTimeouts(hSess, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
  HINTERNET hConn = WinHttpConnect(hSess, u.host.c_str(), u.port, 0);
  HINTERNET hReq = nullptr;
  bool ok = false;
  if (hConn) {
    DWORD flags = u.https ? WINHTTP_FLAG_SECURE : 0;
    hReq = WinHttpOpenRequest(hConn, L"GET", u.path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (hReq && WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
      DWORD status = 0, sz = sizeof(status);
      WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
      if (status != 200) {
        errOut = "下载失败，HTTP 状态码 " + std::to_string(status);
      } else {
        std::string clStr = queryHeaderUtf8(hReq, L"Content-Length");
        int64_t total = clStr.empty() ? -1 : std::atoll(clStr.c_str());
        serverMd5Out = queryHeaderUtf8(hReq, L"X-Content-MD5");
        int64_t downloaded = 0;
        std::vector<uint8_t> buf(32768);
        ok = true;
        for (;;) {
          DWORD avail = 0;
          if (!WinHttpQueryDataAvailable(hReq, &avail)) { ok = false; errOut = "读取下载流失败"; break; }
          if (avail == 0) break;
          DWORD toRead = (std::min)(avail, static_cast<DWORD>(buf.size()));
          DWORD read = 0;
          if (!WinHttpReadData(hReq, buf.data(), toRead, &read) || read == 0) { ok = false; errOut = "读取响应数据失败"; break; }
          if (!sink(buf.data(), read)) { ok = false; errOut = "写入目标失败"; break; }
          downloaded += read;
          if (onProgress) onProgress(downloaded, total);
        }
      }
    } else {
      errOut = "下载请求失败 (WinHTTP error " + std::to_string(GetLastError()) + ")";
    }
  } else {
    errOut = "连接下载服务器失败";
  }

  if (hReq) WinHttpCloseHandle(hReq);
  if (hConn) WinHttpCloseHandle(hConn);
  WinHttpCloseHandle(hSess);
  return ok;
}

UpdateInfo parseUpdateInfo(const Json& j) {
  UpdateInfo u;
  u.latest_version = j.at("latest_version").str("");
  u.min_version = j.at("min_version").str("");
  u.force_update = j.at("force_update").boolean(false);
  u.update_url = j.at("update_url").str("");
  u.update_notes = j.at("update_notes").str("");
  u.update_md5 = j.at("update_md5").str("");
  u.has_update = j.at("has_update").boolean(false);
  return u;
}

std::vector<Announcement> parseAnnouncements(const Json& arr) {
  std::vector<Announcement> out;
  if (!arr.isArray()) return out;
  for (const auto& it : arr.arr()) {
    Announcement a;
    a.id = it.at("id").i64(0);
    a.title = it.at("title").str("");
    a.content = it.at("content").str("");
    a.type = it.at("type").str("info");
    out.push_back(std::move(a));
  }
  return out;
}

SessionInfo parseSessionInfo(const Json& d) {
  SessionInfo s;
  s.token = d.at("token").str("");
  s.card_key = d.at("card_key").str("");
  s.card_type = d.at("card_type").str("");
  s.is_trial = d.at("is_trial").boolean(false);
  s.expire_at = d.at("expire_at").isNull() ? 0 : d.at("expire_at").i64(0);
  s.remaining_seconds = d.at("remaining_seconds").isNull() ? -1 : d.at("remaining_seconds").i64(-1);
  if (!d.at("points").isNull()) {
    s.has_points = true;
    s.points = d.at("points").i64(0);
    s.points_total = d.at("points_total").i64(0);
  }
  s.heartbeat_interval = static_cast<int>(d.at("heartbeat_interval").i64(30));
  s.vars_version = d.at("vars_version").i64(0);
  if (d.at("vars").isObject()) {
    for (const auto& kv : d.at("vars").obj()) s.vars[kv.first] = kv.second.str("");
  }
  s.announcements = parseAnnouncements(d.at("announcements"));
  if (d.at("update").isObject()) s.update = parseUpdateInfo(d.at("update"));
  s.server_time = d.at("server_time").i64(0);
  return s;
}

AppInfo parseAppInfo(const Json& d) {
  AppInfo info;
  info.brand_name = d.at("brand_name").str("MixrAuth");
  info.app_id = d.at("app_id").str("");
  info.app_name = d.at("app_name").str("");
  info.status = d.at("status").str("enabled");
  info.maintenance_msg = d.at("maintenance_msg").str("");
  info.frozen = d.at("frozen").boolean(false);
  info.heartbeat_interval = static_cast<int>(d.at("heartbeat_interval").i64(30));
  info.allow_multi_login = d.at("allow_multi_login").boolean(false);
  info.max_unbinds = static_cast<int>(d.at("max_unbinds").i64(-1));
  info.unbind_deduct_hours = d.at("unbind_deduct_hours").dbl(0.0);
  info.trial_enabled = d.at("trial_enabled").boolean(false);
  info.trial_seconds = d.at("trial_seconds").i64(0);
  info.integrity_mode = d.at("integrity_mode").str("off");
  if (d.at("update").isObject()) info.update = parseUpdateInfo(d.at("update"));
  info.announcements = parseAnnouncements(d.at("announcements"));
  info.server_time = d.at("server_time").i64(0);
  return info;
}

std::string toLowerAscii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

bool Json::parse(const std::string& text, Json& out) {
  JsonParser p{text, 0};
  if (!p.parseVal(out)) return false;
  p.skipWs();
  return p.pos == text.size();
}

std::string Json::dump() const {
  std::string out;
  dumpJson(out, *this);
  return out;
}

// ======================== 本机指纹 / 文件摘要 / 反调试 ========================

std::string GetHWID() {
  std::string raw;
  // 1. Windows MachineGuid
  HKEY hKey = nullptr;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", 0, KEY_READ | KEY_WOW64_64KEY, &hKey) == ERROR_SUCCESS) {
    wchar_t buf[128]{};
    DWORD cb = sizeof(buf);
    if (RegQueryValueExW(hKey, L"MachineGuid", nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &cb) == ERROR_SUCCESS) {
      raw += wideToUtf8(buf);
    }
    RegCloseKey(hKey);
  }
  raw.push_back('|');
  // 2. 系统盘卷序列号
  wchar_t sysDir[MAX_PATH]{};
  if (GetWindowsDirectoryW(sysDir, MAX_PATH) >= 3) {
    wchar_t root[4] = {sysDir[0], L':', L'\\', L'\0'};
    DWORD serial = 0;
    if (GetVolumeInformationW(root, nullptr, 0, &serial, nullptr, nullptr, nullptr, 0)) {
      raw += std::to_string(serial);
    }
  }
  raw.push_back('|');
  // 3. CPU Brand
  int cpuInfo[4] = {};
  char brand[49] = {};
  __cpuid(cpuInfo, static_cast<int>(0x80000000));
  if (static_cast<unsigned int>(cpuInfo[0]) >= 0x80000004u) {
    __cpuid(reinterpret_cast<int*>(brand), static_cast<int>(0x80000002));
    __cpuid(reinterpret_cast<int*>(brand + 16), static_cast<int>(0x80000003));
    __cpuid(reinterpret_cast<int*>(brand + 32), static_cast<int>(0x80000004));
    raw += brand;
  }

  std::vector<uint8_t> digest;
  if (cngHash(BCRYPT_SHA256_ALGORITHM, reinterpret_cast<const uint8_t*>(raw.data()), raw.size(), digest) && digest.size() >= 16) {
    return toHex(digest.data(), 16);
  }
  return "FALLBACK-HWID-0000";
}

std::string FileSha256(const std::string& path) {
  std::string out;
  return cngHashFile(BCRYPT_SHA256_ALGORITHM, path, out) ? out : "";
}

std::string SelfSha256() {
  wchar_t buf[MAX_PATH]{};
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return {};
  return FileSha256(wideToUtf8(std::wstring(buf, n)));
}

std::string FileMd5(const std::string& path) {
  std::string out;
  return cngHashFile(BCRYPT_MD5_ALGORITHM, path, out) ? out : "";
}

std::string BytesMd5(const uint8_t* data, size_t len) {
  std::vector<uint8_t> digest;
  if (!cngHash(BCRYPT_MD5_ALGORITHM, data, len, digest)) return {};
  return toHex(digest.data(), digest.size());
}

namespace guard {
bool isDebuggerPresent() {
  if (IsDebuggerPresent()) return true;
  BOOL remote = FALSE;
  if (CheckRemoteDebuggerPresent(GetCurrentProcess(), &remote) && remote) return true;
  return false;
}

std::string checkAll() {
  if (isDebuggerPresent()) return "debugger_detected";
  return {};
}
}  // namespace guard

// ======================== 本地格式化辅助 ========================

std::string formatDuration(int64_t seconds) {
  if (seconds < 0) return "永久";
  if (seconds == 0) return "已到期";
  const int64_t days = seconds / 86400;
  const int64_t hours = (seconds % 86400) / 3600;
  const int64_t mins = (seconds % 3600) / 60;
  if (days > 0) return hours > 0 ? (std::to_string(days) + "天 " + std::to_string(hours) + "小时") : (std::to_string(days) + "天");
  if (hours > 0) return mins > 0 ? (std::to_string(hours) + "小时 " + std::to_string(mins) + "分") : (std::to_string(hours) + "小时");
  if (mins > 0) return std::to_string(mins) + "分钟";
  return std::to_string(seconds) + "秒";
}

std::string formatTime(int64_t ms_timestamp) {
  if (ms_timestamp <= 0) return "永久";
  std::time_t t = static_cast<std::time_t>(ms_timestamp / 1000);
  std::tm tmBuf{};
  if (localtime_s(&tmBuf, &t) != 0) return std::to_string(ms_timestamp);
  char buf[32]{};
  std::snprintf(
      buf,
      sizeof(buf),
      "%04d-%02d-%02d %02d:%02d:%02d",
      tmBuf.tm_year + 1900,
      tmBuf.tm_mon + 1,
      tmBuf.tm_mday,
      tmBuf.tm_hour,
      tmBuf.tm_min,
      tmBuf.tm_sec);
  return buf;
}

// ======================== 全局内部状态与函数式 API ========================

namespace {

struct SdkState {
  mutable std::mutex mu;
  Config cfg;
  std::string hwid;
  std::string self_hash;
  AppInfo app_info;
  bool initialized = false;
  SessionInfo session;
  bool logged_in = false;

  std::mutex hb_mu;
  std::condition_variable hb_cv;
  std::thread hb_thread;
  std::atomic<bool> hb_stop{true};

  ~SdkState() { stopHeartbeat(); }

  void applyConfig(Config c) {
    stopHeartbeat();
    std::string nextHwid = c.hwid.empty() ? GetHWID() : c.hwid;
    std::string nextHash = c.send_binary_hash ? SelfSha256() : std::string();
    std::lock_guard<std::mutex> lk(mu);
    cfg = std::move(c);
    hwid = std::move(nextHwid);
    self_hash = std::move(nextHash);
    app_info = {};
    initialized = false;
    session = {};
    logged_in = false;
  }

  void stopHeartbeat() {
    hb_stop.store(true);
    hb_cv.notify_all();
    if (hb_thread.joinable()) hb_thread.join();
  }

  /** 核心签名请求：发 JSON + X-App-Id + X-Nonce，强校验 X-Sig ECDSA P-256 签名与回显 Nonce */
  Result<Json> postSigned(const std::string& endpoint, const Json& body, bool withAuth) {
    Result<Json> res;
    Config c;
    std::string token;
    {
      std::lock_guard<std::mutex> lk(mu);
      c = cfg;
      if (withAuth) {
        if (!logged_in || session.token.empty()) {
          res.code = NOT_LOGGED_IN;
          res.msg = "请先登录";
          return res;
        }
        token = session.token;
      }
    }
    if (c.server_url.empty() || c.app_id.empty()) {
      res.code = BAD_REQUEST;
      res.msg = "请先调用 mixrauth::init(...) 初始化 SDK";
      return res;
    }

    const std::string nonce = randomNonceHex(12);
    std::vector<std::wstring> headers;
    headers.push_back(L"X-App-Id: " + utf8ToWide(c.app_id));
    headers.push_back(L"X-Nonce: " + utf8ToWide(nonce));
    if (!token.empty()) headers.push_back(L"Authorization: Bearer " + utf8ToWide(token));

    HttpResponse http;
    std::string netErr;
    if (!httpPostJson(joinUrl(c.server_url, endpoint), body.dump(), headers, c.timeout_ms, http, netErr)) {
      res.code = ERR_NETWORK;
      res.msg = netErr;
      return res;
    }

    Json parsed;
    if (!Json::parse(http.body, parsed) || !parsed.isObject()) {
      res.code = ERR_JSON;
      res.msg = "服务端返回了无效 JSON (HTTP " + std::to_string(http.status) + ")";
      return res;
    }

    // 校验按应用独立 ECDSA P-256 响应签名（主公钥优先，其次备用轮换公钥）
    if (!c.sign_pub.empty()) {
      bool sigOk = verifySignature(c.sign_pub, c.app_id, endpoint, nonce, http.body, http.x_sig);
      if (!sigOk && !c.sign_pub_backup.empty()) {
        sigOk = verifySignature(c.sign_pub_backup, c.app_id, endpoint, nonce, http.body, http.x_sig);
      }
      if (!sigOk) {
        res.code = ERR_SIGNATURE;
        res.msg = "响应签名校验失败（公钥不匹配或响应被篡改）";
        return res;
      }
    }

    // 校验服务端回显的 Nonce 防止重放
    if (parsed.at("nonce").str("") != nonce) {
      res.code = ERR_NONCE;
      res.msg = "响应 Nonce 不匹配";
      return res;
    }

    res.code = static_cast<int>(parsed.at("code").i64(ERR_JSON));
    res.msg = parsed.at("msg").str("");
    res.data = parsed.at("data");
    return res;
  }
};

SdkState& state() {
  static SdkState s;
  return s;
}

}  // namespace

Result<AppInfo> init(
    const std::string& server_url,
    const std::string& app_id,
    const std::string& sign_pub,
    const std::string& version,
    const std::string& hwid) {
  Config cfg;
  cfg.server_url = server_url;
  cfg.app_id = app_id;
  cfg.sign_pub = sign_pub;
  cfg.version = version.empty() ? "1.0.0" : version;
  cfg.hwid = hwid;
  return init(std::move(cfg));
}

Result<AppInfo> init(Config cfg) {
  auto& st = state();
  st.applyConfig(std::move(cfg));
  Json body = Json::object();
  std::string resolvedHwid;
  {
    std::lock_guard<std::mutex> lk(st.mu);
    body["version"] = st.cfg.version;
    body["hwid"] = st.hwid;
    resolvedHwid = st.hwid;
  }
  auto raw = st.postSigned("/api/v1/init", body, false);
  Result<AppInfo> out{raw.code, raw.msg, {}};
  if (!raw) return out;
  out.data = parseAppInfo(raw.data);
  out.data.hwid = resolvedHwid;
  {
    std::lock_guard<std::mutex> lk(st.mu);
    st.app_info = out.data;
    st.initialized = true;
    if (out.data.heartbeat_interval > 0) {
      st.session.heartbeat_interval = out.data.heartbeat_interval;
    }
  }
  return out;
}

Result<SessionInfo> login(const std::string& card_key) {
  auto& st = state();
  Json body = Json::object();
  body["card_key"] = card_key;
  {
    std::lock_guard<std::mutex> lk(st.mu);
    body["hwid"] = st.hwid;
    body["version"] = st.cfg.version;
    if (!st.self_hash.empty()) body["binary_hash"] = st.self_hash;
  }

  auto raw = st.postSigned("/api/v1/login", body, false);
  Result<SessionInfo> out{raw.code, raw.msg, {}};
  if (!raw) return out;
  out.data = parseSessionInfo(raw.data);
  {
    std::lock_guard<std::mutex> lk(st.mu);
    st.session = out.data;
    st.logged_in = true;
  }
  return out;
}

Result<SessionInfo> trial() {
  auto& st = state();
  Json body = Json::object();
  {
    std::lock_guard<std::mutex> lk(st.mu);
    body["hwid"] = st.hwid;
    body["version"] = st.cfg.version;
    if (!st.self_hash.empty()) body["binary_hash"] = st.self_hash;
  }

  auto raw = st.postSigned("/api/v1/trial", body, false);
  Result<SessionInfo> out{raw.code, raw.msg, {}};
  if (!raw) return out;
  out.data = parseSessionInfo(raw.data);
  {
    std::lock_guard<std::mutex> lk(st.mu);
    st.session = out.data;
    st.logged_in = true;
  }
  return out;
}

Result<SessionInfo> heartbeat() {
  auto& st = state();
  Json body = Json::object();
  {
    std::lock_guard<std::mutex> lk(st.mu);
    body["vars_version"] = st.session.vars_version;
  }
  auto raw = st.postSigned("/api/v1/heartbeat", body, true);
  Result<SessionInfo> out{raw.code, raw.msg, {}};
  if (!raw) {
    if (raw.code == SESSION_INVALID || raw.code == KICKED || raw.code == CARD_BANNED ||
        raw.code == CARD_EXPIRED || raw.code == FROZEN || raw.code == TRIAL_ENDED) {
      std::lock_guard<std::mutex> lk(st.mu);
      st.logged_in = false;
    }
    return out;
  }

  std::lock_guard<std::mutex> lk(st.mu);
  st.session.expire_at = raw.data.at("expire_at").isNull() ? 0 : raw.data.at("expire_at").i64(0);
  st.session.remaining_seconds = raw.data.at("remaining_seconds").isNull() ? -1 : raw.data.at("remaining_seconds").i64(-1);
  if (!raw.data.at("points").isNull()) {
    st.session.has_points = true;
    st.session.points = raw.data.at("points").i64(0);
  }
  const int64_t nextIv = raw.data.at("heartbeat_interval").i64(0);
  if (nextIv > 0) {
    st.session.heartbeat_interval = static_cast<int>(nextIv);
    st.app_info.heartbeat_interval = static_cast<int>(nextIv);
  }
  st.session.vars_version = raw.data.at("vars_version").i64(st.session.vars_version);
  st.session.server_time = raw.data.at("server_time").i64(0);
  if (raw.data.at("vars").isObject()) {
    st.session.vars.clear();
    for (const auto& kv : raw.data.at("vars").obj()) st.session.vars[kv.first] = kv.second.str("");
  }
  out.data = st.session;
  return out;
}

Result<bool> logout() {
  auto& st = state();
  stopHeartbeat();
  auto raw = st.postSigned("/api/v1/logout", Json::object(), true);
  {
    std::lock_guard<std::mutex> lk(st.mu);
    st.logged_in = false;
    st.session = {};
  }
  return Result<bool>{raw.code, raw.msg, static_cast<bool>(raw)};
}

Result<CardInfo> query(const std::string& card_key) {
  auto& st = state();
  Json body = Json::object();
  body["card_key"] = card_key;
  {
    std::lock_guard<std::mutex> lk(st.mu);
    body["hwid"] = st.hwid;
  }
  auto raw = st.postSigned("/api/v1/query", body, false);
  Result<CardInfo> out{raw.code, raw.msg, {}};
  if (!raw) return out;
  const Json& d = raw.data;
  out.data.card_key = d.at("card_key").str("");
  out.data.card_type = d.at("card_type").str("");
  out.data.status = d.at("status").str("");
  out.data.duration_seconds = d.at("duration_seconds").isNull() ? -1 : d.at("duration_seconds").i64(-1);
  out.data.activated_at = d.at("activated_at").isNull() ? 0 : d.at("activated_at").i64(0);
  out.data.expire_at = d.at("expire_at").isNull() ? 0 : d.at("expire_at").i64(0);
  out.data.remaining_seconds = d.at("remaining_seconds").isNull() ? -1 : d.at("remaining_seconds").i64(-1);
  if (!d.at("points").isNull()) {
    out.data.has_points = true;
    out.data.points = d.at("points").i64(0);
    out.data.points_total = d.at("points_total").i64(0);
  }
  out.data.max_devices = static_cast<int>(d.at("max_devices").i64(1));
  out.data.bound_devices = static_cast<int>(d.at("bound_devices").i64(0));
  out.data.hwid_bound = d.at("hwid_bound").boolean(false);
  out.data.unbind_count = static_cast<int>(d.at("unbind_count").i64(0));
  out.data.max_unbinds = static_cast<int>(d.at("max_unbinds").i64(-1));
  out.data.free_unbinds_left = static_cast<int>(d.at("free_unbinds_left").i64(0));
  out.data.unbind_deduct_hours = d.at("unbind_deduct_hours").dbl(0.0);
  return out;
}

Result<UnbindInfo> unbind(const std::string& card_key) {
  auto& st = state();
  Json body = Json::object();
  body["card_key"] = card_key;
  {
    std::lock_guard<std::mutex> lk(st.mu);
    body["hwid"] = st.hwid;
  }
  auto raw = st.postSigned("/api/v1/unbind", body, false);
  Result<UnbindInfo> out{raw.code, raw.msg, {}};
  if (!raw) return out;
  const Json& d = raw.data;
  out.data.unbind_count = static_cast<int>(d.at("unbind_count").i64(0));
  out.data.max_unbinds = static_cast<int>(d.at("max_unbinds").i64(-1));
  out.data.free_unbind = d.at("free_unbind").boolean(false);
  out.data.free_unbinds_left = static_cast<int>(d.at("free_unbinds_left").i64(0));
  out.data.deduct_hours = d.at("deduct_hours").dbl(0.0);
  out.data.expire_at = d.at("expire_at").isNull() ? 0 : d.at("expire_at").i64(0);
  out.data.remaining_seconds = d.at("remaining_seconds").isNull() ? -1 : d.at("remaining_seconds").i64(-1);
  return out;
}

Result<UpdateInfo> checkUpdate() {
  auto& st = state();
  Json body = Json::object();
  {
    std::lock_guard<std::mutex> lk(st.mu);
    body["version"] = st.cfg.version;
  }
  auto raw = st.postSigned("/api/v1/check-update", body, false);
  Result<UpdateInfo> out{raw.code, raw.msg, {}};
  if (raw) out.data = parseUpdateInfo(raw.data);
  return out;
}

Result<std::vector<Announcement>> announcements() {
  auto raw = state().postSigned("/api/v1/announcements", Json::object(), false);
  Result<std::vector<Announcement>> out{raw.code, raw.msg, {}};
  if (raw) out.data = parseAnnouncements(raw.data.at("announcements"));
  return out;
}

Result<std::map<std::string, std::string>> refreshVars() {
  auto& st = state();
  auto raw = st.postSigned("/api/v1/vars", Json::object(), true);
  Result<std::map<std::string, std::string>> out{raw.code, raw.msg, {}};
  if (!raw) return out;
  std::map<std::string, std::string> vars;
  if (raw.data.at("vars").isObject()) {
    for (const auto& kv : raw.data.at("vars").obj()) vars[kv.first] = kv.second.str("");
  }
  {
    std::lock_guard<std::mutex> lk(st.mu);
    st.session.vars = vars;
    st.session.vars_version = raw.data.at("vars_version").i64(st.session.vars_version);
  }
  out.data = std::move(vars);
  return out;
}

std::string var(const std::string& key, const std::string& def) {
  auto& st = state();
  std::lock_guard<std::mutex> lk(st.mu);
  auto it = st.session.vars.find(key);
  return it == st.session.vars.end() ? def : it->second;
}

Result<int64_t> consumePoints(int64_t amount, const std::string& reason) {
  auto& st = state();
  Json body = Json::object();
  body["amount"] = amount;
  if (!reason.empty()) body["reason"] = reason;
  auto raw = st.postSigned("/api/v1/consume-points", body, true);
  Result<int64_t> out{raw.code, raw.msg, 0};
  if (raw) {
    out.data = raw.data.at("points").i64(0);
    std::lock_guard<std::mutex> lk(st.mu);
    st.session.has_points = true;
    st.session.points = out.data;
  }
  return out;
}

Result<Json> call(const std::string& name, const Json& params) {
  auto& st = state();
  Json body = Json::object();
  body["name"] = name;
  body["params"] = params;
  auto raw = st.postSigned("/api/v1/call", body, true);
  Result<Json> out{raw.code, raw.msg, {}};
  if (raw) {
    out.data = raw.data.at("result");
    if (raw.data.has("points") && !raw.data.at("points").isNull()) {
      std::lock_guard<std::mutex> lk(st.mu);
      st.session.has_points = true;
      st.session.points = raw.data.at("points").i64(0);
    }
  }
  return out;
}

Result<std::map<std::string, std::string>> getCardData(const std::string& key) {
  Json body = Json::object();
  body["op"] = "get";
  if (!key.empty()) body["key"] = key;
  auto raw = state().postSigned("/api/v1/card-data", body, true);
  Result<std::map<std::string, std::string>> out{raw.code, raw.msg, {}};
  if (raw && raw.data.at("data").isObject()) {
    for (const auto& kv : raw.data.at("data").obj()) out.data[kv.first] = kv.second.str("");
  }
  return out;
}

Result<bool> setCardData(const std::string& key, const std::string& value) {
  Json body = Json::object();
  body["op"] = "set";
  body["key"] = key;
  body["value"] = value;
  auto raw = state().postSigned("/api/v1/card-data", body, true);
  return Result<bool>{raw.code, raw.msg, static_cast<bool>(raw)};
}

Result<bool> delCardData(const std::string& key) {
  Json body = Json::object();
  body["op"] = "del";
  body["key"] = key;
  auto raw = state().postSigned("/api/v1/card-data", body, true);
  return Result<bool>{raw.code, raw.msg, static_cast<bool>(raw)};
}

Result<std::vector<ResourceItem>> listResources() {
  auto raw = state().postSigned("/api/v1/resources", Json::object(), true);
  Result<std::vector<ResourceItem>> out{raw.code, raw.msg, {}};
  if (raw && raw.data.at("resources").isArray()) {
    for (const auto& r : raw.data.at("resources").arr()) {
      ResourceItem item;
      item.name = r.at("name").str("");
      item.filename = r.at("filename").str("");
      item.size = r.at("size").i64(0);
      item.md5 = r.at("md5").str("");
      item.content_type = r.at("content_type").str("");
      item.remark = r.at("remark").str("");
      item.updated_at = r.at("updated_at").i64(0);
      out.data.push_back(std::move(item));
    }
  }
  return out;
}

Result<std::string> downloadResource(const std::string& name, const std::string& save_path, ProgressCallback on_progress) {
  auto& st = state();
  Json body = Json::object();
  body["name"] = name;
  auto tok = st.postSigned("/api/v1/resource-token", body, true);
  if (!tok) return Result<std::string>{tok.code, tok.msg, ""};
  std::string baseUrl;
  {
    std::lock_guard<std::mutex> lk(st.mu);
    baseUrl = st.cfg.server_url;
  }
  const std::string url = joinUrl(baseUrl, tok.data.at("url").str(""));
  const std::string md5 = tok.data.at("md5").str("");
  return downloadFile(url, save_path, md5, std::move(on_progress));
}

Result<bool> downloadResourceToMemory(const std::string& name, std::vector<uint8_t>& out_bytes, ProgressCallback on_progress) {
  auto& st = state();
  Json body = Json::object();
  body["name"] = name;
  auto tok = st.postSigned("/api/v1/resource-token", body, true);
  if (!tok) return Result<bool>{tok.code, tok.msg, false};
  std::string baseUrl;
  {
    std::lock_guard<std::mutex> lk(st.mu);
    baseUrl = st.cfg.server_url;
  }
  const std::string url = joinUrl(baseUrl, tok.data.at("url").str(""));
  const std::string md5 = tok.data.at("md5").str("");
  return downloadToMemory(url, out_bytes, md5, std::move(on_progress));
}

Result<std::string> downloadFile(
    const std::string& url,
    const std::string& save_path,
    const std::string& expected_md5,
    ProgressCallback on_progress) {
  std::wstring wpath = utf8ToWide(save_path);
  std::ofstream ofs(wpath, std::ios::binary | std::ios::trunc);
  if (!ofs) return Result<std::string>{ERR_IO, "无法创建目标文件: " + save_path, ""};

  auto& st = state();
  int timeoutMs = 15000;
  {
    std::lock_guard<std::mutex> lk(st.mu);
    timeoutMs = st.cfg.timeout_ms;
  }
  std::string serverMd5, err;
  bool ok = httpDownloadStream(
      url, timeoutMs,
      [&](const uint8_t* p, size_t n) {
        ofs.write(reinterpret_cast<const char*>(p), static_cast<std::streamsize>(n));
        return ofs.good();
      },
      std::move(on_progress), serverMd5, err);
  ofs.close();
  if (!ok) {
    DeleteFileW(wpath.c_str());
    return Result<std::string>{ERR_NETWORK, err, ""};
  }
  const std::string want = !expected_md5.empty() ? toLowerAscii(expected_md5) : toLowerAscii(serverMd5);
  if (!want.empty()) {
    const std::string actual = FileMd5(save_path);
    if (actual != want) {
      DeleteFileW(wpath.c_str());
      return Result<std::string>{ERR_HASH, "文件 MD5 校验不一致", ""};
    }
  }
  return Result<std::string>{OK, "下载完成", save_path};
}

Result<bool> downloadToMemory(
    const std::string& url,
    std::vector<uint8_t>& out_bytes,
    const std::string& expected_md5,
    ProgressCallback on_progress) {
  out_bytes.clear();
  auto& st = state();
  int timeoutMs = 15000;
  {
    std::lock_guard<std::mutex> lk(st.mu);
    timeoutMs = st.cfg.timeout_ms;
  }
  std::string serverMd5, err;
  bool ok = httpDownloadStream(
      url, timeoutMs,
      [&](const uint8_t* p, size_t n) {
        out_bytes.insert(out_bytes.end(), p, p + n);
        return true;
      },
      std::move(on_progress), serverMd5, err);
  if (!ok) {
    out_bytes.clear();
    return Result<bool>{ERR_NETWORK, err, false};
  }
  const std::string want = !expected_md5.empty() ? toLowerAscii(expected_md5) : toLowerAscii(serverMd5);
  if (!want.empty()) {
    const std::string actual = BytesMd5(out_bytes.data(), out_bytes.size());
    if (actual != want) {
      out_bytes.clear();
      return Result<bool>{ERR_HASH, "内存资源 MD5 校验不一致", false};
    }
  }
  return Result<bool>{OK, "下载完成", true};
}

Result<bool> report(const std::string& type, const std::string& reason, const std::string& detail, bool ban_card) {
  Json body = Json::object();
  body["type"] = type;
  body["reason"] = reason;
  if (!detail.empty()) body["detail"] = detail;
  if (ban_card) body["ban_card"] = true;
  auto raw = state().postSigned("/api/v1/report", body, true);
  return Result<bool>{raw.code, raw.msg, static_cast<bool>(raw)};
}

void startHeartbeat(InvalidCallback on_invalid, int interval_sec, HeartbeatCallback on_beat) {
  auto& st = state();
  st.stopHeartbeat();
  st.hb_stop.store(false);
  st.hb_thread = std::thread([&st, on_invalid = std::move(on_invalid), on_beat = std::move(on_beat), interval_sec]() {
    std::unique_lock<std::mutex> lk(st.hb_mu);
    while (!st.hb_stop.load()) {
      int iv = interval_sec;
      if (iv <= 0) {
        std::lock_guard<std::mutex> slk(st.mu);
        iv = (std::max)(5, st.session.heartbeat_interval);
      }
      if (st.hb_cv.wait_for(lk, std::chrono::seconds(iv), [&st] { return st.hb_stop.load(); })) break;
      lk.unlock();
      auto r = heartbeat();
      if (on_beat) on_beat(r);
      if (!r && r.code != ERR_NETWORK) {
        if (on_invalid) on_invalid(r.code, r.msg);
        st.hb_stop.store(true);
        return;
      }
      lk.lock();
    }
  });
}

void stopHeartbeat() { state().stopHeartbeat(); }

bool isInitialized() {
  auto& st = state();
  std::lock_guard<std::mutex> lk(st.mu);
  return st.initialized;
}

AppInfo appInfo() {
  auto& st = state();
  std::lock_guard<std::mutex> lk(st.mu);
  return st.app_info;
}

bool isLoggedIn() {
  auto& st = state();
  std::lock_guard<std::mutex> lk(st.mu);
  return st.logged_in;
}

SessionInfo session() {
  auto& st = state();
  std::lock_guard<std::mutex> lk(st.mu);
  return st.session;
}

std::string hwid() {
  auto& st = state();
  std::lock_guard<std::mutex> lk(st.mu);
  return st.hwid;
}

}  // namespace mixrauth

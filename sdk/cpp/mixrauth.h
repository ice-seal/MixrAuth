#pragma once
/**
 * MixrAuth C++17 客户端 SDK（by MixrNet，Windows 原生，零第三方依赖）
 * - 头文件不引入 <windows.h>，不会污染调用方宏命名空间；
 * - 底层使用 WinHTTP（HTTPS/HTTP）+ Windows CNG ECDSA P-256 响应防伪验签；
 * - 零握手、无状态协议、单文件接入，支持每应用独立密钥无停机轮换。
 */

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace mixrauth {

/** 服务端业务码与客户端本地错误码 */
enum Code : int {
  OK                 = 0,
  CARD_NOT_FOUND     = 1001,
  CARD_BANNED        = 1002,
  CARD_EXPIRED       = 1003,
  HWID_MISMATCH      = 1004,
  APP_DISABLED       = 1006,
  APP_MAINTENANCE    = 1007,
  VERSION_TOO_LOW    = 1008,
  SESSION_INVALID    = 1009,
  KICKED             = 1010,
  UNBIND_LIMIT       = 1011,
  BAD_REQUEST        = 1012,
  NOT_LOGGED_IN      = 1014,
  RATE_LIMIT         = 1016,
  CARD_NOT_ACTIVATED = 1017,
  BLACKLISTED        = 1018,
  TRIAL_DISABLED     = 1019,
  TRIAL_ENDED        = 1020,
  DEVICE_LIMIT       = 1022,
  FROZEN             = 1023,
  FUNC_NOT_FOUND     = 1024,
  FUNC_ERROR         = 1025,
  RESOURCE_NOT_FOUND = 1026,
  INTEGRITY_FAILED   = 1027,
  FUNC_LIMIT         = 1028,
  POINTS_EXHAUSTED   = 1029,

  ERR_NETWORK        = -1,
  ERR_JSON           = -2,
  ERR_SIGNATURE      = -3,
  ERR_NONCE          = -4,
  ERR_HASH           = -5,
  ERR_IO             = -6,
};

/** 轻量内置 JSON 值类型（零第三方库依赖） */
class Json {
 public:
  enum class Type { Null, Bool, Int, Double, String, Array, Object };
  using Array  = std::vector<Json>;
  using Object = std::map<std::string, Json>;

  Json() : type_(Type::Null) {}
  Json(std::nullptr_t) : type_(Type::Null) {}
  Json(bool b) : type_(Type::Bool), b_(b) {}
  Json(int v) : type_(Type::Int), i_(v) {}
  Json(int64_t v) : type_(Type::Int), i_(v) {}
  Json(double v) : type_(Type::Double), d_(v) {}
  Json(const char* s) : type_(Type::String), s_(s ? s : "") {}
  Json(std::string s) : type_(Type::String), s_(std::move(s)) {}
  Json(Array a) : type_(Type::Array), a_(std::move(a)) {}
  Json(Object o) : type_(Type::Object), o_(std::move(o)) {}

  static Json object() { return Json(Object{}); }
  static Json array() { return Json(Array{}); }
  static bool parse(const std::string& text, Json& out);

  Type type() const { return type_; }
  bool isNull() const { return type_ == Type::Null; }
  bool isObject() const { return type_ == Type::Object; }
  bool isArray() const { return type_ == Type::Array; }

  bool boolean(bool def = false) const { return type_ == Type::Bool ? b_ : def; }
  int64_t i64(int64_t def = 0) const;
  double dbl(double def = 0.0) const;
  const std::string& str() const;
  std::string str(const std::string& def) const { return type_ == Type::String ? s_ : def; }
  const Array& arr() const { return a_; }
  const Object& obj() const { return o_; }

  bool has(const std::string& key) const { return type_ == Type::Object && o_.find(key) != o_.end(); }
  const Json& at(const std::string& key) const;
  Json& operator[](const std::string& key);
  void push_back(Json v);

  std::string dump() const;

 private:
  Type type_ = Type::Null;
  bool b_ = false;
  int64_t i_ = 0;
  double d_ = 0.0;
  std::string s_;
  Array a_;
  Object o_;
};

/** 通用返回包装 */
template <typename T>
struct Result {
  int code = OK;
  std::string msg;
  T data{};
  explicit operator bool() const { return code == OK; }
};

struct Config {
  std::string server_url;       // 例如 "https://auth.mixrnet.com" 或 "http://127.0.0.1:8080"
  std::string app_id;           // 应用标识，例如 "demo"
  std::string sign_pub;         // 该应用的 ECDSA P-256 Base64 公钥（从后台复制）
  std::string sign_pub_backup;  // 可选：密钥轮换过渡期备用公钥
  std::string version = "1.0.0";
  std::string hwid;             // 留空自动采集本机硬件指纹
  bool send_binary_hash = false;// 是否在登录/试用时附带当前可执行文件 SHA-256
  int timeout_ms = 15000;
};

struct UpdateInfo {
  std::string latest_version;
  std::string min_version;
  bool force_update = false;
  std::string update_url;
  std::string update_notes;
  std::string update_md5;
  bool has_update = false;
};

struct Announcement {
  int64_t id = 0;
  std::string title;
  std::string content;
  std::string type;  // info | warning | popup
};

/** 服务端按应用下发的初始化配置（由 client.init(...) 一次拉齐） */
struct AppInfo {
  std::string hwid;             // 本次初始化生效的设备指纹（未传自定义 hwid 时由 init 自动采集）
  std::string brand_name;
  std::string app_id;
  std::string app_name;
  std::string status;           // enabled | maintenance | disabled
  std::string maintenance_msg;
  bool frozen = false;
  int heartbeat_interval = 30;
  bool allow_multi_login = false;
  int max_unbinds = -1;         // -1 表示不限
  double unbind_deduct_hours = 0.0;
  bool trial_enabled = false;
  int64_t trial_seconds = 0;
  std::string integrity_mode;   // off | log | enforce
  UpdateInfo update;
  std::vector<Announcement> announcements;
  int64_t server_time = 0;
};

/** 本地展示格式化辅助（按用户本机时区，纯本地计算不发起网络请求） */
std::string formatDuration(int64_t seconds);
std::string formatTime(int64_t ms_timestamp);

struct SessionInfo {
  std::string token;
  std::string card_key;
  std::string card_type;
  bool is_trial = false;
  int64_t expire_at = 0;          // 毫秒时间戳，0 表示永久
  int64_t remaining_seconds = -1; // -1 表示永久
  bool has_points = false;
  int64_t points = 0;
  int64_t points_total = 0;
  int heartbeat_interval = 30;
  int64_t vars_version = 0;
  std::map<std::string, std::string> vars;
  std::vector<Announcement> announcements;
  UpdateInfo update;
  int64_t server_time = 0;

  std::string remainingText() const { return formatDuration(remaining_seconds); }
  std::string expireText() const { return formatTime(expire_at); }
};

struct CardInfo {
  std::string card_key;
  std::string card_type;
  std::string status;  // unused | active | expired | banned | frozen
  int64_t duration_seconds = -1;
  int64_t activated_at = 0;
  int64_t expire_at = 0;
  int64_t remaining_seconds = -1;
  bool has_points = false;
  int64_t points = 0;
  int64_t points_total = 0;
  int max_devices = 1;
  int bound_devices = 0;
  bool hwid_bound = false;
  int unbind_count = 0;
  int max_unbinds = -1;             // -1 表示不限
  int free_unbinds_left = 0;        // 当前周期剩余免费解绑次数
  double unbind_deduct_hours = 0.0; // 超出免费次数后，每次解绑扣除小时数

  /** 预计下一次自助解绑将会扣除的小时数（有免费次数则为 0） */
  double nextUnbindDeductHours() const { return free_unbinds_left > 0 ? 0.0 : unbind_deduct_hours; }
  std::string remainingText() const { return formatDuration(remaining_seconds); }
  std::string expireText() const { return formatTime(expire_at); }
};

struct UnbindInfo {
  int unbind_count = 0;
  int max_unbinds = -1;
  bool free_unbind = false;
  int free_unbinds_left = 0;
  double deduct_hours = 0.0;  // 本次解绑实际扣除的小时数
  int64_t expire_at = 0;
  int64_t remaining_seconds = -1;
};

struct ResourceItem {
  std::string name;
  std::string filename;
  int64_t size = 0;
  std::string md5;
  std::string content_type;
  std::string remark;
  int64_t updated_at = 0;
};

using ProgressCallback  = std::function<void(int64_t downloaded, int64_t total)>;
using InvalidCallback   = std::function<void(int code, const std::string& msg)>;
using HeartbeatCallback = std::function<void(const Result<SessionInfo>& result)>;

/** 编译期轻量字符串 XOR 混淆（减少二进制明文公钥/地址暴露） */
namespace detail {
template <size_t N, uint8_t K>
class ObfStr {
 public:
  constexpr ObfStr(const char (&s)[N]) {
    for (size_t i = 0; i < N; ++i) buf_[i] = static_cast<uint8_t>(s[i]) ^ static_cast<uint8_t>(K + i * 17u);
  }
  std::string str() const {
    std::string out(N > 0 ? N - 1 : 0, '\0');
    for (size_t i = 0; i + 1 < N; ++i) out[i] = static_cast<char>(buf_[i] ^ static_cast<uint8_t>(K + i * 17u));
    return out;
  }
 private:
  uint8_t buf_[N]{};
};
}  // namespace detail

#define MIXRAUTH_STR(lit) (::mixrauth::detail::ObfStr<sizeof(lit), static_cast<uint8_t>((__LINE__ * 31u + 73u) & 0xFFu)>(lit).str())

/** 本机指纹与摘要工具 */
std::string GetHWID();
std::string FileSha256(const std::string& path);
std::string SelfSha256();
std::string FileMd5(const std::string& path);
std::string BytesMd5(const uint8_t* data, size_t len);

/** 基础反调试检测 */
namespace guard {
bool isDebuggerPresent();
std::string checkAll();
}  // namespace guard

// ======================== 核心函数式 API（全局线程安全） ========================

// 无状态初始化：传入服务端地址、应用标识、公钥、版本号与可选设备码（hwid 留空则在 init 内自动采集本机指纹）
Result<AppInfo> init(
    const std::string& server_url,
    const std::string& app_id,
    const std::string& sign_pub,
    const std::string& version = "1.0.0",
    const std::string& hwid = "");
Result<AppInfo> init(Config cfg);

// 认证与会话
Result<SessionInfo> login(const std::string& card_key);
Result<SessionInfo> trial();
Result<SessionInfo> heartbeat();
Result<bool> logout();

// 无需登录的公开查询与解绑
Result<CardInfo> query(const std::string& card_key);
Result<UnbindInfo> unbind(const std::string& card_key);
Result<UpdateInfo> checkUpdate();
Result<std::vector<Announcement>> announcements();

// 登录后可用能力
Result<std::map<std::string, std::string>> refreshVars();
std::string var(const std::string& key, const std::string& def = "");
Result<int64_t> consumePoints(int64_t amount, const std::string& reason = "");
Result<Json> call(const std::string& name, const Json& params = Json::object());

// 卡密云端 KV
Result<std::map<std::string, std::string>> getCardData(const std::string& key = "");
Result<bool> setCardData(const std::string& key, const std::string& value);
Result<bool> delCardData(const std::string& key);

// 资源分发与文件下载（内置 MD5 校验）
Result<std::vector<ResourceItem>> listResources();
Result<std::string> downloadResource(const std::string& name, const std::string& save_path, ProgressCallback on_progress = nullptr);
Result<bool> downloadResourceToMemory(const std::string& name, std::vector<uint8_t>& out_bytes, ProgressCallback on_progress = nullptr);
Result<std::string> downloadFile(const std::string& url, const std::string& save_path, const std::string& expected_md5 = "", ProgressCallback on_progress = nullptr);
Result<bool> downloadToMemory(const std::string& url, std::vector<uint8_t>& out_bytes, const std::string& expected_md5 = "", ProgressCallback on_progress = nullptr);

// 风控上报（type = "warn" | "report"）
Result<bool> report(const std::string& type, const std::string& reason, const std::string& detail = "", bool ban_card = false);

// 后台定时心跳（interval_sec <= 0 时自动跟随服务端下发的 heartbeat_interval，并在后台修改后下一跳动态热更新）
void startHeartbeat(InvalidCallback on_invalid, int interval_sec = 0, HeartbeatCallback on_beat = nullptr);
void stopHeartbeat();

// 状态访问
bool isInitialized();
AppInfo appInfo();
bool isLoggedIn();
SessionInfo session();
std::string hwid();

}  // namespace mixrauth

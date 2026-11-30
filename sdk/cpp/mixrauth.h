#ifndef MIXRAUTH_H
#define MIXRAUTH_H

/**
 * MixrAuth 纯 C 语言客户端 SDK（Windows 原生，零第三方依赖，C / C++ 通用）
 *
 * 特点：
 *   - 仅依赖 Windows 系统库：winhttp.lib、bcrypt.lib；
 *   - 头文件不引入 <windows.h>，无任何宏污染，可直接编译为静态库或 DLL；
 *   - 纯函数式 API，不自动采集硬件码，由开发者自行获取机器码后传入 mixrauth_init(...)；
 *   - 底层使用标准 HTTPS/HTTP JSON + 应用专属 ECDSA P-256 响应验签 + 随机 Nonce 防重放。
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 业务码与本地错误码 ==================== */

typedef enum MixrCode {
  MIXRAUTH_OK                 = 0,
  MIXRAUTH_CARD_NOT_FOUND     = 1001,
  MIXRAUTH_CARD_BANNED        = 1002,
  MIXRAUTH_CARD_EXPIRED       = 1003,
  MIXRAUTH_HWID_MISMATCH      = 1004,
  MIXRAUTH_APP_DISABLED       = 1006,
  MIXRAUTH_APP_MAINTENANCE    = 1007,
  MIXRAUTH_VERSION_TOO_LOW    = 1008,
  MIXRAUTH_SESSION_INVALID    = 1009,
  MIXRAUTH_KICKED             = 1010,
  MIXRAUTH_UNBIND_LIMIT       = 1011,
  MIXRAUTH_BAD_REQUEST        = 1012,
  MIXRAUTH_NOT_LOGGED_IN      = 1014,
  MIXRAUTH_RATE_LIMIT         = 1016,
  MIXRAUTH_CARD_NOT_ACTIVATED = 1017,
  MIXRAUTH_BLACKLISTED        = 1018,
  MIXRAUTH_TRIAL_DISABLED     = 1019,
  MIXRAUTH_TRIAL_ENDED        = 1020,
  MIXRAUTH_DEVICE_LIMIT       = 1022,
  MIXRAUTH_FROZEN             = 1023,
  MIXRAUTH_FUNC_NOT_FOUND     = 1024,
  MIXRAUTH_FUNC_ERROR         = 1025,
  MIXRAUTH_RESOURCE_NOT_FOUND = 1026,
  MIXRAUTH_INTEGRITY_FAILED   = 1027,
  MIXRAUTH_FUNC_LIMIT         = 1028,
  MIXRAUTH_POINTS_EXHAUSTED   = 1029,

  MIXRAUTH_ERR_NETWORK        = -1,
  MIXRAUTH_ERR_JSON           = -2,
  MIXRAUTH_ERR_SIGNATURE      = -3,
  MIXRAUTH_ERR_NONCE          = -4,
  MIXRAUTH_ERR_HASH           = -5,
  MIXRAUTH_ERR_IO             = -6,
  MIXRAUTH_ERR_BUFFER         = -7
} MixrCode;

/* ==================== 数据结构 ==================== */

#define MIXRAUTH_MAX_ANNOUNCEMENTS 16

/** 高级初始化配置（需要备用轮换公钥 / 程序指纹校验 / 自定义超时时传给 mixrauth_init_ex） */
typedef struct MixrConfig {
  const char* server_url;       /* 必填，如 "https://auth.mixrnet.com" */
  const char* app_id;           /* 必填，如 "demo" */
  const char* sign_pub;         /* 必填，该应用的 ECDSA P-256 Base64 公钥 */
  const char* sign_pub_backup;  /* 可选，密钥轮换过渡期备用公钥 */
  const char* version;          /* 可选，客户端版本号，默认 "1.0.0" */
  const char* hwid;             /* 必填，由开发者自行采集后传入的机器码 */
  int         send_binary_hash; /* 可选，1=登录/试用时附带当前 EXE 的 SHA-256 指纹 */
  int         timeout_ms;       /* 可选，请求超时毫秒数，<=0 默认 15000 */
} MixrConfig;

typedef struct MixrUpdateInfo {
  char latest_version[32];
  char min_version[32];
  int  force_update;            /* 0=否, 1=强制更新 */
  char update_url[512];
  char update_notes[1024];
  char update_md5[64];
  int  has_update;              /* 0=已是最新, 1=有新版本 */
} MixrUpdateInfo;

typedef struct MixrAnnouncement {
  int64_t id;
  char    title[128];
  char    content[1024];
  char    type[16];             /* "info" | "warning" | "popup" */
} MixrAnnouncement;

/** 服务端按应用下发的初始化配置（由 mixrauth_init 一次拉齐） */
typedef struct MixrAppInfo {
  char             brand_name[64];
  char             app_id[64];
  char             app_name[128];
  char             status[32];          /* "enabled" | "maintenance" | "disabled" */
  char             maintenance_msg[256];
  int              frozen;              /* 0=正常, 1=已冻结 */
  int              heartbeat_interval;  /* 服务端下发的心跳间隔（秒） */
  int              allow_multi_login;
  int              max_unbinds;         /* -1 表示不限 */
  double           unbind_deduct_hours; /* 超出免费次数后每次解绑扣除小时数 */
  int              trial_enabled;
  int64_t          trial_seconds;
  char             integrity_mode[16];  /* "off" | "log" | "enforce" */
  MixrUpdateInfo   update;
  MixrAnnouncement announcements[MIXRAUTH_MAX_ANNOUNCEMENTS];
  int              announcement_count;
  int64_t          server_time;
} MixrAppInfo;

typedef struct MixrSession {
  char           token[128];
  char           card_key[128];
  char           card_type[64];
  int            is_trial;
  int64_t        expire_at;         /* 毫秒时间戳，0 表示永久 */
  int64_t        remaining_seconds; /* -1 表示永久 */
  int            has_points;
  int64_t        points;
  int64_t        points_total;
  int            heartbeat_interval;
  int64_t        vars_version;
  MixrUpdateInfo update;
  int64_t        server_time;
} MixrSession;

typedef struct MixrCardInfo {
  char    card_key[128];
  char    card_type[64];
  char    status[32];               /* unused | active | expired | banned | frozen */
  int64_t duration_seconds;         /* -1 表示永久 */
  int64_t activated_at;
  int64_t expire_at;
  int64_t remaining_seconds;        /* -1 表示永久 */
  int     has_points;
  int64_t points;
  int64_t points_total;
  int     max_devices;
  int     bound_devices;
  int     hwid_bound;
  int     unbind_count;
  int     max_unbinds;              /* -1 表示不限 */
  int     free_unbinds_left;        /* 当前周期剩余免费解绑次数 */
  double  unbind_deduct_hours;      /* 超出免费次数后每次解绑扣除小时数 */
  double  next_unbind_deduct_hours; /* 预计下一次自助解绑将扣除的小时数（有免费次数为 0） */
} MixrCardInfo;

typedef struct MixrUnbindInfo {
  int     unbind_count;
  int     max_unbinds;
  int     free_unbind;              /* 1=本次免费，0=本次扣时 */
  int     free_unbinds_left;
  double  deduct_hours;             /* 本次解绑实际扣除的小时数 */
  int64_t expire_at;
  int64_t remaining_seconds;
} MixrUnbindInfo;

typedef struct MixrResourceItem {
  char    name[64];
  char    filename[256];
  int64_t size;
  char    md5[64];
  char    content_type[128];
  char    remark[256];
  int64_t updated_at;
} MixrResourceItem;

/* 回调函数指针（均支持携带自定义 userdata） */
typedef void (*MixrProgressCallback)(int64_t downloaded, int64_t total, void* userdata);
typedef void (*MixrInvalidCallback)(int code, const char* msg, void* userdata);
typedef void (*MixrHeartbeatCallback)(int code, const char* msg, const MixrSession* session, void* userdata);

/* ==================== 初始化与状态查询 ==================== */

/**
 * 无状态初始化：传入服务端地址、应用标识、验签公钥、版本号与开发者自行获取的机器码 hwid。
 * 一次请求即可拉回该应用的品牌名、状态、心跳间隔、解绑扣时、试用开关、版本更新与公告。
 * 成功返回 MIXRAUTH_OK (0)；out_info 可传 NULL。
 */
int mixrauth_init(
    const char*  server_url,
    const char*  app_id,
    const char*  sign_pub,
    const char*  version,
    const char*  hwid,
    MixrAppInfo* out_info);

/** 高级初始化（支持备用轮换公钥、二进制指纹校验、自定义超时等） */
int mixrauth_init_ex(const MixrConfig* cfg, MixrAppInfo* out_info);

/** 获取当前线程最近一次 API 调用的状态码与服务端/本地提示文案（永不返回 NULL） */
int         mixrauth_last_code(void);
const char* mixrauth_last_msg(void);

int         mixrauth_is_initialized(void);
int         mixrauth_is_logged_in(void);
int         mixrauth_get_app_info(MixrAppInfo* out_info);
int         mixrauth_get_session(MixrSession* out_session);
const char* mixrauth_hwid(char* out_buf, size_t buf_size);

/* ==================== 认证与会话 ==================== */

int mixrauth_login(const char* card_key, MixrSession* out_session);
int mixrauth_trial(MixrSession* out_session);
int mixrauth_heartbeat(MixrSession* out_session);
int mixrauth_logout(void);

/**
 * 启动后台定时心跳线程：
 *   - interval_sec <= 0 时完全跟随服务端下发的 heartbeat_interval，并在后台修改后下一跳自动热生效；
 *   - on_invalid 在会话被踢/封禁/冻结/到期时回调；
 *   - on_beat 可传 NULL，非空时每次心跳完成后回调最新 MixrSession。
 */
void mixrauth_start_heartbeat(
    MixrInvalidCallback   on_invalid,
    int                   interval_sec,
    MixrHeartbeatCallback on_beat,
    void*                 userdata);

void mixrauth_stop_heartbeat(void);

/* ==================== 公开查询与自助解绑 ==================== */

int mixrauth_query(const char* card_key, MixrCardInfo* out_card);
int mixrauth_unbind(const char* card_key, MixrUnbindInfo* out_unbind);
int mixrauth_check_update(MixrUpdateInfo* out_update);
int mixrauth_announcements(MixrAnnouncement* out_list, int max_count, int* out_count);

/* ==================== 远程变量 / 扣点 / 云函数 / 云端 KV ==================== */

int         mixrauth_refresh_vars(void);
const char* mixrauth_var(const char* key, char* out_buf, size_t buf_size, const char* default_val);
int         mixrauth_var_count(void);
int         mixrauth_var_at(int index, char* key_buf, size_t key_size, char* val_buf, size_t val_size);

int mixrauth_consume_points(int64_t amount, const char* reason, int64_t* out_points);

/**
 * 调用服务端 JS 云函数：
 *   - params_json 传入 JSON 对象字符串（如 "{\"a\":18,\"b\":24}"，可传 NULL 表示 "{}"）；
 *   - 返回值 result 会以 JSON 字符串写入 out_json（可传 NULL）。
 */
int mixrauth_call(const char* func_name, const char* params_json, char* out_json, size_t out_size);

int mixrauth_card_data_set(const char* key, const char* value);
int mixrauth_card_data_get(const char* key, char* out_val, size_t val_size);
int mixrauth_card_data_del(const char* key);

/* ==================== 资源分发与下载（内置 MD5 校验） ==================== */

int mixrauth_list_resources(MixrResourceItem* out_list, int max_count, int* out_count);

int mixrauth_download_resource(
    const char*          name,
    const char*          save_path,
    MixrProgressCallback on_progress,
    void*                userdata);

/** 下载资源到内存缓冲区；成功后必须调用 mixrauth_free(*out_data) 释放 */
int mixrauth_download_resource_mem(
    const char*          name,
    uint8_t**            out_data,
    size_t*              out_len,
    MixrProgressCallback on_progress,
    void*                userdata);

int mixrauth_download_file(
    const char*          url,
    const char*          save_path,
    const char*          expected_md5,
    MixrProgressCallback on_progress,
    void*                userdata);

/** 下载任意 URL 到内存缓冲区；成功后必须调用 mixrauth_free(*out_data) 释放 */
int mixrauth_download_mem(
    const char*          url,
    uint8_t**            out_data,
    size_t*              out_len,
    const char*          expected_md5,
    MixrProgressCallback on_progress,
    void*                userdata);

void mixrauth_free(void* ptr);

/* ==================== 风控上报 / 格式化 / 摘要与反调试 ==================== */

/** 风控上报（type 为 "warn" 或 "report"；ban_card=1 可联动封卡） */
int mixrauth_report(const char* type, const char* reason, const char* detail, int ban_card);

/** 本地时长与时间格式化（按用户本机时区，返回 out_buf 指针，可直接放进 printf） */
const char* mixrauth_format_duration(int64_t seconds, char* out_buf, size_t buf_size);
const char* mixrauth_format_time(int64_t ms_timestamp, char* out_buf, size_t buf_size);

/** 文件与内存摘要工具（返回 1 成功，0 失败） */
int mixrauth_file_sha256(const char* path, char out_hex[65]);
int mixrauth_self_sha256(char out_hex[65]);
int mixrauth_file_md5(const char* path, char out_hex[33]);
int mixrauth_bytes_md5(const uint8_t* data, size_t len, char out_hex[33]);

/** 基础反调试检测（返回 1 表示检测到调试器；guard_check 返回原因字符串或 NULL） */
int         mixrauth_is_debugger_present(void);
const char* mixrauth_guard_check(void);

#ifdef __cplusplus
}
#endif

#endif /* MIXRAUTH_H */

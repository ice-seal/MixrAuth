#ifndef MIXRAUTH_H
#define MIXRAUTH_H

/**
 * MixrAuth 客户端 SDK 头文件（C 风格接口，C / C++ 通用，Windows 原生零第三方依赖）
 *
 * 接入说明：
 *   1. 将 mixrauth.h 与 mixrauth.cpp 加入工程，链接 winhttp.lib、bcrypt.lib（VS 已通过 #pragma 自动链接）；
 *   2. 头文件不引入 <windows.h>，不会污染宏命名空间；
 *   3. 机器码 hwid 不由 SDK 自动采集，需开发者自行获取后传入 mixrauth_init(...)；
 *   4. 所有接口均为线程安全；返回 int 的接口返回 MIXRAUTH_OK (0) 表示成功，非 0 为业务码或本地错误码，
 *      可通过 mixrauth_last_msg() 获取当前线程最近一次调用的中文提示（成功或失败均有文案）。
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 业务码与本地错误码 ==================== */

/**
 * 接口返回码：
 *   - == 0  : 成功（MIXRAUTH_OK）
 *   - >  0  : 服务端返回的业务状态码（已通过 ECDSA P-256 验签）
 *   - <  0  : 客户端本地错误码（网络断开、验签失败、MD5 不一致等）
 */
typedef enum MixrCode {
  MIXRAUTH_OK                 = 0,    /* 成功 */

  /* 服务端业务码（1001 ~ 1029） */
  MIXRAUTH_CARD_NOT_FOUND     = 1001, /* 卡密不存在（或不属于当前应用） */
  MIXRAUTH_CARD_BANNED        = 1002, /* 卡密已被封禁 */
  MIXRAUTH_CARD_EXPIRED       = 1003, /* 卡密已到期 */
  MIXRAUTH_HWID_MISMATCH      = 1004, /* 机器码与卡密已绑定设备不匹配 */
  MIXRAUTH_APP_DISABLED       = 1006, /* 应用不存在或已停用 */
  MIXRAUTH_APP_MAINTENANCE    = 1007, /* 应用正在维护中（具体提示见 mixrauth_last_msg()） */
  MIXRAUTH_VERSION_TOO_LOW    = 1008, /* 客户端版本低于服务端设置的最低允许版本 */
  MIXRAUTH_SESSION_INVALID    = 1009, /* 登录会话已失效或超时，需重新登录 */
  MIXRAUTH_KICKED             = 1010, /* 会话已被踢下线（管理员手动踢出或异地顶号） */
  MIXRAUTH_UNBIND_LIMIT       = 1011, /* 已达到该卡密允许的最大解绑次数上限 */
  MIXRAUTH_BAD_REQUEST        = 1012, /* 请求参数缺失或格式不合法 */
  MIXRAUTH_NOT_LOGGED_IN      = 1014, /* 尚未登录，无法调用需要登录态的接口 */
  MIXRAUTH_RATE_LIMIT         = 1016, /* 请求频率超限，请稍后重试 */
  MIXRAUTH_CARD_NOT_ACTIVATED = 1017, /* 卡密尚未激活（未首次登录），无法执行该操作 */
  MIXRAUTH_BLACKLISTED        = 1018, /* 当前 IP 或机器码命中黑白名单限制 */
  MIXRAUTH_TRIAL_DISABLED     = 1019, /* 当前应用未开启免费试用功能 */
  MIXRAUTH_TRIAL_ENDED        = 1020, /* 当前设备的免费试用时长已用完 */
  MIXRAUTH_DEVICE_LIMIT       = 1022, /* 该卡密已达到同时可绑定的最大设备数量 */
  MIXRAUTH_FROZEN             = 1023, /* 卡密或所属应用已被管理员冻结 */
  MIXRAUTH_FUNC_NOT_FOUND     = 1024, /* 请求的云函数不存在或已禁用 */
  MIXRAUTH_FUNC_ERROR         = 1025, /* 云函数执行报错或超时（若已扣点则服务端会自动退点） */
  MIXRAUTH_RESOURCE_NOT_FOUND = 1026, /* 请求的资源文件不存在或未开放下载 */
  MIXRAUTH_INTEGRITY_FAILED   = 1027, /* 客户端程序 SHA-256 指纹未在服务端白名单中 */
  MIXRAUTH_FUNC_LIMIT         = 1028, /* 已达到该云函数单卡每日调用次数上限 */
  MIXRAUTH_POINTS_EXHAUSTED   = 1029, /* 点卡剩余点数不足 */

  /* 客户端本地错误码（< 0） */
  MIXRAUTH_ERR_NETWORK        = -1,   /* 网络连接失败、超时或服务器不可达 */
  MIXRAUTH_ERR_JSON           = -2,   /* 服务端返回了非法的 JSON 数据 */
  MIXRAUTH_ERR_SIGNATURE      = -3,   /* ECDSA P-256 响应验签失败（公钥错误、抓包改包或本地劫持） */
  MIXRAUTH_ERR_NONCE          = -4,   /* 服务端回显的 Nonce 与请求不一致（疑似重放攻击） */
  MIXRAUTH_ERR_HASH           = -5,   /* 下载的文件/内存资源 MD5 与预期不一致 */
  MIXRAUTH_ERR_IO             = -6,   /* 本地文件创建或读写失败 */
  MIXRAUTH_ERR_BUFFER         = -7    /* 提供的输出缓冲区不足 */
} MixrCode;

/* ==================== 数据结构 ==================== */

/** MixrAppInfo 中单次最多携带的公告条数（超出部分可调用 mixrauth_announcements 拉取） */
#define MIXRAUTH_MAX_ANNOUNCEMENTS 6

/**
 * 高级初始化配置（传给 mixrauth_init_ex）。
 * 使用前请先 memset(&cfg, 0, sizeof(cfg)) 再填充所需字段。
 */
typedef struct MixrConfig {
  const char* server_url;       /* [必填] 服务端根地址，如 "https://auth.mixrnet.com"（末尾无需斜杠） */
  const char* app_id;           /* [必填] 应用标识，如 "demo" */
  const char* sign_pub;         /* [必填] 该应用的 ECDSA P-256 Base64 验签公钥（65 字节非压缩格式，不可为空） */
  const char* sign_pub_backup;  /* [可选] 密钥无停机轮换过渡期备用公钥；不用时传 NULL */
  const char* version;          /* [可选] 当前客户端版本号，如 "1.0.0"；传 NULL 默认 "1.0.0" */
  const char* hwid;             /* [必填] 机器码，由开发者按自身策略自行采集后传入，不可为空 */
  int         send_binary_hash; /* [可选] 1=登录/试用时自动计算并上报当前 EXE 的 SHA-256 指纹；0=关闭 */
  int         timeout_ms;       /* [可选] HTTP 超时时间（毫秒），<=0 默认 15000 */
} MixrConfig;

/** 应用版本更新策略信息 */
typedef struct MixrUpdateInfo {
  char latest_version[32];      /* 服务端配置的最新版本号 */
  char min_version[32];         /* 最低允许登录的版本号（为空表示不限制） */
  int  force_update;            /* 是否强制更新：1=是，0=否 */
  char update_url[512];         /* 新版本下载地址 */
  char update_notes[512];       /* 更新日志说明 */
  char update_md5[64];          /* 更新包 MD5 校验值（可能为空） */
  int  has_update;              /* 当前客户端版本是否低于 latest_version：1=有更新，0=已是最新 */
} MixrUpdateInfo;

/** 单条客户端公告 */
typedef struct MixrAnnouncement {
  int64_t id;                   /* 公告唯一 ID */
  char    title[128];           /* 公告标题 */
  char    content[512];         /* 公告正文内容 */
  char    type[16];             /* 展示类型："info" 普通 | "warning" 警告 | "popup" 弹窗 */
} MixrAnnouncement;

/**
 * 应用公共初始化信息（由 mixrauth_init / mixrauth_init_ex 一次拉回）。
 * 适合在软件启动、用户登录前用于渲染界面、检查维护/更新/公告与展示试用入口。
 */
typedef struct MixrAppInfo {
  char             brand_name[64];                         /* 系统设置中的品牌名称 */
  char             app_id[64];                             /* 应用标识 */
  char             app_name[128];                          /* 应用显示名称 */
  char             status[32];                             /* 运行状态："enabled" 正常 | "maintenance" 维护中 | "disabled" 停用 */
  char             maintenance_msg[256];                   /* 维护状态下的提示文案 */
  int              frozen;                                 /* 应用是否被全局冻结：1=已冻结，0=正常 */
  int              heartbeat_interval;                     /* 服务端下发的心跳间隔（秒） */
  int              allow_multi_login;                      /* 是否允许同设备多开登录：1=允许，0=互踢 */
  int              max_unbinds;                            /* 卡密默认最大解绑次数；-1 表示不限次数 */
  double           unbind_deduct_hours;                    /* 超出免费次数后，每次自助解绑扣除的小时数 */
  int              trial_enabled;                          /* 是否开启免费试用：1=开启，0=关闭 */
  int64_t          trial_seconds;                          /* 免费试用总时长（秒） */
  char             integrity_mode[16];                     /* 程序指纹校验模式："off" 关闭 | "log" 仅记录 | "enforce" 强制拦截 */
  MixrUpdateInfo   update;                                 /* 当前应用的版本更新信息 */
  MixrAnnouncement announcements[MIXRAUTH_MAX_ANNOUNCEMENTS]; /* 当前生效的公告列表 */
  int              announcement_count;                     /* announcements 有效条数 */
  int64_t          server_time;                            /* 服务端当前毫秒时间戳 */
} MixrAppInfo;

/** 当前登录会话信息（由 mixrauth_login / mixrauth_trial / mixrauth_heartbeat 返回） */
typedef struct MixrSession {
  char           token[128];         /* 会话令牌（SDK 内部自动携带，一般无需手动使用） */
  char           card_key[128];      /* 登录卡密（试用会话为空字符串） */
  char           card_type[64];      /* 卡种名称（试用会话为 "免费试用"） */
  int            is_trial;           /* 是否为免费试用会话：1=试用，0=正式卡密 */
  int64_t        expire_at;          /* 到期毫秒时间戳；0 表示永久有效（可用 mixrauth_format_time 格式化） */
  int64_t        remaining_seconds;  /* 剩余有效秒数；-1 表示永久有效（可用 mixrauth_format_duration 格式化） */
  int            has_points;         /* 是否包含点数属性：1=点卡/混合卡，0=纯时长卡 */
  int64_t        points;             /* 当前剩余点数（has_points==1 时有效） */
  int64_t        points_total;       /* 初始总点数（has_points==1 时有效） */
  int            heartbeat_interval; /* 服务端最新下发的心跳间隔（秒） */
  int64_t        vars_version;       /* 当前已同步的远程变量版本号（用于增量热更新） */
  MixrUpdateInfo update;             /* 版本更新信息（仅 login/trial 时填充） */
  int64_t        server_time;        /* 服务端当前毫秒时间戳 */
} MixrSession;

/** 卡密详细信息（由 mixrauth_query 返回，登录前即可调用） */
typedef struct MixrCardInfo {
  char    card_key[128];             /* 卡密字符串 */
  char    card_type[64];             /* 卡种名称 */
  char    status[32];                /* 当前状态："unused" 未激活 | "active" 正常 | "expired" 已到期 | "banned" 已封禁 | "frozen" 已冻结 */
  int64_t duration_seconds;          /* 激活后总时长（秒）；-1 表示永久 */
  int64_t activated_at;              /* 首次激活毫秒时间戳；0 表示未激活 */
  int64_t expire_at;                 /* 到期毫秒时间戳；0 表示永久或未激活 */
  int64_t remaining_seconds;         /* 剩余有效秒数；-1 表示永久 */
  int     has_points;                /* 是否为点卡：1=是，0=否 */
  int64_t points;                    /* 剩余点数 */
  int64_t points_total;              /* 初始总点数 */
  int     max_devices;               /* 允许同时绑定的最大设备数 */
  int     bound_devices;             /* 当前已绑定设备数 */
  int     hwid_bound;                /* 当前初始化的机器码是否已绑定到此卡：1=是，0=否 */
  int     unbind_count;              /* 累计已计费解绑次数 */
  int     max_unbinds;               /* 允许最大解绑次数；-1 表示不限 */
  int     free_unbinds_left;         /* 当前周期内剩余的免费解绑次数 */
  double  unbind_deduct_hours;       /* 超出免费次数后，每次解绑扣除的小时数 */
  double  next_unbind_deduct_hours;  /* 预计下一次解绑将扣除的小时数（有免费次数时为 0） */
} MixrCardInfo;

/** 自助解绑执行结果（由 mixrauth_unbind 返回） */
typedef struct MixrUnbindInfo {
  int     unbind_count;              /* 解绑后累计已计费解绑次数 */
  int     max_unbinds;               /* 最大解绑次数；-1 表示不限 */
  int     free_unbind;               /* 本次是否使用了免费解绑额度：1=免费，0=扣时 */
  int     free_unbinds_left;         /* 本次解绑后当前周期剩余免费次数 */
  double  deduct_hours;              /* 本次解绑实际扣除的小时数 */
  int64_t expire_at;                 /* 解绑扣时后的最新到期毫秒时间戳；0 表示永久 */
  int64_t remaining_seconds;         /* 解绑扣时后的最新剩余秒数；-1 表示永久 */
} MixrUnbindInfo;

/** 云端资源文件条目（由 mixrauth_list_resources 返回） */
typedef struct MixrResourceItem {
  char    name[64];                  /* 资源唯一标识名（下载时传入此字段） */
  char    filename[256];             /* 原始文件名 */
  int64_t size;                      /* 文件大小（字节） */
  char    md5[64];                   /* 文件 32 位小写 MD5 校验值 */
  char    content_type[128];         /* MIME 类型 */
  char    remark[256];               /* 后台备注说明 */
  int64_t updated_at;                /* 最后更新毫秒时间戳 */
} MixrResourceItem;

/* ==================== 回调函数类型定义 ==================== */

/**
 * 文件/内存下载进度回调（在调用下载函数的线程中同步触发）。
 * @param downloaded 已下载字节数
 * @param total      总字节数；服务端未返回 Content-Length 时为 -1
 * @param userdata   调用下载函数时原样透传的自定义指针
 */
typedef void (*MixrProgressCallback)(int64_t downloaded, int64_t total, void* userdata);

/**
 * 后台心跳检测到会话失效时的回调（运行在后台心跳线程中；触发后心跳线程会自动停止）。
 * @param code     失效原因业务码（如 MIXRAUTH_KICKED / MIXRAUTH_CARD_BANNED / MIXRAUTH_FROZEN / MIXRAUTH_CARD_EXPIRED）
 * @param msg      服务端返回的失效原因中文提示
 * @param userdata 调用 mixrauth_start_heartbeat 时传入的自定义指针
 */
typedef void (*MixrInvalidCallback)(int code, const char* msg, void* userdata);

/**
 * 后台每次心跳完成后的回调（运行在后台心跳线程中，包含成功与网络/限流临时波动）。
 * @param code     本次心跳返回码（MIXRAUTH_OK 表示成功，MIXRAUTH_ERR_NETWORK / MIXRAUTH_RATE_LIMIT 表示临时波动等待下次重试）
 * @param msg      本次心跳状态文案
 * @param session  仅当 code == MIXRAUTH_OK 时非 NULL，指向最新会话快照（回调结束后失效，如需保存请自行拷贝）
 * @param userdata 调用 mixrauth_start_heartbeat 时传入的自定义指针
 */
typedef void (*MixrHeartbeatCallback)(int code, const char* msg, const MixrSession* session, void* userdata);

/* ==================== 初始化与状态查询 ==================== */

/**
 * 初始化 SDK 并向服务端拉取当前应用的公共策略（无状态，不依赖登录）。
 * 强制校验 sign_pub 格式与响应 ECDSA P-256 签名；若初始化失败，不会破坏此前已成功的初始化或登录状态。
 * @param server_url 服务端根地址，如 "https://auth.mixrnet.com"
 * @param app_id     应用标识，如 "demo"
 * @param sign_pub   该应用的 ECDSA P-256 Base64 验签公钥（必填，不可为空）
 * @param version    客户端当前版本号，如 "1.0.0"（传 NULL 默认 "1.0.0"）
 * @param hwid       机器码，由开发者自行采集后传入（不可为 NULL 或空串）
 * @param out_info   [可选] 接收应用公共配置（品牌名、状态、心跳间隔、解绑扣时、试用、更新与公告），不需要可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功，非 0 表示失败（详见 mixrauth_last_msg()）
 */
int mixrauth_init(
    const char*  server_url,
    const char*  app_id,
    const char*  sign_pub,
    const char*  version,
    const char*  hwid,
    MixrAppInfo* out_info);

/**
 * 高级初始化（支持备用轮换公钥 sign_pub_backup、二进制指纹上报 send_binary_hash 与自定义超时）。
 * @param cfg      指向已填充的 MixrConfig 结构体（不可为 NULL）
 * @param out_info [可选] 接收应用公共配置，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功，非 0 表示失败
 */
int mixrauth_init_ex(const MixrConfig* cfg, MixrAppInfo* out_info);

/**
 * 清理 SDK 内部所有运行时资源（停止并回收后台心跳线程、关闭复用的 WinHTTP 会话、释放远程变量缓存并重置状态）。
 * 适用于程序退出前或 DLL 卸载前（请勿在 DllMain 加载器锁内或心跳回调线程内部调用）。
 * 清理后如需再次使用，重新调用 mixrauth_init(...) 即可。
 */
void mixrauth_cleanup(void);

/** 获取当前线程最近一次接口调用的返回码（线程独立，互不干扰） */
int mixrauth_last_code(void);

/** 获取当前线程最近一次接口调用的 UTF-8 提示文案（成功或失败均可读，永不返回 NULL） */
const char* mixrauth_last_msg(void);

/** 返回 SDK 是否已完成初始化：1=已初始化，0=未初始化 */
int mixrauth_is_initialized(void);

/** 返回当前是否处于已登录状态：1=已登录，0=未登录或会话已失效 */
int mixrauth_is_logged_in(void);

/**
 * 读取最近一次初始化缓存的应用公共配置（不发起网络请求）。
 * @param out_info 接收结构体指针
 * @return 1=已写入，0=尚未初始化或 out_info 为 NULL
 */
int mixrauth_get_app_info(MixrAppInfo* out_info);

/**
 * 读取当前登录会话快照（不发起网络请求）。
 * @param out_session 接收结构体指针
 * @return 1=已写入，0=尚未登录或 out_session 为 NULL
 */
int mixrauth_get_session(MixrSession* out_session);

/**
 * 读取初始化时传入的机器码并写入 out_buf。
 * @param out_buf  输出缓冲区
 * @param buf_size 缓冲区字节长度
 * @return 直接返回 out_buf 指针，方便嵌入 printf；参数无效返回 ""
 */
const char* mixrauth_hwid(char* out_buf, size_t buf_size);

/* ==================== 认证与会话保活 ==================== */

/**
 * 卡密登录（未激活卡密会自动激活并绑定初始化时传入的机器码，同时拉取远程变量）。
 * @param card_key    卡密字符串
 * @param out_session [可选] 接收登录成功后的会话详情，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功，非 0 表示失败
 */
int mixrauth_login(const char* card_key, MixrSession* out_session);

/**
 * 按当前机器码开启或续用免费试用会话（需后台应用开启免费试用）。
 * @param out_session [可选] 接收试用会话详情，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功，非 0 表示失败
 */
int mixrauth_trial(MixrSession* out_session);

/**
 * 手动向服务端发送一次心跳，刷新在线状态、剩余时长/点数、最新心跳间隔及热更新的远程变量。
 * 若服务端判定会话失效（被踢/封禁/冻结/到期），会自动清除本地登录态。
 * @param out_session [可选] 接收最新会话快照，可传 NULL
 * @return MIXRAUTH_OK (0) 表示正常，非 0 表示失败或会话已失效
 */
int mixrauth_heartbeat(MixrSession* out_session);

/**
 * 停止后台心跳线程并通知服务端注销当前会话，清理本地会话与变量缓存。
 * @return MIXRAUTH_OK (0) 表示服务端注销成功，非 0 表示网络或会话异常（本地状态仍会被清理）
 */
int mixrauth_logout(void);

/**
 * 启动后台定时心跳线程（若已有旧心跳线程会先安全停止）。
 * @param on_invalid   [可选] 会话失效回调（被踢/封禁/冻结/到期时触发）；传 NULL 表示不监听
 * @param interval_sec 心跳间隔（秒）；推荐传 0 表示完全跟随服务端下发的 heartbeat_interval，并在后台修改后下一跳自动热生效
 * @param on_beat      [可选] 每次心跳完成后的通知回调，可传 NULL
 * @param userdata     [可选] 透传给上述两个回调的自定义指针，可传 NULL
 */
void mixrauth_start_heartbeat(
    MixrInvalidCallback   on_invalid,
    int                   interval_sec,
    MixrHeartbeatCallback on_beat,
    void*                 userdata);

/** 立即安全停止并回收后台心跳线程（允许在任意线程调用，包括回调线程内部） */
void mixrauth_stop_heartbeat(void);

/* ==================== 公开查询与自助解绑（无需登录） ==================== */

/**
 * 查询指定卡密的当前状态、绑定情况与下次自助解绑预计扣时（无需先登录）。
 * @param card_key 要查询的卡密
 * @param out_card [可选] 接收卡密详情，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功
 */
int mixrauth_query(const char* card_key, MixrCardInfo* out_card);

/**
 * 对指定卡密执行自助解绑（无需先登录；超过免费次数按应用规则扣除时长并踢出旧设备会话）。
 * 若解绑的正是当前已登录卡密，解绑成功后会自动停止后台心跳并清理本地登录态。
 * @param card_key   要解绑的卡密
 * @param out_unbind [可选] 接收解绑结果（是否免费、实扣小时数、剩余免费次数等），可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功；可通过 mixrauth_last_msg() 直接获取扣时结果文案
 */
int mixrauth_unbind(const char* card_key, MixrUnbindInfo* out_unbind);

/**
 * 单独检查应用最新版本与强更策略（一般已在 mixrauth_init 中返回，运行中需主动刷新时调用）。
 * @param out_update [可选] 接收版本更新信息，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功
 */
int mixrauth_check_update(MixrUpdateInfo* out_update);

/**
 * 单独拉取当前生效的客户端公告列表（一般已在 mixrauth_init 中返回，运行中需主动刷新时调用）。
 * @param out_list  调用方提供的公告数组
 * @param max_count 数组容量（最多写入条数）
 * @param out_count [可选] 返回实际写入的公告条数，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功
 */
int mixrauth_announcements(MixrAnnouncement* out_list, int max_count, int* out_count);

/* ==================== 远程变量 / 扣点 / 云函数 / 云端 KV（需先登录） ==================== */

/** 主动从服务端全量拉取最新远程变量并刷新本地缓存（心跳时也会自动增量更新） */
int mixrauth_refresh_vars(void);

/**
 * 从本地缓存读取指定键名的远程变量值（不发起网络请求）。
 * @param key         变量键名
 * @param out_buf     接收变量值的缓冲区
 * @param buf_size    缓冲区字节长度
 * @param default_val 变量不存在时写入的默认值（可传 NULL 表示 ""）
 * @return 直接返回 out_buf 指针，可直接用于 printf
 */
const char* mixrauth_var(const char* key, char* out_buf, size_t buf_size, const char* default_val);

/** 获取当前已缓存的远程变量总数（用于配合 mixrauth_var_at 遍历） */
int mixrauth_var_count(void);

/**
 * 按下标读取已缓存的远程变量键值（用于遍历全部远程变量）。
 * @param index    下标，范围 [0, mixrauth_var_count() - 1]
 * @param key_buf  [可选] 接收键名，可传 NULL
 * @param key_size key_buf 长度
 * @param val_buf  [可选] 接收键值，可传 NULL
 * @param val_size val_buf 长度
 * @return 1=读取成功，0=下标越界
 */
int mixrauth_var_at(int index, char* key_buf, size_t key_size, char* val_buf, size_t val_size);

/**
 * 对当前登录点卡扣除指定点数（试用会话与纯时长卡不可调用）。
 * @param amount     扣除点数（必须 > 0）
 * @param reason     [可选] 扣点原因说明（记录在后台审计日志中），可传 NULL
 * @param out_points [可选] 返回扣除后的剩余点数，可传 NULL
 * @return MIXRAUTH_OK (0) 表示扣点成功；点数不足返回 MIXRAUTH_POINTS_EXHAUSTED
 */
int mixrauth_consume_points(int64_t amount, const char* reason, int64_t* out_points);

/**
 * 调用服务端部署的 JS 云函数（核心逻辑运行在服务端隔离沙箱中，若收费云函数执行报错会自动退点）。
 * @param func_name   云函数名称（如 "add_fn"）
 * @param params_json [可选] 合法 JSON 对象参数字符串（如 "{\"a\":18,\"b\":24}"）；传 NULL 或空串表示 "{}"
 * @param out_json    [可选] 接收云函数返回值 result 的 JSON 字符串，可传 NULL
 * @param out_size    out_json 缓冲区长度（若返回值超出该长度，将返回 MIXRAUTH_ERR_BUFFER 并清空 out_json）
 * @return MIXRAUTH_OK (0) 表示执行成功；缓冲区不足返回 MIXRAUTH_ERR_BUFFER
 */
int mixrauth_call(const char* func_name, const char* params_json, char* out_json, size_t out_size);

/**
 * 写入当前卡密的云端 KV 配置（可用于跨设备保存用户配置，单卡最多 32 个键）。
 * @param key   数据键名（最多 64 字符）
 * @param value 数据值（最多 16 KB，传 NULL 视为 ""）
 * @return MIXRAUTH_OK (0) 表示保存成功
 */
int mixrauth_card_data_set(const char* key, const char* value);

/**
 * 读取当前卡密的云端 KV 配置（可区分「键不存在」与「值为空字符串 ""」）。
 * @param key        数据键名
 * @param out_val    [可选] 接收数据值的缓冲区（可传 NULL 仅检测存在性；键不存在时写入 ""；长度不足返回 MIXRAUTH_ERR_BUFFER）
 * @param val_size   out_val 缓冲区字节长度
 * @param out_exists [可选] 返回键是否存在：1=存在，0=不存在（不需要可传 NULL）
 * @return MIXRAUTH_OK (0) 表示请求成功；缓冲区不足返回 MIXRAUTH_ERR_BUFFER
 */
int mixrauth_card_data_get(const char* key, char* out_val, size_t val_size, int* out_exists);

/**
 * 删除当前卡密的指定云端 KV 配置（若后台将该键设为锁定，则客户端不可删除）。
 * @param key 数据键名
 * @return MIXRAUTH_OK (0) 表示删除成功
 */
int mixrauth_card_data_del(const char* key);

/* ==================== 资源分发与下载（内置 MD5 校验） ==================== */

/**
 * 获取当前应用允许客户端下载的云端资源文件列表（需先登录）。
 * @param out_list  调用方提供的 MixrResourceItem 数组
 * @param max_count 数组容量
 * @param out_count [可选] 返回实际写入条数，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功
 */
int mixrauth_list_resources(MixrResourceItem* out_list, int max_count, int* out_count);

/**
 * 下载云端资源文件到本地磁盘（自动申请短时令牌并校验 MD5，校验失败自动删除残缺文件）。
 * @param name        资源标识名（MixrResourceItem.name）
 * @param save_path   UTF-8 本地保存路径
 * @param on_progress [可选] 下载进度回调，可传 NULL
 * @param userdata    [可选] 透传给进度回调的自定义指针，可传 NULL
 * @return MIXRAUTH_OK (0) 表示下载且 MD5 校验通过
 */
int mixrauth_download_resource(
    const char*          name,
    const char*          save_path,
    MixrProgressCallback on_progress,
    void*                userdata);

/**
 * 下载云端资源文件直接到内存（不落地磁盘，自动校验 MD5）。
 * @param name        资源标识名（MixrResourceItem.name）
 * @param out_data    [输出] 返回堆分配的内存指针；调用成功后必须用 mixrauth_free(*out_data) 释放
 * @param out_len     [输出] 返回字节长度
 * @param on_progress [可选] 下载进度回调，可传 NULL
 * @param userdata    [可选] 透传给进度回调的自定义指针，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功
 */
int mixrauth_download_resource_mem(
    const char*          name,
    uint8_t**            out_data,
    size_t*              out_len,
    MixrProgressCallback on_progress,
    void*                userdata);

/**
 * 通用 HTTP/HTTPS 文件流式下载（可用于下载版本更新包）。
 * @param url          完整下载地址（http:// 或 https://）
 * @param save_path    UTF-8 本地保存路径
 * @param expected_md5 [可选] 期望的 32 位 MD5（传 NULL/空串则自动读取响应头 X-Content-MD5，均无则跳过校验）
 * @param on_progress  [可选] 进度回调，可传 NULL
 * @param userdata     [可选] 透传指针，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功
 */
int mixrauth_download_file(
    const char*          url,
    const char*          save_path,
    const char*          expected_md5,
    MixrProgressCallback on_progress,
    void*                userdata);

/**
 * 通用 HTTP/HTTPS 流式下载到内存。
 * @param url          完整下载地址
 * @param out_data     [输出] 堆分配内存指针，成功后必须用 mixrauth_free(*out_data) 释放
 * @param out_len      [输出] 字节长度
 * @param expected_md5 [可选] 期望 MD5，可传 NULL
 * @param on_progress  [可选] 进度回调，可传 NULL
 * @param userdata     [可选] 透传指针，可传 NULL
 * @return MIXRAUTH_OK (0) 表示成功
 */
int mixrauth_download_mem(
    const char*          url,
    uint8_t**            out_data,
    size_t*              out_len,
    const char*          expected_md5,
    MixrProgressCallback on_progress,
    void*                userdata);

/** 释放由 mixrauth_download_*_mem 分配的内存缓冲区（允许传 NULL） */
void mixrauth_free(void* ptr);

/* ==================== 风控上报 / 本地格式化 / 摘要与反调试 ==================== */

/**
 * 向服务端上报客户端安全风险事件（需先登录）。
 * @param type     事件级别："warn" 仅记录告警 | "report" 严重风控上报（传 NULL 默认 "warn"）
 * @param reason   简要原因标识，如 "debugger_detected"
 * @param detail   [可选] 补充详情文本，可传 NULL
 * @param ban_card 仅在 type="report" 时有效：1=上报同时自动封禁当前卡密，0=仅记录不封卡
 * @return MIXRAUTH_OK (0) 表示上报成功
 */
int mixrauth_report(const char* type, const char* reason, const char* detail, int ban_card);

/**
 * 将剩余秒数格式化为易读中文时长（纯本地计算，不发起网络请求）。
 * 示例：<0 -> "永久"，0 -> "已到期"，90000 -> "1天 1小时"。
 * @param seconds  剩余秒数（对应 MixrSession.remaining_seconds / MixrCardInfo.remaining_seconds）
 * @param out_buf  输出缓冲区
 * @param buf_size 缓冲区字节长度
 * @return 直接返回 out_buf 指针，方便嵌入 printf
 */
const char* mixrauth_format_duration(int64_t seconds, char* out_buf, size_t buf_size);

/**
 * 将毫秒时间戳按用户本机时区格式化为 "YYYY-MM-DD HH:MM:SS"（<=0 返回 "永久"）。
 * @param ms_timestamp 毫秒时间戳（对应 expire_at / server_time）
 * @param out_buf      输出缓冲区
 * @param buf_size     缓冲区字节长度
 * @return 直接返回 out_buf 指针，方便嵌入 printf
 */
const char* mixrauth_format_time(int64_t ms_timestamp, char* out_buf, size_t buf_size);

/** 计算指定本地文件（UTF-8 路径）的 64 位小写 SHA-256；返回 1 成功，0 失败 */
int mixrauth_file_sha256(const char* path, char out_hex[65]);

/** 计算当前运行可执行文件自身的 64 位小写 SHA-256（可用于后台程序指纹白名单登记）；返回 1 成功，0 失败 */
int mixrauth_self_sha256(char out_hex[65]);

/** 计算指定本地文件（UTF-8 路径）的 32 位小写 MD5；返回 1 成功，0 失败 */
int mixrauth_file_md5(const char* path, char out_hex[33]);

/** 计算指定内存块的 32 位小写 MD5；返回 1 成功，0 失败 */
int mixrauth_bytes_md5(const uint8_t* data, size_t len, char out_hex[33]);

/** 检测当前进程是否正被本地或远程调试器附加：1=发现调试器，0=正常 */
int mixrauth_is_debugger_present(void);

/** 执行基础反调试检查；发现异常时返回静态原因串（如 "debugger_detected"），正常返回 NULL */
const char* mixrauth_guard_check(void);

#ifdef __cplusplus
}
#endif

#endif /* MIXRAUTH_H */

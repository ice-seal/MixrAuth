# MixrAuth 客户端 SDK（C 风格写法，`.cpp` 工程直用）

面向 Windows 桌面程序的零依赖授权客户端 SDK（文件为 `mixrauth.h` / `mixrauth.cpp`，内部完全采用**通俗易懂的纯 C 语言风格函数与结构体**，无类、无模板、无复杂 C++ 语法，C 与 C++ 项目均可直接接入）：

- **零第三方库**：仅依赖 Windows 系统库 `winhttp.lib`、`bcrypt.lib`。
- **纯 C 风格函数式 API**：无需创建类对象，直接按 `mixrauth_xxx(...)` 函数调用，线程安全。
- **机器码完全自主掌控**：SDK 不做任何隐式硬件采集，由开发者按自身业务策略获取 `hwid` 后显式传入 `mixrauth_init(...)`。
- **头文件干净**：`mixrauth.h` 不引入 `<windows.h>`，直接包含无宏污染，且带 `extern "C"` 保护。
- **极简无状态安全协议**：标准 HTTPS/HTTP JSON + 按应用独立 **ECDSA P-256 响应防伪验签**（Windows CNG 原生 `BCryptVerifySignature`）+ 每请求随机 Nonce 防重放。

## 快速开始

1. 复制 `mixrauth.h` 和 `mixrauth.cpp` 到你的项目。
2. 打开 [main.cpp](main.cpp)，修改顶部 5 行配置（地址/应用标识/公钥/卡密可在后台一键复制；`kMyHwid` 替换为你自己采集的机器码）：

```c
static const char* kServerUrl = "https://auth.mixrnet.com";
static const char* kAppId     = "demo";
static const char* kSignPub   = "应用专属 ECDSA P-256 Base64 公钥";
static const char* kCardKey   = "DEMO-XXXX-XXXX-XXXX-XXXX";
static const char* kMyHwid    = "DEV-PC-0001"; /* 替换为你自己采集的机器码 */
```

```c
MixrAppInfo info;
MixrSession sess;

if (mixrauth_init(kServerUrl, kAppId, kSignPub, "1.0.0", kMyHwid, &info) != MIXRAUTH_OK) {
    printf("初始化失败: %s\n", mixrauth_last_msg());
    return 1;
}
if (mixrauth_login(kCardKey, &sess) != MIXRAUTH_OK) {
    printf("登录失败: %s\n", mixrauth_last_msg());
    return 1;
}
mixrauth_start_heartbeat(on_invalid, 0, on_beat, NULL);
```

3. 构建方式：
   - **Visual Studio**：直接打开 `vs/MixrAuth.sln`，按 `F5` 运行 `mixrauth_demo`。
   - **CMake**：
     ```bash
     cmake -S . -B build
     cmake --build build --config Release
     ```

## 常用函数一览

| 能力 | 函数 |
| --- | --- |
| 初始化与释放清理 | `mixrauth_init(url, app_id, sign_pub, "1.0.0", hwid, &info)` / `mixrauth_init_ex(&cfg, &info)` / `mixrauth_cleanup()` |
| 卡密登录 / 免费试用 / 退出 | `mixrauth_login(card, &sess)` / `mixrauth_trial(&sess)` / `mixrauth_logout()` |
| 后台定时心跳（跟随服务端间隔自动热更新） | `mixrauth_start_heartbeat(on_invalid, 0, on_beat, userdata)` / `mixrauth_stop_heartbeat()` |
| 查询卡密 & 解绑扣时预告 | `mixrauth_query(card, &info)`（`info.next_unbind_deduct_hours`） |
| 自助解绑 & 获取实扣小时数 | `mixrauth_unbind(card, &u)`（`u.deduct_hours`、`mixrauth_last_msg()`） |
| 远程变量热读取 | `mixrauth_var("api_url", buf, sizeof(buf), "")` / `mixrauth_var_count()` / `mixrauth_var_at(...)` |
| 服务端云函数调用 | `mixrauth_call("add_fn", "{\"a\":1,\"b\":2}", out_json, sizeof(out_json))` |
| 卡密云端 KV 存取 | `mixrauth_card_data_set(k, v)` / `mixrauth_card_data_get(k, buf, sz, &exists)` / `mixrauth_card_data_del(k)` |
| 资源文件加载到磁盘或内存 | `mixrauth_download_resource(...)` / `mixrauth_download_resource_mem(...)` + `mixrauth_free(ptr)` |
| 反调试检测与风险上报 | `mixrauth_guard_check()` / `mixrauth_report("warn", reason, detail, 0)` |
| 本地时间/剩余时长格式化 | `mixrauth_format_duration(sec, buf, sz)` / `mixrauth_format_time(ms, buf, sz)` |
| 最近一次结果提示与状态码 | `mixrauth_last_msg()` / `mixrauth_last_code()` |
| 密钥无停机轮换 | 通过 `mixrauth_init_ex(&cfg, &info)` 同时设置 `cfg.sign_pub` 与 `cfg.sign_pub_backup` |

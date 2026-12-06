# MixrAuth 客户端 SDK（C 风格写法，`.cpp` 工程直用）

面向 Windows 桌面程序的零依赖授权客户端 SDK（文件为 `mixrauth.h` / `mixrauth.cpp`，内部完全采用**通俗易懂的纯 C 语言风格函数与结构体**，无类、无模板、无复杂 C++ 语法，C 与 C++ 项目均可直接接入）：

- **零第三方库、零敏感静态 IAT**：仅依赖 Windows 系统自带组件（`winhttp.dll` / `bcrypt.dll` 等均在运行时动态解析，编译产物静态 IAT 仅依赖 `KERNEL32.dll`），适配 Visual Studio MSVC。
- **纯 C 风格函数式 API**：无需创建类对象，直接按 `mixrauth_xxx(...)` 函数调用，线程安全。
- **机器码完全自主掌控**：SDK 不做任何隐式硬件采集，由开发者按自身业务策略获取 `hwid` 后显式传入 `mixrauth_init(...)`。
- **头文件干净**：`mixrauth.h` 不引入 `<windows.h>`，直接包含无宏污染，且带 `extern "C"` 保护。
- **极简无状态安全协议**：标准 HTTPS/HTTP JSON + 按应用独立 **ECDSA P-256 响应防伪验签**（内置纯 C SHA-256 与 ECDSA P-256 验签引擎，不依赖外部加密 API）+ 每请求随机 Nonce 防重放。

## 快速开始

1. 复制 `mixrauth.h` 和 `mixrauth.cpp` 到你的项目。
2. 打开 [main.cpp](main.cpp)（完整参考程序 **MixrCalc 简易云端计算器**，打开直入卡密登录、算术核心直连云函数 `add_fn` / `quote`、后台自动加载远程变量与内存资源并启动隐藏防破解守护线程，已覆盖全部 41 个 SDK 接口及独立防破解模块 [guard/README.md](guard/README.md)），修改顶部 3 行服务端配置后直接编译运行：

```c
#define APP_SERVER_URL "https://auth.mixrnet.com"
#define APP_ID         "demo"
#define APP_SIGN_PUB   "应用专属 ECDSA P-256 Base64 公钥"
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

3. 构建方式（Visual Studio）：
   - 直接打开 [vs/MixrAuth.sln](vs/MixrAuth.sln)（内置 3 个 x64 工程：`mixrauth_demo` 完整演示、`mixrguard_standalone` 零 SDK 独立防破解示例、`mixr_seal` 构建后静态封签工具），切换 `Debug|x64` 或 `Release|x64` 后直接生成或按 `F5` 运行（Release 构建后自动通过 `PostBuildEvent` 执行静态封签）。

## 常用函数一览

| 能力 | 函数 |
| --- | --- |
| 初始化与释放清理 | `mixrauth_init(url, app_id, sign_pub, "1.0.0", hwid, &info)`（默认自动上报当前 EXE SHA-256）/ `mixrauth_cleanup()` |
| 卡密登录 / 免费试用 / 退出 | `mixrauth_login(card, &sess)` / `mixrauth_trial(&sess)` / `mixrauth_logout()` |
| 后台定时心跳（跟随服务端间隔热更新，超时断网自动触发失效回调） | `mixrauth_start_heartbeat(on_invalid, 0, on_beat, userdata)` / `mixrauth_stop_heartbeat()` |
| 查询卡密 & 解绑扣时预告 | `mixrauth_query(card, &info)`（`info.next_unbind_deduct_hours`） |
| 自助解绑 & 获取实扣小时数 | `mixrauth_unbind(card, &u)`（`u.deduct_hours`、`mixrauth_last_msg()`） |
| 远程变量热读取 | `mixrauth_var("api_url", buf, sizeof(buf), "")` / `mixrauth_var_count()` / `mixrauth_var_at(...)` |
| 服务端云函数调用 | `mixrauth_call("add_fn", "{\"a\":1,\"b\":2}", out_json, sizeof(out_json))` |
| 卡密云端 KV 存取 | `mixrauth_card_data_set(k, v)` / `mixrauth_card_data_get(k, buf, sz, &exists)` / `mixrauth_card_data_del(k)` |
| 资源文件加载到磁盘或内存（一次性令牌，优先 SHA-256 / 兼容 MD5） | `mixrauth_download_resource(...)` / `mixrauth_download_resource_mem(...)` + `mixrauth_free(ptr)` |
| 风险事件上报（配合独立防破解模块） | `mixrauth_report("warn", reason, detail, 0)` / `mixrauth_report("report", reason, detail, 1)` |
| 程序指纹（SHA-256）自算 | `mixrauth_self_sha256(hex)` / `mixrauth_file_sha256(path, hex)` |
| 本地时间/剩余时长格式化 | `mixrauth_format_duration(sec, buf, sz)` / `mixrauth_format_time(ms, buf, sz)` |
| 最近一次结果提示与状态码 | `mixrauth_last_msg()` / `mixrauth_last_code()` |

## 程序指纹校验（EXE SHA-256 白名单）

客户端**无需额外参数或开关**：调用 `mixrauth_init(...)` 时 SDK 会自动计算当前运行 `.exe` 的 SHA-256，并在 `mixrauth_login` / `mixrauth_trial` 时随请求自动上报 `binary_hash`，是否校验完全由后台控制：

1. 编译发布最终版（加壳/签名后）`.exe` 后，计算其 64 位小写 SHA-256：
   - PowerShell：`(Get-FileHash .\YourApp.exe -Algorithm SHA256).Hash.ToLower()`
   - CMD：`certutil -hashfile YourApp.exe SHA256`
   - 或在调试版中调用 `mixrauth_self_sha256(hex)` 直接打印
2. 将算出的 64 位指纹粘贴到后台 **「安全风控 → 程序 EXE SHA-256 白名单」** 登记。
3. 在后台 **「应用管理 → 配置」** 中将「程序指纹校验模式」切换为 **仅记录 (`log`)** 或 **强制拦截 (`enforce`)** 即可生效（客户端未命中白名单时 `mixrauth_login` 返回 `MIXRAUTH_INTEGRITY_FAILED` / `1027`）。

# MixrAuth C++17 SDK

面向 Windows 桌面程序的零依赖授权客户端 SDK（by **MixrNet**）：

- **零第三方库**：仅依赖 Windows 系统库 `winhttp.lib`、`bcrypt.lib`、`advapi32.lib`。
- **头文件干净**：`mixrauth.h` 不引入 `<windows.h>`，直接包含无宏污染。
- **极简无状态安全协议**：标准 HTTPS/HTTP JSON + 按应用独立 **ECDSA P-256 响应防伪验签**（Windows CNG 原生 `BCryptVerifySignature`）+ 每请求随机 Nonce 防重放。
- **开箱可跑**：安装服务端后自动预置 `demo` 演示应用、卡密、云函数和示例资源，修改 [main.cpp](main.cpp) 顶部 4 行常量即可运行全流程。

## 快速开始

1. 复制 `mixrauth.h` 和 `mixrauth.cpp` 到你的项目。
2. 打开 `main.cpp`，修改顶部 4 行常量（可在后台「应用管理」或安装完成页一键复制）：

```cpp
static const char* kServerUrl = "https://auth.mixrnet.com";
static const char* kAppId     = "demo";
static const char* kSignPub   = "应用专属 ECDSA P-256 Base64 公钥";
static const char* kCardKey   = "DEMO-XXXX-XXXX-XXXX-XXXX";
```

```cpp
// 纯函数式调用，无需管理客户端对象生命周期（第 5 参数 hwid 可省略，省略时在 init 内自动采集本机指纹）
auto init = mixrauth::init(kServerUrl, kAppId, kSignPub, "1.0.0");
auto lg   = mixrauth::login(kCardKey);
mixrauth::startHeartbeat([](int code, const std::string& msg) { /* 会话失效处理 */ });
```

3. 构建方式：
   - **Visual Studio**：直接打开 `vs/MixrAuth.sln`，按 `F5` 运行 `mixrauth_demo`。
   - **CMake**：
     ```bash
     cmake -S . -B build
     cmake --build build --config Release
     ```

## 常用能力一览

| 能力 | 方法 |
| --- | --- |
| 初始化拉取应用公共配置 | `mixrauth::init(serverUrl, appId, signPub, "1.0.0", hwid)`（`hwid` 可省略自动采集，也支持 `mixrauth::init(cfg)`） |
| 卡密登录 / 免费试用 | `mixrauth::login(cardKey)` / `mixrauth::trial()` |
| 后台自动心跳 & 踢下线/每跳回调 | `mixrauth::startHeartbeat(onInvalid, 0, onBeat)` |
| 查询卡密 & 预估下次解绑扣时 | `auto q = mixrauth::query(cardKey); q.data.nextUnbindDeductHours();` |
| 自助解绑 & 获取实扣小时数 | `auto u = mixrauth::unbind(cardKey); u.data.deduct_hours;` |
| 远程变量热读取 | `mixrauth::var("api_url")`（心跳自动热更新） |
| 服务端云函数调用 | `mixrauth::call("add_fn", params)` |
| 卡密云端 KV 存取 | `mixrauth::setCardData(k, v)` / `mixrauth::getCardData()` |
| 资源文件加载到磁盘或内存 | `mixrauth::downloadResource(...)` / `mixrauth::downloadResourceToMemory(...)` |
| 反调试检测与风险上报 | `mixrauth::guard::checkAll()` / `mixrauth::report("warn", ...)` |
| 本地时间/剩余时长格式化 | `lg.data.remainingText()` / `lg.data.expireText()` / `mixrauth::formatDuration(sec)` |
| 密钥无停机轮换 | 通过 `mixrauth::init(cfg)` 同时配置 `cfg.sign_pub` 与 `cfg.sign_pub_backup` |

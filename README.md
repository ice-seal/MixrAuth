# MixrAuth

**MixrNet** 旗下极简、高性能、自托管的软件授权与云端验证平台（Node.js 22+ / SQLite / Vue 3 / Windows C++17 SDK）。

- 品牌官网：`mixrnet.com` · 推荐部署子域名：`auth.mixrnet.com`
- 代码仓库：`https://github.com/ice-seal/MixrAuth`

## 核心特性

- **单一真相源（单 SQLite 文件）**：全部应用、卡密、代理、系统设置、JWT 密钥、**每个应用独立的 ECDSA P-256 签名密钥**与持久化客户端会话均保存在 `data/mixrauth.db` 中；配置修改实时生效、零重启、进程重启不掉线，支持后台一键在线热备 `.db` 快照。
- **极简无状态防伪协议 (`/api/v1/*`)**：
  - 标准 HTTPS/HTTP JSON，请求带 `X-App-Id` + `X-Nonce`（服务端维护 5 分钟防重放窗口）；
  - 服务端使用该应用专属 ECDSA P-256 私钥对 `MIXRAUTH-V1|<app_id>|<endpoint>|<nonce>|<raw_body>` 签名并通过 `X-Sig` 返回；
  - 零自定义加密握手，任何语言（C++ / Python / C# / Go / Rust）均可用标准库 30 行完成防篡改验签；
  - 支持每个应用独立一键重置 ECDSA P-256 签名密钥。
- **完整授权与防破解能力**：
  - 多应用、时长卡 / 永久卡 / 点卡、多设备绑定、自助解绑（支持周期免费解绑与超时扣时预告/实扣）、单机卡种周期限用、按设备免费试用、版本强更、IP/HWID 黑白名单；
  - 远程变量（定时生效、试用可见性、心跳自动热更新）、服务端 JS 云函数（`worker_threads` + 硬化 `node:vm` 双层隔离，支持扣点/日限/失败退点）、程序 SHA-256 指纹白名单、客户端风控上报；
  - 统一风控处置闭环与独立日志中心（操作审计 / 客户端日志 / 风控事件三合一筛选、白名单联动回退与批量清理）；
  - 统一公告中心（管理客户端应用公告与代理端平台公告，代理端内置顶栏未读铃铛与强弹窗提醒）；
  - 多级代理分销体系（统一 RBAC 控制台 `/login` + `/console/api/*`、树形下级管理、防价格倒挂校验、1:1 余额划转、完整账本流水）；
  - 资源文件分发（内容寻址落盘、5 分钟一次性短时下载令牌、试用下载隔离 `trial_visible`、优先 SHA-256 / 兼容 MD5 磁盘与内存直读校验）。
- **零依赖 Windows C++17 SDK 与独立防破解模块 (`sdk/cpp/`)**：
  - 授权 SDK (`mixrauth.h/.cpp`) 采用纯 C 风格函数式写法，无第三方依赖、运行时动态解析系统 API（静态 IAT 仅 `KERNEL32.dll`），头文件不引入 `<windows.h>`，机器码完全由开发者自主传入；
  - 配套 100% 独立双向解耦的 Header-Only 防破解模块 **`MixrGuard`** (`sdk/cpp/guard/` + 构建后 PE 静态封签工具 `tools/mixr_seal.cpp`)，任意 Windows C++17 软件不到 10 行一键宏即可开箱接入白盒 `.text` 哈希直解字符串、无分支多态门控、入口防 `return 1` 与零误报防环回劫持；
  - 内置开箱即用的 Visual Studio 解决方案 `sdk/cpp/vs/MixrAuth.sln`（含 `mixrauth_demo`、`mixrguard_standalone`、`mixr_seal` 三个工程）。
- **统一 RBAC 控制台 (`web/`)**：Vue 3 + TypeScript + Naive UI（宋韵影青 / 月映影青双主题）+ ECharts + Lucide 图标，按细粒度权限矩阵统一承载超级管理员、管理员、只读观察者与多级代理商视图，内置 2 步安装向导（默认预置演示应用 `demo` 与测试卡密/云函数/资源，装完即测）。

## 快速启动（本地开发）

需要 **Node.js >= 22.13**（内置 `node:sqlite`，零原生 C++ 编译依赖）：

```bash
# 1. 启动后端（监听 http://127.0.0.1:8080）
cd server && npm install && npm run dev

# 2. 启动前端（另开终端，监听 http://127.0.0.1:5173）
cd web && npm install && npm run dev
```

浏览器访问 `/install` 创建超级管理员即可开始使用。

## Docker 一键部署

```bash
git clone https://github.com/ice-seal/MixrAuth.git
cd MixrAuth
docker compose up -d --build
```

更多部署方式（Linux systemd、Caddy/Nginx 自动 HTTPS、升级脚本）见 [docs/DEPLOY.md](docs/DEPLOY.md)。

## 目录结构

```text
├── server/          # Fastify + TypeScript + node:sqlite 服务端
├── web/             # Vue 3 + Naive UI（宋韵影青主题）统一 RBAC 控制台
├── sdk/cpp/         # Windows C++17 零依赖 SDK、独立即插即用防破解模块 (guard/)、静态封签工具与 VS 解决方案
├── deploy/          # Linux (install.sh/systemd/Caddy/Nginx) 与 Windows (install.ps1/计划任务) 部署脚本
├── scripts/         # 发布打包 (package.mjs) 与 SSH 一键升级 (deploy.mjs)
└── docs/            # 协议规范 (PROTOCOL.md)、部署指南 (DEPLOY.md) 与防破解接入指南
```

## 测试与验证

```bash
# 服务端单元测试 + 全链路集成测试 + Windows C++ SDK 真实 Socket 互操作测试
cd server && npm run typecheck && npm test

# 前端类型检查与生产构建
cd web && npm run type-check && npm run build
```

## 文档

- [客户端无状态签名协议规范（含 C++ / Python / C# 验签示例）](docs/PROTOCOL.md)
- [生产部署与升级指南](docs/DEPLOY.md)
- [Windows C++17 SDK 说明](sdk/cpp/README.md)
- [MixrGuard 独立防破解模块 10 行接入指南](sdk/cpp/guard/README.md)
- [客户端防破解接入指南](docs/防破解接入指南.md)

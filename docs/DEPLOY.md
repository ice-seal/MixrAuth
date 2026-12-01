# MixrAuth 部署与运维指南

MixrAuth（by **MixrNet**）仅需 **Node.js 22.13+**（内置 `node:sqlite`，无任何 C++ 原生扩展），所有业务数据、系统设置、每应用签名密钥与在线会话均统一保存在单文件 SQLite 数据库 `server/data/mixrauth.db` 中。

---

## 方式一：Docker Compose（推荐）

```bash
git clone https://github.com/ice-seal/MixrAuth.git
cd MixrAuth
docker compose up -d --build
```

启动后直接用浏览器访问 `http://<服务器IP>:8080/install` 创建超级管理员即可。

---

## 方式二：Linux + systemd + Caddy（自动 HTTPS）

1. 构建产物（本机或服务器均可）：
   ```bash
   cd server && npm ci && npm run build
   cd ../web && npm ci && npm run build
   ```
2. 放置到 `/opt/mixrauth`（包含 `server/dist`、`server/node_modules`、`server/package.json`、`web/dist`），创建只读程序权限和可写数据目录 `/opt/mixrauth/server/data`（属主 `mixrauth:mixrauth`，权限 `0700`）。
3. 复制 `deploy/mixrauth.service` 到 `/etc/systemd/system/mixrauth.service` 并启动：
   ```bash
   systemctl daemon-reload
   systemctl enable --now mixrauth
   ```
4. 配置 Caddy 自动 HTTPS（`/etc/caddy/Caddyfile`）：
   ```caddyfile
   auth.mixrnet.com {
       reverse_proxy 127.0.0.1:8080
   }
   ```
   **关于反向代理与真实客户端 IP (`TRUST_PROXY`)**：
   - 为防止直连场景伪造 `X-Forwarded-For` / `CF-Connecting-IP` 绕过 IP 黑名单与限流，MixrAuth **默认仅信任本机回环 (`127.0.0.1` / `::1`)**；
   - 本机部署 Caddy / Nginx 反代至 `127.0.0.1:8080` 时无需额外配置，直接生效；
   - 若通过 **Cloudflare** 回源或反代位于 **Docker 网桥 / 内网独立网关**，请显式配置环境变量：
     - Cloudflare：`TRUST_PROXY=cloudflare`（同时信任回环与 Cloudflare 官方回源 CIDR）
     - Docker 网桥 / 内网反代：`TRUST_PROXY=loopback,172.16.0.0/12`（按实际反代网关网段填写）

---

## 方式三：离线发布包与 Linux / Windows 一键安装

先在构建机生成自包含发布包（Linux 与 Windows 通用）：

```bash
node scripts/package.mjs --base-url https://你的发布地址/mixrauth
```

将 `release/` 下的产物（`mixrauth-latest.tar.gz`、`.sha256`、`install.sh`、`install.ps1`）上传至静态地址或直接本地分发：

- **Linux（root）**：`curl -fsSL <base-url>/install.sh | bash`（或本地离线 `bash install.sh --package ./mixrauth-latest.tar.gz`）
- **Windows（管理员 PowerShell）**：`powershell -ExecutionPolicy Bypass -File .\install.ps1 -Package .\mixrauth-latest.tar.gz`（支持 `-Dir`、`-Port`、`-Uninstall`，服务管理命令为 `<安装目录>\mixrauth.cmd status|restart|stop|start|log`）

---

## 方式四：从开发机一键 SSH 升级线上 Linux 服务器

```bash
node scripts/deploy.mjs root@你的服务器 --build
```

脚本会自动在本机构建 `server/` 和 `web/`，通过单条 SSH 管道上传并由远端 `deploy/remote-upgrade.sh` 完成备份、替换文件、重启与 `/healthz` 健康检查。

---

## 数据备份与迁移

- **在线热备**：登录后台「系统设置」点击 **下载 `.db` 快照**（底层使用 SQLite `VACUUM INTO` 无锁流式热备，单文件包含全部应用、各应用独立签名私钥、卡密、代理和配置）。
- **整站迁移**：只需将备份的 `.db` 放回新服务器 `server/data/mixrauth.db`；若使用了「云端配置 → 资源文件」，请一并迁移 `server/data/blobs/` 目录，启动进程即可无缝恢复且已登录会话不掉线。

---

## 启动参数一览

| 环境变量 | 默认值 | 说明 |
| --- | --- | --- |
| `HOST` | `0.0.0.0` | 监听地址 |
| `PORT` | `8080` | 监听端口 |
| `DATA_DIR` | `./data` | SQLite 数据库、资源实体 (`blobs/`) 与日志目录 |
| `WEB_DIST` | `../web/dist` | 前端静态构建目录路径 |
| `TRUST_PROXY` | `loopback` | 信任的反代来源：`loopback` / `cloudflare` / `false` / `true` 或逗号分隔 CIDR 列表 |
| `MAX_AGENT_LEVEL` | `3` | 允许的最大代理层级（1~10） |
| `RATE_LIMIT_MAX` | `120` | 单 IP 每分钟最大客户端接口请求数 |
| `MAX_UPLOAD_MB` | `25` | 云端静态资源单文件上传上限（MB） |
| `SESSION_TTL_MULTIPLIER` | `3.5` | 心跳超时倍率（会话宽限期 = `heartbeat_interval × 倍率`） |
| `LOG_LEVEL` | `info` | Fastify 日志级别（`fatal`/`error`/`warn`/`info`/`debug`） |
| `ADMIN_USER` / `ADMIN_PASS` | *(留空)* | 仅无人值守 / CI 自动化初始化使用；留空则走网页 2 步安装向导 |

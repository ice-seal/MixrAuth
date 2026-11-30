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
   无需在后台配置任何 `TRUST_PROXY` 或 CIDR：MixrAuth 默认内置信任本机回环与 Cloudflare 官方回源网段，直连 / 本机反代 / Cloudflare 均自动识别真实客户端 IP。

---

## 方式三：从开发机一键 SSH 升级线上服务器

```bash
node scripts/deploy.mjs root@你的服务器 --build
```

脚本会自动在本机构建 `server/` 和 `web/`，通过单条 SSH 管道上传并由远端 `deploy/remote-upgrade.sh` 完成备份、替换文件、重启与 `/healthz` 健康检查。

---

## 数据备份与迁移

- **在线热备**：登录后台「系统设置」点击 **一键下载 `.db` 快照**（底层使用 SQLite `VACUUM INTO` 无锁热备，单文件包含全部应用、各应用独立签名私钥、卡密、代理和配置）。
- **整站迁移**：只需将备份的 `.db` 放回新服务器 `server/data/mixrauth.db`（以及如有资源文件则拷贝 `server/data/blobs/`），启动进程即可无缝恢复，甚至已登录客户端会话都不会掉线。

---

## 启动参数一览（仅极简引导项）

| 环境变量 | 默认值 | 说明 |
| --- | --- | --- |
| `HOST` | `0.0.0.0` | 监听地址 |
| `PORT` | `8080` | 监听端口 |
| `DATA_DIR` | `./data` | 数据库与资源文件目录 |
| `ADMIN_PASS` | *(留空)* | 仅无人值守/CI 自动化初始化使用；留空则走网页 2 步安装向导 |

# MixrAuth 客户端协议规范 (`/api/v1/*`)

MixrAuth 采用 **无状态 HTTPS/HTTP JSON + 按应用独立 ECDSA P-256 响应防伪签名 + 每请求随机 Nonce 防重放** 架构：

- 传输保密交给标准 **HTTPS (TLS 1.2/1.3)**；
- 响应防伪（防本地假服务器 / hosts 劫持 / 内存改包）交给 **应用专属 ECDSA P-256 签名**；
- 零握手状态、零自定义对称加密、客户端无需任何第三方密码学库即可接入。

---

## 1. 请求与响应约定

### 请求头（所有 `POST /api/v1/*` 必填）

| 请求头 | 说明 |
| --- | --- |
| `Content-Type` | `application/json` |
| `X-App-Id` | 应用标识（如 `demo`） |
| `X-Nonce` | 客户端每次请求随机生成的 8~64 位防重放字符串（`[A-Za-z0-9_-]`）；服务端按 `(app_id, nonce)` 维护 5 分钟防重放窗口，重复提交同一 Nonce 将返回 `1012` |
| `Authorization` | 需要登录态的接口携带 `Bearer <token>` |

### 响应格式

所有携带有效 `X-App-Id` 的 `POST /api/v1/*` 请求均返回 HTTP `200` 与如下 JSON 结构（即使发生业务错误也会签名返回，防止攻击者伪造或屏蔽业务状态）：

```json
{
  "code": 0,
  "msg": "ok",
  "ts": 1735689600000,
  "nonce": "客户端本次发送的 X-Nonce",
  "data": {}
}
```

### 响应防伪签名校验（核心）

服务端会在响应头附带：

```text
X-Sig: <Base64(64 字节 IEEE P1363 原始签名 r||s)>
```

签名的待验证明文为 UTF-8 字符串：

```text
MIXRAUTH-V1|<app_id>|<endpoint>|<nonce>|<raw_response_body>
```

其中：
- `<app_id>`：本次请求的 `X-App-Id`；
- `<endpoint>`：请求路径，例如 `/api/v1/login`；
- `<nonce>`：本次请求发送的 `X-Nonce`（同时校验响应 JSON 里的 `nonce === sent_nonce`）；
- `<raw_response_body>`：HTTP 响应体原始字节串（不要重新序列化 JSON！）；
- 公钥格式：后台展示的 `sign_pub` 为 **65 字节非压缩 P-256 点 (`0x04 || X(32) || Y(32)`) 的 Base64**（固定 88 字符）。

---

## 2. 接口清单

| 路径 | 需 Token | 请求体 | 说明 |
| --- | :---: | --- | --- |
| `POST /api/v1/init` | 否 | `{ version?, hwid? }` | 按 `X-App-Id` 无状态初始化，一次返回品牌名、应用状态/维护提示、心跳间隔、最大解绑次数、解绑扣时、试用策略、版本更新与有效公告 |
| `POST /api/v1/login` | 否 | `{ card_key, hwid, version?, binary_hash? }` | 卡密登录/激活，返回 `token`、卡密信息、变量、公告与更新信息 |
| `POST /api/v1/trial` | 否 | `{ hwid, version?, binary_hash? }` | 按设备开启/续用免费试用 |
| `POST /api/v1/heartbeat` | 是 | `{ vars_version? }` | 会话保活，实时下发最新 `heartbeat_interval`；若 `vars_version` 落后自动附带最新 `vars` |
| `POST /api/v1/logout` | 是 | `{}` | 注销当前持久化会话 |
| `POST /api/v1/query` | 否 | `{ card_key, hwid? }` | 查卡，含 `free_unbinds_left` 与 `unbind_deduct_hours`（解绑扣时预告） |
| `POST /api/v1/unbind` | 否 | `{ card_key, hwid }` | 自助解绑，返回 `free_unbind` 与 `deduct_hours`（本次实扣小时数） |
| `POST /api/v1/check-update` | 否 | `{ version? }` | 检查最新版本与强更策略 |
| `POST /api/v1/announcements` | 否 | `{}` | 获取当前生效的客户端公告列表 |
| `POST /api/v1/vars` | 是 | `{}` | 主动拉取全部远程变量 |
| `POST /api/v1/consume-points` | 是 | `{ amount, reason? }` | 点卡扣点，返回剩余点数 |
| `POST /api/v1/call` | 是 | `{ name, params? }` | 调用服务端 JS 云函数（失败自动退还点数） |
| `POST /api/v1/card-data` | 是 | `{ op: "get"\|"set"\|"del", key?, value? }` | 卡密云端 KV 读写 |
| `POST /api/v1/resources` | 是 | `{}` | 列出当前应用开放的资源文件（试用会话仅返回开启「试用可下」`trial_visible` 的资源，含 `sha256` 与 `md5`） |
| `POST /api/v1/resource-token` | 是 | `{ name }` | 申请 5 分钟**一次性**短时资源下载令牌，返回 `download_url`、`sha256`、`md5`、`size` |
| `POST /api/v1/report` | 是 | `{ type: "warn"\|"report", reason, detail?, ban_card? }` | 上报反调试/篡改风控事件 |
| `GET /api/v1/resource/:token` | 令牌 | — | 消费一次性令牌流式下载资源文件（响应头带 `X-Content-SHA256` 与 `X-Content-MD5`） |

---

## 3. 常见业务码

| 码值 | 含义 | 码值 | 含义 |
| ---: | --- | ---: | --- |
| `0` | 成功 | `1011` | 达到解绑上限 |
| `1001` | 卡密不存在 | `1012` | 请求参数非法或 Nonce 重复 |
| `1002` | 卡密已封禁 | `1014` | 尚未登录或缺少授权令牌 |
| `1003` | 卡密已到期 | `1016` | 请求过于频繁 |
| `1004` | 设备绑定不匹配 | `1017` | 卡密未激活 |
| `1006` / `1007` | 应用停用 / 维护中 | `1018` | 命中黑白名单限制 |
| `1008` | 版本过低需更新 | `1019` / `1020` | 未开启试用 / 试用已结束 |
| `1009` / `1010` | 会话失效 / 被踢下线 | `1022` | 达到绑定设备数上限 |
| `1023` | 卡密或应用已冻结 | `1024` / `1025` / `1028` | 云函数不存在 / 异常 / 日限 |
| `1026` | 资源不存在或无权下载 | `1027` | 程序 SHA-256 指纹未通过 |
| `1029` | 点数不足 | `1030` | 单设备达该卡种周期使用上限 |

---

## 4. 跨语言极简验签示例

### Python (`cryptography`)

```python
import base64
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec, utils

def verify_signature(pub_b64: str, app_id: str, endpoint: str, nonce: str, raw_body: bytes, sig_b64: str) -> bool:
    pub = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), base64.b64decode(pub_b64))
    sig_raw = base64.b64decode(sig_b64)  # 64 bytes r||s
    der_sig = utils.encode_dss_signature(int.from_bytes(sig_raw[:32], "big"), int.from_bytes(sig_raw[32:], "big"))
    payload = f"MIXRAUTH-V1|{app_id}|{endpoint}|{nonce}|".encode("utf-8") + raw_body
    try:
        pub.verify(der_sig, payload, ec.ECDSA(hashes.SHA256()))
        return True
    except Exception:
        return False
```

### C# (.NET 6+)

```csharp
using System.Security.Cryptography;
using System.Text;

static bool VerifySignature(string pubB64, string appId, string endpoint, string nonce, byte[] rawBody, string sigB64)
{
    var pub65 = Convert.FromBase64String(pubB64); // 0x04 || X(32) || Y(32)
    var parameters = new ECParameters {
        Curve = ECCurve.NamedCurves.nistP256,
        Q = new ECPoint { X = pub65[1..33], Y = pub65[33..65] }
    };
    using var ecdsa = ECDsa.Create(parameters);
    var prefix = Encoding.UTF8.GetBytes($"MIXRAUTH-V1|{appId}|{endpoint}|{nonce}|");
    var payload = prefix.Concat(rawBody).ToArray();
    return ecdsa.VerifyData(payload, Convert.FromBase64String(sigB64), HashAlgorithmName.SHA256, DSASignatureFormat.IeeeP1363FixedFieldConcatenation);
}
```

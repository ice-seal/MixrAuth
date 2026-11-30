import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { after, describe, it } from 'node:test';

// 隔离到临时目录，避免污染仓库 data/
const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'mixrauth-crypto-'));
process.env.DATA_DIR = tmpDir;

const { db } = await import('../../src/db/index.js');
const { migrate } = await import('../../src/db/schema.js');
migrate();

after(() => {
  try {
    db.close();
  } catch {
    /* ignore */
  }
  fs.rmSync(tmpDir, { recursive: true, force: true });
});

const {
  dropProtoKeys,
  generateAppSignKeyPair,
  hashPassword,
  randomCardKey,
  signJwt,
  signResponse,
  verifyJwt,
  verifyPassword,
  verifyResponse,
} = await import('../../src/crypto/index.js');

describe('crypto 按应用 ECDSA P-256 签名与基础原语', () => {
  it('生成的 P-256 公钥为 65 字节非压缩点且签名长度为 64 字节 IEEE P1363', () => {
    const pair = generateAppSignKeyPair();
    const rawPub = Buffer.from(pair.sign_pub, 'base64');
    assert.equal(rawPub.length, 65);
    assert.equal(rawPub[0], 0x04);

    const body = JSON.stringify({ code: 0, msg: 'ok', ts: 123, nonce: 'abc12345', data: { ok: true } });
    const sigB64 = signResponse(pair.sign_priv, 'demo', '/api/v1/login', 'abc12345', body);
    assert.equal(Buffer.from(sigB64, 'base64').length, 64);
    assert.equal(verifyResponse(pair.sign_pub, 'demo', '/api/v1/login', 'abc12345', body, sigB64), true);

    // 篡改响应体、appId、endpoint、nonce 或换另一应用公钥均必须验签失败
    assert.equal(verifyResponse(pair.sign_pub, 'demo', '/api/v1/login', 'abc12345', body + ' ', sigB64), false);
    assert.equal(verifyResponse(pair.sign_pub, 'other-app', '/api/v1/login', 'abc12345', body, sigB64), false);
    assert.equal(verifyResponse(pair.sign_pub, 'demo', '/api/v1/heartbeat', 'abc12345', body, sigB64), false);
    assert.equal(verifyResponse(pair.sign_pub, 'demo', '/api/v1/login', 'other-nonce', body, sigB64), false);
    const otherPair = generateAppSignKeyPair();
    assert.equal(verifyResponse(otherPair.sign_pub, 'demo', '/api/v1/login', 'abc12345', body, sigB64), false);
  });

  it('密码哈希与 JWT 签发校验', () => {
    const h = hashPassword('Str0ngPass!');
    assert.equal(verifyPassword('Str0ngPass!', h), true);
    assert.equal(verifyPassword('wrong', h), false);

    const jwt = signJwt({ kind: 'admin', uid: 7, username: 'root', role: 'super_admin' });
    const parsed = verifyJwt(jwt);
    assert.equal(parsed?.uid, 7);
    assert.equal(parsed?.role, 'super_admin');
    assert.equal(verifyJwt(jwt + 'x'), null);
  });

  it('randomCardKey 与原型污染过滤', () => {
    const k = randomCardKey('demo');
    assert.match(k, /^DEMO-[A-Z0-9]{4}-[A-Z0-9]{4}-[A-Z0-9]{4}-[A-Z0-9]{4}$/);
    const obj = JSON.parse('{"a":1,"__proto__":{"polluted":true}}', dropProtoKeys);
    assert.equal(({} as Record<string, unknown>).polluted, undefined);
    assert.equal(obj.a, 1);
  });
});

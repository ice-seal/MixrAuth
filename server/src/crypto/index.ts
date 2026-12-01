/**
 * 密码学与令牌原语（MixrAuth，纯 Node.js 原生 node:crypto，零第三方依赖）：
 *   - 密码哈希：scrypt + timingSafeEqual
 *   - 客户端响应防伪：按应用独立 ECDSA P-256 密钥对（65 字节非压缩公钥 + 64 字节 IEEE P1363 原始签名，Windows CNG 原生兼容）
 *   - 后台会话：HS256 JWT（密钥自动存在 SQLite settings 表中）
 */
import crypto from 'node:crypto';
import { getJwtSecret } from '../db/settings.js';
import type { AdminRole } from '../db/types.js';

// ---------- 密码哈希 ----------

export function hashPassword(password: string): string {
  const salt = crypto.randomBytes(16);
  const hash = crypto.scryptSync(password, salt, 32);
  return `scrypt$${salt.toString('hex')}$${hash.toString('hex')}`;
}

export function hashPasswordAsync(password: string): Promise<string> {
  return new Promise((resolve, reject) => {
    const salt = crypto.randomBytes(16);
    crypto.scrypt(password, salt, 32, (err, hash) => {
      if (err) reject(err);
      else resolve(`scrypt$${salt.toString('hex')}$${hash.toString('hex')}`);
    });
  });
}

export function verifyPassword(password: string, stored: string): boolean {
  const [algo, saltHex, hashHex] = stored.split('$');
  if (algo !== 'scrypt' || !saltHex || !hashHex) return false;
  const hash = crypto.scryptSync(password, Buffer.from(saltHex, 'hex'), 32);
  const expected = Buffer.from(hashHex, 'hex');
  return hash.length === expected.length && crypto.timingSafeEqual(hash, expected);
}

export function verifyPasswordAsync(password: string, stored: string): Promise<boolean> {
  const [algo, saltHex, hashHex] = stored.split('$');
  if (algo !== 'scrypt' || !saltHex || !hashHex) return Promise.resolve(false);
  return new Promise((resolve) => {
    crypto.scrypt(password, Buffer.from(saltHex, 'hex'), 32, (err, hash) => {
      if (err) return resolve(false);
      const expected = Buffer.from(hashHex, 'hex');
      resolve(hash.length === expected.length && crypto.timingSafeEqual(hash, expected));
    });
  });
}

export const DUMMY_PASS_HASH = hashPassword('mixrauth-dummy-constant-time');

// ---------- 摘要与随机 ----------

export const sha256Hex = (s: string | Buffer): string => crypto.createHash('sha256').update(s).digest('hex');
export const md5Hex = (s: string | Buffer): string => crypto.createHash('md5').update(s).digest('hex');
export const randomToken = (bytes = 32): string => crypto.randomBytes(bytes).toString('hex');

const CARD_ALPHABET = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789'; // 32 字符，去掉易混淆 0/O/1/I
export function randomCardKey(prefix = ''): string {
  const bytes = crypto.randomBytes(16);
  let body = '';
  for (let i = 0; i < 16; i++) body += CARD_ALPHABET[bytes[i]! % 32];
  const formatted = `${body.slice(0, 4)}-${body.slice(4, 8)}-${body.slice(8, 12)}-${body.slice(12, 16)}`;
  const p = prefix.trim().toUpperCase().replace(/[^A-Z0-9]/g, '');
  return p ? `${p}-${formatted}` : formatted;
}

/** JSON.parse reviver：丢弃原型污染危险键 */
export function dropProtoKeys(key: string, value: unknown): unknown {
  if (key === '__proto__' || key === 'constructor' || key === 'prototype') return undefined;
  return value;
}

// ---------- 按应用独立 ECDSA P-256 签名（无状态响应防伪协议） ----------

// P-256 SPKI DER 固定头部（26 字节）+ 65 字节非压缩点 0x04 || X(32) || Y(32)
const P256_SPKI_PREFIX = Buffer.from('3059301306072a8648ce3d020106082a8648ce3d030107034200', 'hex');

export function generateAppSignKeyPair(): { sign_pub: string; sign_priv: string } {
  const { publicKey, privateKey } = crypto.generateKeyPairSync('ec', { namedCurve: 'P-256' });
  const spki = publicKey.export({ type: 'spki', format: 'der' }) as Buffer;
  const raw65 = spki.subarray(P256_SPKI_PREFIX.length);
  if (raw65.length !== 65 || raw65[0] !== 0x04) {
    throw new Error('生成 P-256 公钥格式异常');
  }
  const privPem = privateKey.export({ type: 'pkcs8', format: 'pem' }) as string;
  return { sign_pub: raw65.toString('base64'), sign_priv: privPem };
}

export function buildSignPayload(appId: string, endpoint: string, nonce: string, rawBody: string): Buffer {
  return Buffer.from(`MIXRAUTH-V1|${appId}|${endpoint}|${nonce}|${rawBody}`, 'utf8');
}

const privKeyCache = new Map<string, crypto.KeyObject>();
function getPrivKeyObj(pem: string): crypto.KeyObject {
  let obj = privKeyCache.get(pem);
  if (!obj) {
    if (privKeyCache.size > 256) privKeyCache.clear();
    obj = crypto.createPrivateKey(pem);
    privKeyCache.set(pem, obj);
  }
  return obj;
}

/** 对响应原文进行 ECDSA P-256 + SHA-256 签名，返回 64 字节 IEEE P1363 (r||s) 的 Base64 */
export function signResponse(privPem: string, appId: string, endpoint: string, nonce: string, rawBody: string): string {
  const payload = buildSignPayload(appId, endpoint, nonce, rawBody);
  const sig = crypto.sign('sha256', payload, {
    key: getPrivKeyObj(privPem),
    dsaEncoding: 'ieee-p1363',
  });
  return sig.toString('base64');
}

/** 用应用的 88 字符 Base64 公钥验证响应签名（供单测与服务端自检使用） */
export function verifyResponse(
  pubB64: string,
  appId: string,
  endpoint: string,
  nonce: string,
  rawBody: string,
  sigB64: string,
): boolean {
  try {
    const raw65 = Buffer.from(pubB64, 'base64');
    if (raw65.length !== 65 || raw65[0] !== 0x04) return false;
    const spki = Buffer.concat([P256_SPKI_PREFIX, raw65]);
    const pubObj = crypto.createPublicKey({ key: spki, format: 'der', type: 'spki' });
    const sig = Buffer.from(sigB64, 'base64');
    if (sig.length !== 64) return false;
    const payload = buildSignPayload(appId, endpoint, nonce, rawBody);
    return crypto.verify('sha256', payload, { key: pubObj, dsaEncoding: 'ieee-p1363' }, sig);
  } catch {
    return false;
  }
}

// ---------- 后台 / 代理 JWT（HS256） ----------

export interface JwtPayload {
  kind: 'admin' | 'agent';
  uid: number;
  username: string;
  role?: AdminRole;
  iat: number;
  iat_ms?: number;
  exp: number;
}

const JWT_HEADER = Buffer.from(JSON.stringify({ alg: 'HS256', typ: 'JWT' })).toString('base64url');

export function signJwt(claims: Omit<JwtPayload, 'iat' | 'iat_ms' | 'exp'>, ttlSeconds = 7 * 86400): string {
  const nowMs = Date.now();
  const now = Math.floor(nowMs / 1000);
  const body = Buffer.from(JSON.stringify({ ...claims, iat: now, iat_ms: nowMs, exp: now + ttlSeconds })).toString('base64url');
  const data = `${JWT_HEADER}.${body}`;
  const sig = crypto.createHmac('sha256', getJwtSecret()).update(data).digest('base64url');
  return `${data}.${sig}`;
}

export function verifyJwt(token: string): JwtPayload | null {
  const parts = token.split('.');
  if (parts.length !== 3) return null;
  const [h, b, s] = parts as [string, string, string];
  if (h !== JWT_HEADER) return null;
  const expected = crypto.createHmac('sha256', getJwtSecret()).update(`${h}.${b}`).digest();
  const got = Buffer.from(s, 'base64url');
  if (got.length !== expected.length || !crypto.timingSafeEqual(got, expected)) return null;
  try {
    const payload = JSON.parse(Buffer.from(b, 'base64url').toString('utf8')) as JwtPayload;
    if (typeof payload.exp !== 'number' || payload.exp <= Math.floor(Date.now() / 1000)) return null;
    if (payload.kind !== 'admin' && payload.kind !== 'agent') return null;
    return payload;
  } catch {
    return null;
  }
}

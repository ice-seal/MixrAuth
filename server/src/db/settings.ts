/**
 * 系统配置（全部存储在 SQLite `settings` 表，修改实时生效，零重启、零 .env 锁死冲突）。
 */
import crypto from 'node:crypto';
import { all, one, run, transaction } from './index.js';
import { normalizeSiteUrl } from '../errors.js';

export type CaptchaMode = 'off' | 'auto' | 'always';

export interface SystemSettings {
  brand_name: string;
  site_url: string;
  login_captcha: CaptchaMode;
  log_retention_days: number;
  log_retention_op_days: number;
}

const DEFAULTS: SystemSettings = {
  brand_name: 'MixrAuth',
  site_url: '',
  login_captcha: 'auto',
  log_retention_days: 30,
  log_retention_op_days: 365,
};

let cache: SystemSettings | null = null;
let jwtSecretCache: string | null = null;

function readRawMap(): Map<string, string> {
  const m = new Map<string, string>();
  for (const r of all<{ key: string; value: string }>('SELECT key, value FROM settings')) {
    m.set(r.key, r.value);
  }
  return m;
}

function buildSystemSettings(): SystemSettings {
  const m = readRawMap();
  const cap = m.get('login_captcha');
  const login_captcha: CaptchaMode = cap === 'off' || cap === 'always' || cap === 'auto' ? cap : DEFAULTS.login_captcha;
  const days = Number(m.get('log_retention_days'));
  const opDays = Number(m.get('log_retention_op_days'));
  const brand = (m.get('brand_name') ?? '').trim();
  return {
    brand_name: brand || DEFAULTS.brand_name,
    site_url: m.get('site_url') ?? DEFAULTS.site_url,
    login_captcha,
    log_retention_days: Number.isFinite(days) && days >= 0 ? Math.floor(days) : DEFAULTS.log_retention_days,
    log_retention_op_days: Number.isFinite(opDays) && opDays >= 0 ? Math.floor(opDays) : DEFAULTS.log_retention_op_days,
  };
}

export function getSystemSettings(): SystemSettings {
  if (cache) return cache;
  cache = buildSystemSettings();
  return cache;
}

export function updateSystemSettings(patch: Partial<SystemSettings>): SystemSettings {
  const now = Date.now();
  const normalizedSiteUrl = patch.site_url !== undefined ? normalizeSiteUrl(patch.site_url) : undefined;
  const upsert = (key: string, value: string) => {
    run(
      `INSERT INTO settings (key, value, updated_at) VALUES (?, ?, ?)
       ON CONFLICT(key) DO UPDATE SET value = excluded.value, updated_at = excluded.updated_at`,
      key,
      value,
      now,
    );
  };
  transaction(() => {
    if (patch.brand_name !== undefined) upsert('brand_name', patch.brand_name.trim() || DEFAULTS.brand_name);
    if (normalizedSiteUrl !== undefined) upsert('site_url', normalizedSiteUrl);
    if (patch.login_captcha !== undefined) upsert('login_captcha', patch.login_captcha);
    if (patch.log_retention_days !== undefined) upsert('log_retention_days', String(Math.max(0, Math.floor(patch.log_retention_days))));
    if (patch.log_retention_op_days !== undefined) upsert('log_retention_op_days', String(Math.max(0, Math.floor(patch.log_retention_op_days))));
  });
  // 仅失效缓存而不立即写入 cache，防止处于外层事务回滚时污染内存缓存
  cache = null;
  return buildSystemSettings();
}

/** 管理员/代理 JWT 签名密钥：统一自动生成并持久化在 SQLite settings 表中，备份单库即完整保留 */
export function getJwtSecret(): string {
  if (jwtSecretCache) return jwtSecretCache;
  const row = one<{ value: string }>("SELECT value FROM settings WHERE key = 'jwt_secret'");
  if (row?.value && row.value.length >= 32) {
    jwtSecretCache = row.value;
    return jwtSecretCache;
  }
  const created = crypto.randomBytes(48).toString('base64url');
  run(
    `INSERT INTO settings (key, value, updated_at) VALUES ('jwt_secret', ?, ?)
     ON CONFLICT(key) DO NOTHING`,
    created,
    Date.now(),
  );
  const finalRow = one<{ value: string }>("SELECT value FROM settings WHERE key = 'jwt_secret'")!;
  jwtSecretCache = finalRow.value;
  return jwtSecretCache;
}

export function invalidateSettingsCache(): void {
  cache = null;
}

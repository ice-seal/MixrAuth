/**
 * MixrAuth 统一数据库结构（单一真相源）：
 * 业务数据、系统设置、每个应用的独立签名密钥、持久化客户端会话全部存在这一份 SQLite 数据库中。
 */
import { all, db, run, one, count } from './index.js';

export const SCHEMA_VERSION = 2;

const DDL = `
CREATE TABLE IF NOT EXISTS settings (
  key TEXT PRIMARY KEY,
  value TEXT NOT NULL,
  updated_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS admins (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  username TEXT NOT NULL UNIQUE,
  pass_hash TEXT NOT NULL,
  role TEXT NOT NULL DEFAULT 'admin',
  last_login_at INTEGER,
  pass_changed_at INTEGER,
  created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS apps (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL UNIQUE,
  name TEXT NOT NULL,
  status TEXT NOT NULL DEFAULT 'enabled',
  maintenance_msg TEXT NOT NULL DEFAULT '',
  sign_pub TEXT NOT NULL,
  sign_priv TEXT NOT NULL,
  sign_pub_next TEXT,
  sign_priv_next TEXT,
  latest_version TEXT NOT NULL DEFAULT '1.0.0',
  min_version TEXT NOT NULL DEFAULT '',
  force_update INTEGER NOT NULL DEFAULT 0,
  update_url TEXT NOT NULL DEFAULT '',
  update_notes TEXT NOT NULL DEFAULT '',
  update_md5 TEXT NOT NULL DEFAULT '',
  heartbeat_interval INTEGER NOT NULL DEFAULT 30,
  allow_multi_login INTEGER NOT NULL DEFAULT 0,
  max_unbinds INTEGER NOT NULL DEFAULT 3,
  unbind_deduct_hours REAL NOT NULL DEFAULT 0,
  trial_enabled INTEGER NOT NULL DEFAULT 0,
  trial_seconds INTEGER NOT NULL DEFAULT 86400,
  frozen_at INTEGER,
  vars_version INTEGER NOT NULL DEFAULT 1,
  integrity_mode TEXT NOT NULL DEFAULT 'off',
  created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS app_versions (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  version TEXT NOT NULL,
  min_version TEXT NOT NULL DEFAULT '',
  force_update INTEGER NOT NULL DEFAULT 0,
  update_url TEXT NOT NULL DEFAULT '',
  update_notes TEXT NOT NULL DEFAULT '',
  update_md5 TEXT NOT NULL DEFAULT '',
  created_by TEXT NOT NULL DEFAULT '',
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_app_versions_app ON app_versions(app_id, id DESC);

CREATE TABLE IF NOT EXISTS app_hashes (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  sha256 TEXT NOT NULL,
  version TEXT NOT NULL DEFAULT '',
  note TEXT NOT NULL DEFAULT '',
  created_at INTEGER NOT NULL,
  UNIQUE(app_id, sha256)
);

CREATE TABLE IF NOT EXISTS card_types (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  name TEXT NOT NULL,
  duration_seconds INTEGER,
  price INTEGER NOT NULL DEFAULT 0,
  agent_allowed INTEGER NOT NULL DEFAULT 1,
  enabled INTEGER NOT NULL DEFAULT 1,
  sort INTEGER NOT NULL DEFAULT 0,
  max_devices INTEGER NOT NULL DEFAULT 1,
  prefix TEXT NOT NULL DEFAULT '',
  free_unbinds INTEGER NOT NULL DEFAULT 0,
  free_unbind_period_days INTEGER NOT NULL DEFAULT 0,
  hwid_use_limit INTEGER NOT NULL DEFAULT 0,
  hwid_use_period_days INTEGER NOT NULL DEFAULT 0,
  points INTEGER NOT NULL DEFAULT 0,
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_card_types_app ON card_types(app_id, sort, id);

CREATE TABLE IF NOT EXISTS card_type_hwid_uses (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  card_type_id INTEGER NOT NULL REFERENCES card_types(id) ON DELETE CASCADE,
  hwid TEXT NOT NULL,
  card_key TEXT NOT NULL,
  used_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_ct_hwid_uses ON card_type_hwid_uses(card_type_id, hwid, used_at DESC);
CREATE UNIQUE INDEX IF NOT EXISTS idx_ct_hwid_card_uniq ON card_type_hwid_uses(card_type_id, hwid, card_key);

CREATE TABLE IF NOT EXISTS agents (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  username TEXT NOT NULL UNIQUE,
  pass_hash TEXT NOT NULL,
  nickname TEXT NOT NULL DEFAULT '',
  status TEXT NOT NULL DEFAULT 'enabled',
  parent_id INTEGER REFERENCES agents(id) ON DELETE RESTRICT,
  path TEXT NOT NULL DEFAULT '',
  level INTEGER NOT NULL DEFAULT 1,
  balance INTEGER NOT NULL DEFAULT 0,
  max_sub_agents INTEGER NOT NULL DEFAULT 0,
  expire_at INTEGER,
  note TEXT NOT NULL DEFAULT '',
  caps TEXT NOT NULL DEFAULT '[]',
  frozen_op TEXT,
  last_login_at INTEGER,
  last_ip TEXT,
  pass_changed_at INTEGER,
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_agents_parent ON agents(parent_id);
CREATE INDEX IF NOT EXISTS idx_agents_path ON agents(path);

CREATE TABLE IF NOT EXISTS agent_card_types (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  agent_id INTEGER NOT NULL REFERENCES agents(id) ON DELETE CASCADE,
  card_type_id INTEGER NOT NULL REFERENCES card_types(id) ON DELETE CASCADE,
  price INTEGER,
  UNIQUE(agent_id, card_type_id)
);

CREATE TABLE IF NOT EXISTS agent_balance_logs (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  agent_id INTEGER NOT NULL REFERENCES agents(id) ON DELETE CASCADE,
  delta INTEGER NOT NULL,
  balance_after INTEGER NOT NULL,
  reason TEXT NOT NULL,
  note TEXT NOT NULL DEFAULT '',
  operator_type TEXT NOT NULL DEFAULT 'system',
  operator_id INTEGER,
  operator_name TEXT NOT NULL DEFAULT '',
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_agent_balance_logs ON agent_balance_logs(agent_id, id DESC);

CREATE TABLE IF NOT EXISTS agent_notices (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  title TEXT NOT NULL,
  content TEXT NOT NULL DEFAULT '',
  type TEXT NOT NULL DEFAULT 'info',
  enabled INTEGER NOT NULL DEFAULT 1,
  sort INTEGER NOT NULL DEFAULT 0,
  start_at INTEGER,
  end_at INTEGER,
  created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS cards (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  card_key TEXT NOT NULL UNIQUE,
  card_type TEXT NOT NULL,
  card_type_id INTEGER REFERENCES card_types(id) ON DELETE SET NULL,
  duration_seconds INTEGER,
  status TEXT NOT NULL DEFAULT 'unused',
  activated_at INTEGER,
  expire_at INTEGER,
  unbind_count INTEGER NOT NULL DEFAULT 0,
  extra_unbinds INTEGER NOT NULL DEFAULT 0,
  period_idx INTEGER,
  period_free_used INTEGER NOT NULL DEFAULT 0,
  note TEXT NOT NULL DEFAULT '',
  batch_id TEXT NOT NULL DEFAULT '',
  last_login_at INTEGER,
  last_ip TEXT,
  login_count INTEGER NOT NULL DEFAULT 0,
  owner_agent_id INTEGER REFERENCES agents(id) ON DELETE SET NULL,
  cost INTEGER NOT NULL DEFAULT 0,
  max_devices INTEGER NOT NULL DEFAULT 1,
  frozen_by TEXT,
  frozen_at INTEGER,
  frozen_remaining_ms INTEGER,
  frozen_op TEXT,
  ban_until INTEGER,
  banned_by TEXT,
  ban_reason TEXT,
  ban_freeze INTEGER NOT NULL DEFAULT 0,
  points INTEGER,
  points_total INTEGER,
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_cards_app ON cards(app_id, id DESC);
CREATE INDEX IF NOT EXISTS idx_cards_batch ON cards(batch_id);
CREATE INDEX IF NOT EXISTS idx_cards_status ON cards(status);
CREATE INDEX IF NOT EXISTS idx_cards_owner ON cards(owner_agent_id);
CREATE INDEX IF NOT EXISTS idx_cards_activated_at ON cards(activated_at);
CREATE INDEX IF NOT EXISTS idx_cards_created_at ON cards(created_at);
CREATE INDEX IF NOT EXISTS idx_cards_card_type_id ON cards(card_type_id);
CREATE INDEX IF NOT EXISTS idx_cards_expire_at ON cards(expire_at);

CREATE TABLE IF NOT EXISTS card_devices (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  card_id INTEGER NOT NULL REFERENCES cards(id) ON DELETE CASCADE,
  hwid TEXT NOT NULL,
  bound_at INTEGER NOT NULL,
  last_login_at INTEGER,
  last_ip TEXT,
  login_count INTEGER NOT NULL DEFAULT 0,
  UNIQUE(card_id, hwid)
);
CREATE INDEX IF NOT EXISTS idx_card_devices_hwid ON card_devices(hwid);

CREATE TABLE IF NOT EXISTS card_data (
  card_id INTEGER NOT NULL REFERENCES cards(id) ON DELETE CASCADE,
  key TEXT NOT NULL,
  value TEXT NOT NULL DEFAULT '',
  locked INTEGER NOT NULL DEFAULT 0,
  updated_at INTEGER NOT NULL,
  PRIMARY KEY (card_id, key)
);

CREATE TABLE IF NOT EXISTS trials (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  hwid TEXT NOT NULL,
  created_at INTEGER NOT NULL,
  expire_at INTEGER NOT NULL,
  last_login_at INTEGER,
  last_ip TEXT,
  login_count INTEGER NOT NULL DEFAULT 0,
  UNIQUE(app_id, hwid)
);
CREATE INDEX IF NOT EXISTS idx_trials_ip_day ON trials(app_id, last_ip, created_at);

CREATE TABLE IF NOT EXISTS sessions (
  token_hash TEXT PRIMARY KEY,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  card_key TEXT,
  hwid TEXT NOT NULL,
  version TEXT NOT NULL DEFAULT '',
  is_trial INTEGER NOT NULL DEFAULT 0,
  ip TEXT NOT NULL DEFAULT '',
  kicked_code INTEGER,
  created_at INTEGER NOT NULL,
  last_seen_at INTEGER NOT NULL,
  expires_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_sessions_app ON sessions(app_id, expires_at);
CREATE INDEX IF NOT EXISTS idx_sessions_card ON sessions(card_key);
CREATE INDEX IF NOT EXISTS idx_sessions_expires ON sessions(expires_at);
CREATE INDEX IF NOT EXISTS idx_sessions_last_seen ON sessions(last_seen_at);

CREATE TABLE IF NOT EXISTS variables (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  key TEXT NOT NULL,
  value TEXT NOT NULL DEFAULT '',
  start_at INTEGER,
  trial_visible INTEGER NOT NULL DEFAULT 0,
  remark TEXT NOT NULL DEFAULT '',
  UNIQUE(app_id, key)
);

CREATE TABLE IF NOT EXISTS cloud_functions (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  name TEXT NOT NULL,
  code TEXT NOT NULL DEFAULT '',
  enabled INTEGER NOT NULL DEFAULT 1,
  timeout_ms INTEGER NOT NULL DEFAULT 1000,
  daily_limit INTEGER NOT NULL DEFAULT 0,
  cost INTEGER NOT NULL DEFAULT 0,
  remark TEXT NOT NULL DEFAULT '',
  call_count INTEGER NOT NULL DEFAULT 0,
  last_called_at INTEGER,
  last_error TEXT,
  created_at INTEGER NOT NULL,
  updated_at INTEGER NOT NULL,
  UNIQUE(app_id, name)
);

CREATE TABLE IF NOT EXISTS function_calls (
  function_id INTEGER NOT NULL REFERENCES cloud_functions(id) ON DELETE CASCADE,
  subject TEXT NOT NULL,
  day INTEGER NOT NULL,
  n INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (function_id, subject, day)
);

CREATE TABLE IF NOT EXISTS resources (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  name TEXT NOT NULL,
  filename TEXT NOT NULL DEFAULT '',
  size INTEGER NOT NULL DEFAULT 0,
  md5 TEXT NOT NULL DEFAULT '',
  content_type TEXT NOT NULL DEFAULT 'application/octet-stream',
  enabled INTEGER NOT NULL DEFAULT 1,
  trial_visible INTEGER NOT NULL DEFAULT 0,
  remark TEXT NOT NULL DEFAULT '',
  blob_sha256 TEXT NOT NULL DEFAULT '',
  created_at INTEGER NOT NULL,
  updated_at INTEGER NOT NULL,
  UNIQUE(app_id, name)
);

CREATE TABLE IF NOT EXISTS announcements (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT NOT NULL REFERENCES apps(app_id) ON DELETE CASCADE,
  title TEXT NOT NULL,
  content TEXT NOT NULL DEFAULT '',
  type TEXT NOT NULL DEFAULT 'info',
  enabled INTEGER NOT NULL DEFAULT 1,
  sort INTEGER NOT NULL DEFAULT 0,
  start_at INTEGER,
  end_at INTEGER,
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_announcements_app ON announcements(app_id, enabled, sort);

CREATE TABLE IF NOT EXISTS blacklist (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT REFERENCES apps(app_id) ON DELETE CASCADE,
  list TEXT NOT NULL DEFAULT 'black',
  type TEXT NOT NULL,
  value TEXT NOT NULL,
  note TEXT NOT NULL DEFAULT '',
  expire_at INTEGER,
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_blacklist_lookup ON blacklist(list, type, value);

CREATE TABLE IF NOT EXISTS logs (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  app_id TEXT,
  card_key TEXT,
  action TEXT NOT NULL,
  ip TEXT,
  detail TEXT,
  operator_type TEXT NOT NULL DEFAULT 'client',
  operator_id INTEGER,
  operator_name TEXT NOT NULL DEFAULT '',
  target_agent_id INTEGER,
  resolution TEXT NOT NULL DEFAULT '',
  resolution_action TEXT NOT NULL DEFAULT '',
  resolution_by TEXT NOT NULL DEFAULT '',
  resolution_at INTEGER,
  created_at INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_logs_created ON logs(created_at DESC);
CREATE INDEX IF NOT EXISTS idx_logs_app ON logs(app_id, id DESC);
CREATE INDEX IF NOT EXISTS idx_logs_card ON logs(card_key, id DESC);
CREATE INDEX IF NOT EXISTS idx_logs_action ON logs(action, created_at DESC);
CREATE INDEX IF NOT EXISTS idx_logs_resolution ON logs(action, resolution, created_at DESC);
`;

function ensureColumn(table: string, column: string, definition: string): void {
  const cols = all<{ name: string }>(`PRAGMA table_info(${table})`);
  if (!cols.some((c) => c.name === column)) {
    db.exec(`ALTER TABLE ${table} ADD COLUMN ${column} ${definition}`);
  }
}

export function migrate(): void {
  db.exec(DDL);
  ensureColumn('card_types', 'hwid_use_limit', 'INTEGER NOT NULL DEFAULT 0');
  ensureColumn('card_types', 'hwid_use_period_days', 'INTEGER NOT NULL DEFAULT 0');
  ensureColumn('resources', 'trial_visible', 'INTEGER NOT NULL DEFAULT 0');
  ensureColumn('logs', 'resolution', "TEXT NOT NULL DEFAULT ''");
  ensureColumn('logs', 'resolution_action', "TEXT NOT NULL DEFAULT ''");
  ensureColumn('logs', 'resolution_by', "TEXT NOT NULL DEFAULT ''");
  ensureColumn('logs', 'resolution_at', 'INTEGER');
  db.exec('CREATE INDEX IF NOT EXISTS idx_logs_resolution ON logs(action, resolution, created_at DESC)');

  // 幂等回填已有历史风控事件的处置状态（已入白名单的完整性拦截 / 已自动封卡的异常上报）
  backfillLogResolutions();

  const v = one<{ value: string }>("SELECT value FROM settings WHERE key = 'schema_version'");
  if (!v) {
    run("INSERT INTO settings (key, value, updated_at) VALUES ('schema_version', ?, ?)", String(SCHEMA_VERSION), Date.now());
  } else if (Number(v.value) < SCHEMA_VERSION) {
    run("UPDATE settings SET value = ?, updated_at = ? WHERE key = 'schema_version'", String(SCHEMA_VERSION), Date.now());
  }
}

function backfillLogResolutions(): void {
  // 1. 已在 app_hashes 白名单中的历史 integrity_fail -> resolved / whitelist_hash
  const hashRows = all<{ app_id: string; sha256: string; created_at: number }>('SELECT app_id, sha256, created_at FROM app_hashes');
  if (hashRows.length > 0) {
    const hashMap = new Map<string, number>();
    for (const h of hashRows) {
      hashMap.set(`${h.app_id}:${h.sha256.trim().toLowerCase()}`, h.created_at);
    }
    const openInt = all<{ id: number; app_id: string | null; detail: string | null; created_at: number }>(
      "SELECT id, app_id, detail, created_at FROM logs WHERE action = 'integrity_fail' AND resolution = '' AND app_id IS NOT NULL",
    );
    for (const row of openInt) {
      if (!row.app_id || !row.detail) continue;
      try {
        const d = JSON.parse(row.detail) as Record<string, unknown>;
        const bh = String(d?.binary_hash ?? '').trim().toLowerCase();
        const addedAt = hashMap.get(`${row.app_id}:${bh}`);
        if (addedAt !== undefined) {
          const by = typeof d.whitelisted_by === 'string' && d.whitelisted_by ? d.whitelisted_by : 'admin';
          const at = typeof d.whitelisted_at === 'number' && d.whitelisted_at > 0 ? d.whitelisted_at : addedAt;
          run(
            "UPDATE logs SET resolution = 'resolved', resolution_action = 'whitelist_hash', resolution_by = ?, resolution_at = ? WHERE id = ?",
            by,
            at,
            row.id,
          );
        }
      } catch {
        /* ignore malformed json */
      }
    }
  }

  // 2. 已触发自动封卡的历史 client_report -> resolved / auto_ban_card
  const openRep = all<{ id: number; detail: string | null; created_at: number }>(
    "SELECT id, detail, created_at FROM logs WHERE action = 'client_report' AND resolution = '' AND detail LIKE '%\"banned\":true%'",
  );
  for (const row of openRep) {
    run(
      "UPDATE logs SET resolution = 'resolved', resolution_action = 'auto_ban_card', resolution_by = 'system', resolution_at = ? WHERE id = ?",
      row.created_at,
      row.id,
    );
  }
}

export function getSchemaVersion(): number {
  const row = one<{ value: string }>("SELECT value FROM settings WHERE key = 'schema_version'");
  return Number(row?.value ?? SCHEMA_VERSION);
}

export function isInstalled(): boolean {
  return count('SELECT COUNT(*) AS c FROM admins') > 0;
}

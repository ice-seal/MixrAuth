/**
 * 常用跨模块查询与审计日志（集中管理，避免模块间循环依赖）。
 */
import { all, afterTransaction, count, one, run } from '../db/index.js';
import { getSystemSettings } from '../db/settings.js';
import type {
  AgentNoticeRow,
  AgentRow,
  AnnouncementRow,
  AppRow,
  CardDeviceRow,
  CardRow,
  CardTypeRow,
  Operator,
} from '../db/types.js';

export const SYSTEM_OP: Operator = { type: 'system', name: 'system' };
const CLIENT_OP: Operator = { type: 'client', name: '' };

export const getApp = (appId: string): AppRow | undefined => one<AppRow>('SELECT * FROM apps WHERE app_id = ?', appId);
export const getCard = (cardKey: string): CardRow | undefined => one<CardRow>('SELECT * FROM cards WHERE card_key = ?', cardKey);
export const getCardType = (id: number): CardTypeRow | undefined => one<CardTypeRow>('SELECT * FROM card_types WHERE id = ?', id);
export const getAgent = (id: number): AgentRow | undefined => one<AgentRow>('SELECT * FROM agents WHERE id = ?', id);
export const getDevices = (cardId: number): CardDeviceRow[] =>
  all<CardDeviceRow>('SELECT * FROM card_devices WHERE card_id = ? ORDER BY bound_at', cardId);

export function getVars(appId: string, forTrial = false): Record<string, string> {
  const out = Object.create(null) as Record<string, string>;
  for (const r of all<{ key: string; value: string }>(
    `SELECT key, value FROM variables WHERE app_id = ? AND (start_at IS NULL OR start_at <= ?)${forTrial ? ' AND trial_visible = 1' : ''}`,
    appId,
    Date.now(),
  )) {
    out[r.key] = r.value;
  }
  return out;
}

export function setVar(
  appId: string,
  v: { key: string; value: string; remark: string; start_at: number | null; trial_visible?: boolean },
): void {
  const tv = v.trial_visible === undefined ? null : v.trial_visible ? 1 : 0;
  run(
    `INSERT INTO variables (app_id, key, value, remark, start_at, trial_visible) VALUES (?,?,?,?,?,?)
     ON CONFLICT(app_id, key) DO UPDATE SET
       value = excluded.value,
       remark = excluded.remark,
       start_at = excluded.start_at,
       trial_visible = COALESCE(?, variables.trial_visible)`,
    appId,
    v.key,
    v.value,
    v.remark,
    v.start_at,
    tv ?? 0,
    tv,
  );
}

const LAST_VARS_SWEEP_KEY = 'last_vars_sweep_at';
let lastVarsSweep: number | null = null;
export function sweepScheduledVars(now = Date.now()): number {
  const hasScheduled = count('SELECT COUNT(*) AS c FROM variables WHERE start_at IS NOT NULL') > 0;
  if (!hasScheduled) {
    lastVarsSweep = now;
    return 0;
  }
  if (lastVarsSweep === null) {
    const saved = one<{ value: string }>('SELECT value FROM settings WHERE key = ?', LAST_VARS_SWEEP_KEY);
    const parsed = saved ? Number(saved.value) : NaN;
    lastVarsSweep = Number.isFinite(parsed) && parsed > 0 ? parsed : now - 10 * 60_000;
  }
  const r = run(
    'UPDATE apps SET vars_version = vars_version + 1 WHERE app_id IN (SELECT DISTINCT app_id FROM variables WHERE start_at IS NOT NULL AND start_at > ? AND start_at <= ?)',
    lastVarsSweep,
    now,
  );
  lastVarsSweep = now;
  if (Number(r.changes) > 0) {
    run(
      `INSERT INTO settings (key, value, updated_at) VALUES (?,?,?)
       ON CONFLICT(key) DO UPDATE SET value = excluded.value, updated_at = excluded.updated_at`,
      LAST_VARS_SWEEP_KEY,
      String(now),
      now,
    );
  }
  return Number(r.changes);
}

export function getActiveAnnouncements(appId: string): Pick<AnnouncementRow, 'id' | 'title' | 'content' | 'type'>[] {
  const now = Date.now();
  return all<Pick<AnnouncementRow, 'id' | 'title' | 'content' | 'type'>>(
    `SELECT id, title, content, type FROM announcements
     WHERE app_id = ? AND enabled = 1 AND (start_at IS NULL OR start_at <= ?) AND (end_at IS NULL OR end_at > ?)
     ORDER BY sort, id DESC`,
    appId,
    now,
    now,
  );
}

export function getActiveAgentNotices(): Pick<AgentNoticeRow, 'id' | 'title' | 'content' | 'type' | 'created_at'>[] {
  const now = Date.now();
  return all<Pick<AgentNoticeRow, 'id' | 'title' | 'content' | 'type' | 'created_at'>>(
    `SELECT id, title, content, type, created_at FROM agent_notices
     WHERE enabled = 1 AND (start_at IS NULL OR start_at <= ?) AND (end_at IS NULL OR end_at > ?)
     ORDER BY sort, id DESC`,
    now,
    now,
  );
}

export function isBlacklisted(appId: string, type: 'ip' | 'hwid', value: string): boolean {
  const now = Date.now();
  if (
    count(
      `SELECT COUNT(*) AS c FROM blacklist WHERE list = 'white' AND type = ? AND value = ? AND (app_id IS NULL OR app_id = ?) AND (expire_at IS NULL OR expire_at > ?)`,
      type,
      value,
      appId,
      now,
    ) > 0
  ) {
    return false;
  }
  return (
    count(
      `SELECT COUNT(*) AS c FROM blacklist WHERE list = 'black' AND type = ? AND value = ? AND (app_id IS NULL OR app_id = ?) AND (expire_at IS NULL OR expire_at > ?)`,
      type,
      value,
      appId,
      now,
    ) > 0
  );
}

let globalWhitelistCache: { ips: Set<string>; expiresAt: number } | null = null;

export function invalidateWhitelistCache(): void {
  globalWhitelistCache = null;
}

export function isWhitelistedIp(ip: string): boolean {
  const now = Date.now();
  if (!globalWhitelistCache || globalWhitelistCache.expiresAt <= now) {
    const rows = all<{ value: string }>(
      `SELECT value FROM blacklist WHERE list = 'white' AND type = 'ip' AND app_id IS NULL AND (expire_at IS NULL OR expire_at > ?)`,
      now,
    );
    globalWhitelistCache = {
      ips: new Set(rows.map((r) => r.value)),
      expiresAt: now + 10_000,
    };
  }
  return globalWhitelistCache.ips.has(ip);
}

export function addLog(
  action: string,
  opts: {
    appId?: string | null;
    cardKey?: string | null;
    ip?: string | null;
    detail?: unknown;
    operator?: Operator;
    targetAgentId?: number | null;
  },
): void {
  const op = opts.operator ?? CLIENT_OP;
  run(
    `INSERT INTO logs (app_id, card_key, action, ip, detail, operator_type, operator_id, operator_name, target_agent_id, created_at)
     VALUES (?,?,?,?,?,?,?,?,?,?)`,
    opts.appId ?? null,
    opts.cardKey ?? null,
    action,
    opts.ip ?? null,
    opts.detail === undefined ? null : typeof opts.detail === 'string' ? opts.detail : JSON.stringify(opts.detail),
    op.type,
    op.id ?? null,
    op.name ?? '',
    opts.targetAgentId ?? null,
    Date.now(),
  );
}

export function addLogSurviving(action: string, opts: Parameters<typeof addLog>[1]): void {
  afterTransaction(() => addLog(action, opts));
}

export function pruneLogs(now = Date.now()): number {
  const { log_retention_days: days, log_retention_op_days: opDays } = getSystemSettings();
  let n = 0;
  const batchDelete = (sql: string, cutoff: number) => {
    for (let i = 0; i < 200; i++) {
      const deleted = Number(run(sql, cutoff).changes);
      n += deleted;
      if (deleted < 2000) break;
    }
  };
  if (days > 0) {
    batchDelete(
      `DELETE FROM logs WHERE id IN (SELECT id FROM logs WHERE operator_type NOT IN ('admin', 'agent') AND created_at < ? LIMIT 2000)`,
      now - days * 86400_000,
    );
  }
  if (opDays > 0) {
    batchDelete(
      `DELETE FROM logs WHERE id IN (SELECT id FROM logs WHERE operator_type IN ('admin', 'agent') AND created_at < ? LIMIT 2000)`,
      now - opDays * 86400_000,
    );
  }
  return n;
}

export function pruneExpiredBlacklist(now = Date.now()): number {
  const removed = Number(run('DELETE FROM blacklist WHERE expire_at IS NOT NULL AND expire_at <= ?', now).changes);
  if (removed > 0) invalidateWhitelistCache();
  return removed;
}

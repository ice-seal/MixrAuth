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
  const out: Record<string, string> = {};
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

let lastVarsSweep = Date.now() - 10 * 60_000;
export function sweepScheduledVars(now = Date.now()): number {
  const r = run(
    'UPDATE apps SET vars_version = vars_version + 1 WHERE app_id IN (SELECT DISTINCT app_id FROM variables WHERE start_at IS NOT NULL AND start_at > ? AND start_at <= ?)',
    lastVarsSweep,
    now,
  );
  lastVarsSweep = now;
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

export function isWhitelistedIp(ip: string): boolean {
  return (
    count(
      `SELECT COUNT(*) AS c FROM blacklist WHERE list = 'white' AND type = 'ip' AND value = ? AND (expire_at IS NULL OR expire_at > ?)`,
      ip,
      Date.now(),
    ) > 0
  );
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
  if (days > 0) {
    n += Number(
      run(`DELETE FROM logs WHERE operator_type NOT IN ('admin', 'agent') AND created_at < ?`, now - days * 86400_000).changes,
    );
  }
  if (opDays > 0) {
    n += Number(
      run(`DELETE FROM logs WHERE operator_type IN ('admin', 'agent') AND created_at < ?`, now - opDays * 86400_000).changes,
    );
  }
  return n;
}

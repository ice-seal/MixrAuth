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

export const RISK_ACTIONS = [
  'client_warn',
  'client_report',
  'integrity_fail',
  'blacklist_hit',
  'func_limit',
  'card_type_limit',
] as const;

export const RISK_ACTIONS_SQL = RISK_ACTIONS.map((a) => `'${a}'`).join(',');

export function addLog(
  action: string,
  opts: {
    appId?: string | null;
    cardKey?: string | null;
    ip?: string | null;
    detail?: unknown;
    operator?: Operator;
    targetAgentId?: number | null;
    resolution?: { status: 'resolved' | 'ignored'; action: string; by?: string; at?: number };
  },
): void {
  const op = opts.operator ?? CLIENT_OP;
  const now = Date.now();
  const res = opts.resolution;
  run(
    `INSERT INTO logs (
       app_id, card_key, action, ip, detail,
       operator_type, operator_id, operator_name, target_agent_id,
       resolution, resolution_action, resolution_by, resolution_at, created_at
     ) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?)`,
    opts.appId ?? null,
    opts.cardKey ?? null,
    action,
    opts.ip ?? null,
    opts.detail === undefined ? null : typeof opts.detail === 'string' ? opts.detail : JSON.stringify(opts.detail),
    op.type,
    op.id ?? null,
    op.name ?? '',
    opts.targetAgentId ?? null,
    res ? res.status : '',
    res ? res.action : '',
    res ? (res.by ?? op.name ?? op.type) : '',
    res ? (res.at ?? now) : null,
    now,
  );
}

/** 指纹加入/移除白名单时，联动更新历史 integrity_fail 事件的处置状态 */
export function resolveIntegrityLogsByHash(appId: string, hash: string, whitelisted: boolean, op?: Operator): number {
  const clean = hash.trim().toLowerCase();
  const rows = all<{ id: number; detail: string | null; resolution: string; resolution_action: string }>(
    "SELECT id, detail, resolution, resolution_action FROM logs WHERE app_id = ? AND action = 'integrity_fail' AND detail LIKE ?",
    appId,
    `%${clean}%`,
  );
  const now = Date.now();
  const actor = op?.name || op?.type || 'admin';
  let updated = 0;

  for (const row of rows) {
    if (!row.detail) continue;
    let parsed: Record<string, unknown>;
    try {
      const obj = JSON.parse(row.detail);
      if (!obj || typeof obj !== 'object' || Array.isArray(obj)) continue;
      parsed = obj as Record<string, unknown>;
    } catch {
      continue;
    }
    if (String(parsed.binary_hash ?? '').trim().toLowerCase() !== clean) continue;

    if (whitelisted) {
      if (row.resolution === '') {
        run(
          "UPDATE logs SET resolution = 'resolved', resolution_action = 'whitelist_hash', resolution_by = ?, resolution_at = ? WHERE id = ?",
          actor,
          now,
          row.id,
        );
        updated += 1;
      }
    } else if (row.resolution === 'resolved' && row.resolution_action === 'whitelist_hash') {
      run(
        "UPDATE logs SET resolution = '', resolution_action = '', resolution_by = '', resolution_at = NULL WHERE id = ?",
        row.id,
      );
      updated += 1;
    }
  }
  return updated;
}

/** 封禁卡密时，联动将同应用同卡密的待处理风控事件标记为已处置 */
export function resolveRiskLogsByCard(appId: string, cardKey: string, resolutionAction: string, op?: Operator): number {
  const actor = op?.name || op?.type || 'admin';
  const r = run(
    `UPDATE logs SET resolution = 'resolved', resolution_action = ?, resolution_by = ?, resolution_at = ?
     WHERE app_id = ? AND card_key = ? AND action IN (${RISK_ACTIONS_SQL}) AND resolution = ''`,
    resolutionAction,
    actor,
    Date.now(),
    appId,
    cardKey,
  );
  return Number(r.changes ?? 0);
}

/** 添加黑名单规则（IP / HWID）时，联动将匹配的待处理风控事件标记为已处置 */
export function resolveRiskLogsByTarget(
  appId: string | null,
  targetType: 'ip' | 'hwid',
  value: string,
  resolutionAction: string,
  op?: Operator,
): number {
  const actor = op?.name || op?.type || 'admin';
  const now = Date.now();
  if (targetType === 'ip') {
    const r = appId
      ? run(
          `UPDATE logs SET resolution = 'resolved', resolution_action = ?, resolution_by = ?, resolution_at = ?
           WHERE app_id = ? AND ip = ? AND action IN (${RISK_ACTIONS_SQL}) AND resolution = ''`,
          resolutionAction,
          actor,
          now,
          appId,
          value,
        )
      : run(
          `UPDATE logs SET resolution = 'resolved', resolution_action = ?, resolution_by = ?, resolution_at = ?
           WHERE ip = ? AND action IN (${RISK_ACTIONS_SQL}) AND resolution = ''`,
          resolutionAction,
          actor,
          now,
          value,
        );
    return Number(r.changes ?? 0);
  }

  const escaped = `%${value.replace(/[\\%_]/g, (m) => '\\' + m)}%`;
  const rows = appId
    ? all<{ id: number; detail: string | null }>(
        `SELECT id, detail FROM logs
         WHERE app_id = ? AND action IN (${RISK_ACTIONS_SQL}) AND resolution = '' AND detail LIKE ? ESCAPE '\\'`,
        appId,
        escaped,
      )
    : all<{ id: number; detail: string | null }>(
        `SELECT id, detail FROM logs
         WHERE action IN (${RISK_ACTIONS_SQL}) AND resolution = '' AND detail LIKE ? ESCAPE '\\'`,
        escaped,
      );
  let updated = 0;
  for (const row of rows) {
    if (!row.detail) continue;
    try {
      const d = JSON.parse(row.detail) as Record<string, unknown>;
      if (String(d?.hwid ?? '').trim() !== value) continue;
      run(
        "UPDATE logs SET resolution = 'resolved', resolution_action = ?, resolution_by = ?, resolution_at = ? WHERE id = ?",
        resolutionAction,
        actor,
        now,
        row.id,
      );
      updated += 1;
    } catch {
      /* ignore */
    }
  }
  return updated;
}

/** 重置卡种单机限用记录时，联动将对应的待处理 card_type_limit 事件标记为已处置 */
export function resolveCardTypeLimitLogs(
  appId: string,
  cardTypeId: number,
  hwid: string | undefined,
  op?: Operator,
): number {
  const rows = all<{ id: number; detail: string | null }>(
    "SELECT id, detail FROM logs WHERE app_id = ? AND action = 'card_type_limit' AND resolution = ''",
    appId,
  );
  const actor = op?.name || op?.type || 'admin';
  const now = Date.now();
  let updated = 0;
  for (const row of rows) {
    if (!row.detail) continue;
    try {
      const d = JSON.parse(row.detail) as Record<string, unknown>;
      if (Number(d?.card_type_id) !== cardTypeId) continue;
      if (hwid && String(d?.hwid ?? '').trim() !== hwid) continue;
      run(
        "UPDATE logs SET resolution = 'resolved', resolution_action = 'reset_limit', resolution_by = ?, resolution_at = ? WHERE id = ?",
        actor,
        now,
        row.id,
      );
      updated += 1;
    } catch {
      /* ignore */
    }
  }
  return updated;
}

/** 手动更新单条风控事件的处置状态（resolved / ignored / '' 重新打开） */
export function setRiskLogResolution(
  id: number,
  status: 'resolved' | 'ignored' | '',
  resolutionAction: string,
  op?: Operator,
): void {
  if (!status) {
    run(
      "UPDATE logs SET resolution = '', resolution_action = '', resolution_by = '', resolution_at = NULL WHERE id = ?",
      id,
    );
    return;
  }
  const actor = op?.name || op?.type || 'admin';
  run(
    'UPDATE logs SET resolution = ?, resolution_action = ?, resolution_by = ?, resolution_at = ? WHERE id = ?',
    status,
    resolutionAction,
    actor,
    Date.now(),
    id,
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

/**
 * 应用管理服务：CRUD、默认卡种、按应用独立 ECDSA P-256 密钥重置、全局冻结/解冻、版本与指纹、远程变量、公告。
 */
import { all, count, one, run, transaction } from '../../db/index.js';
import type {
  AnnouncementRow,
  AppHashRow,
  AppRow,
  AppVersionRow,
  CardRow,
  LogRow,
  Operator,
  VariableRow,
} from '../../db/types.js';
import { addLog, getApp, setVar } from '../../core/audit.js';
import { expireAtAfterUnfreeze, remainingMsToFreeze } from '../../core/card-state.js';
import { generateAppSignKeyPair } from '../../crypto/index.js';
import { ApiError, E } from '../../errors.js';
import { kickApp, onlineCount } from '../cards/sessions.js';

export type PublicApp = Omit<AppRow, 'sign_priv' | 'sign_priv_next' | 'sign_pub_next'> & {
  card_count?: number;
  online_count?: number;
};

export function sanitizeApp(row: AppRow, withStats = false): PublicApp {
  const { sign_priv: _p1, sign_priv_next: _p2, sign_pub_next: _p3, ...rest } = row;
  const out: PublicApp = { ...rest };
  if (withStats) {
    out.card_count = count('SELECT COUNT(*) AS c FROM cards WHERE app_id = ?', row.app_id);
    out.online_count = onlineCount(row.app_id);
  }
  return out;
}

const DEFAULT_CARD_TYPES = [
  { name: '小时卡', duration_seconds: 3600, price: 200, sort: 10 },
  { name: '天卡', duration_seconds: 86400, price: 500, sort: 20 },
  { name: '周卡', duration_seconds: 7 * 86400, price: 2000, sort: 30 },
  { name: '月卡', duration_seconds: 30 * 86400, price: 5000, sort: 40 },
  { name: '永久卡', duration_seconds: null, price: 20000, sort: 50 },
];

export interface CreateAppInput {
  app_id: string;
  name: string;
  latest_version?: string;
  min_version?: string;
  heartbeat_interval?: number;
  allow_multi_login?: boolean;
  max_unbinds?: number;
  unbind_deduct_hours?: number;
  trial_enabled?: boolean;
  trial_seconds?: number;
  integrity_mode?: 'off' | 'log' | 'enforce';
  skipDefaultCardTypes?: boolean;
}

export function createApp(input: CreateAppInput, op: Operator, ip?: string): PublicApp {
  const existing = getApp(input.app_id);
  if (existing) throw new ApiError(E.BAD_REQUEST, `应用标识 "${input.app_id}" 已存在`);

  const now = Date.now();
  const { sign_pub, sign_priv } = generateAppSignKeyPair();

  transaction(() => {
    run(
      `INSERT INTO apps (
        app_id, name, status, maintenance_msg, sign_pub, sign_priv,
        latest_version, min_version, force_update, update_url, update_notes, update_md5,
        heartbeat_interval, allow_multi_login, max_unbinds, unbind_deduct_hours,
        trial_enabled, trial_seconds, vars_version, integrity_mode, created_at
      ) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)`,
      input.app_id,
      input.name,
      'enabled',
      '',
      sign_pub,
      sign_priv,
      input.latest_version || '1.0.0',
      input.min_version || '',
      0,
      '',
      '',
      '',
      input.heartbeat_interval ?? 30,
      input.allow_multi_login ? 1 : 0,
      input.max_unbinds ?? 3,
      input.unbind_deduct_hours ?? 0,
      input.trial_enabled ? 1 : 0,
      input.trial_seconds ?? 86400,
      1,
      input.integrity_mode ?? 'off',
      now,
    );

    if (!input.skipDefaultCardTypes) {
      for (const ct of DEFAULT_CARD_TYPES) {
        run(
          `INSERT INTO card_types (app_id, name, duration_seconds, price, agent_allowed, enabled, sort, max_devices, prefix, free_unbinds, free_unbind_period_days, points, created_at)
           VALUES (?,?,?,?,1,1,?,1,'',0,0,0,?)`,
          input.app_id,
          ct.name,
          ct.duration_seconds,
          ct.price,
          ct.sort,
          now,
        );
      }
    }

    addLog('app_create', { appId: input.app_id, ip, detail: { name: input.name }, operator: op });
  });

  return sanitizeApp(getApp(input.app_id)!, true);
}

export function listApps(): PublicApp[] {
  const rows = all<AppRow>('SELECT * FROM apps ORDER BY id ASC');
  return rows.map((r) => sanitizeApp(r, true));
}

export interface UpdateAppInput {
  name?: string;
  status?: 'enabled' | 'disabled' | 'maintenance';
  maintenance_msg?: string;
  latest_version?: string;
  min_version?: string;
  force_update?: boolean;
  update_url?: string;
  update_notes?: string;
  update_md5?: string;
  heartbeat_interval?: number;
  allow_multi_login?: boolean;
  max_unbinds?: number;
  unbind_deduct_hours?: number;
  trial_enabled?: boolean;
  trial_seconds?: number;
  integrity_mode?: 'off' | 'log' | 'enforce';
}

export function updateApp(appId: string, patch: UpdateAppInput, op: Operator, ip?: string): PublicApp {
  const app = getApp(appId);
  if (!app) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);

  const nextStatus = patch.status ?? app.status;
  run(
    `UPDATE apps SET
      name = ?, status = ?, maintenance_msg = ?,
      latest_version = ?, min_version = ?, force_update = ?,
      update_url = ?, update_notes = ?, update_md5 = ?,
      heartbeat_interval = ?, allow_multi_login = ?,
      max_unbinds = ?, unbind_deduct_hours = ?,
      trial_enabled = ?, trial_seconds = ?, integrity_mode = ?
     WHERE app_id = ?`,
    patch.name ?? app.name,
    nextStatus,
    patch.maintenance_msg ?? app.maintenance_msg,
    patch.latest_version ?? app.latest_version,
    patch.min_version ?? app.min_version,
    patch.force_update === undefined ? app.force_update : patch.force_update ? 1 : 0,
    patch.update_url ?? app.update_url,
    patch.update_notes ?? app.update_notes,
    patch.update_md5 ?? app.update_md5,
    patch.heartbeat_interval ?? app.heartbeat_interval,
    patch.allow_multi_login === undefined ? app.allow_multi_login : patch.allow_multi_login ? 1 : 0,
    patch.max_unbinds ?? app.max_unbinds,
    patch.unbind_deduct_hours ?? app.unbind_deduct_hours,
    patch.trial_enabled === undefined ? app.trial_enabled : patch.trial_enabled ? 1 : 0,
    patch.trial_seconds ?? app.trial_seconds,
    patch.integrity_mode ?? app.integrity_mode,
    appId,
  );

  if (nextStatus === 'disabled' && app.status !== 'disabled') {
    kickApp(appId, E.APP_DISABLED);
  } else if (nextStatus === 'maintenance' && app.status !== 'maintenance') {
    kickApp(appId, E.APP_MAINTENANCE);
  }
  addLog('app_update', { appId, ip, detail: patch, operator: op });
  return sanitizeApp(getApp(appId)!, true);
}

export function deleteApp(appId: string, op: Operator, ip?: string): void {
  const app = getApp(appId);
  if (!app) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  transaction(() => {
    run('DELETE FROM apps WHERE app_id = ?', appId);
    addLog('app_delete', { appId, ip, detail: { name: app.name }, operator: op });
  });
}

export function freezeApp(appId: string, op: Operator, ip?: string): { frozen_cards: number } {
  const app = getApp(appId);
  if (!app) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  if (app.frozen_at !== null) return { frozen_cards: 0 };

  const now = Date.now();
  let frozenCards = 0;
  transaction(() => {
    run('UPDATE apps SET frozen_at = ? WHERE app_id = ?', now, appId);
    const activeCards = all<CardRow>(
      `SELECT * FROM cards
       WHERE app_id = ?
         AND status = 'active'
         AND frozen_by IS NULL
         AND (expire_at IS NULL OR expire_at > ?)
         AND NOT (expire_at IS NULL AND points IS NOT NULL AND points <= 0 AND COALESCE(points_total, -1) != 0)`,
      appId,
      now,
    );
    for (const c of activeCards) {
      const rem = remainingMsToFreeze(c, now);
      run(
        "UPDATE cards SET frozen_by = 'app', frozen_at = ?, frozen_remaining_ms = ?, frozen_op = ? WHERE id = ?",
        now,
        rem,
        op.name ?? '',
        c.id,
      );
      frozenCards++;
    }
    kickApp(appId, E.FROZEN);
    addLog('app_freeze', { appId, ip, detail: { frozen_cards: frozenCards }, operator: op });
  });
  return { frozen_cards: frozenCards };
}

export function unfreezeApp(appId: string, op: Operator, ip?: string): { unfrozen_cards: number } {
  const app = getApp(appId);
  if (!app) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  if (app.frozen_at === null) return { unfrozen_cards: 0 };

  const now = Date.now();
  let unfrozenCards = 0;
  transaction(() => {
    run('UPDATE apps SET frozen_at = NULL WHERE app_id = ?', appId);
    const cards = all<CardRow>("SELECT * FROM cards WHERE app_id = ? AND frozen_by = 'app' AND status != 'banned'", appId);
    for (const c of cards) {
      const nextExp = expireAtAfterUnfreeze(c, now);
      run(
        'UPDATE cards SET expire_at = ?, frozen_by = NULL, frozen_at = NULL, frozen_remaining_ms = NULL, frozen_op = NULL WHERE id = ?',
        nextExp,
        c.id,
      );
      unfrozenCards++;
    }
    addLog('app_unfreeze', { appId, ip, detail: { unfrozen_cards: unfrozenCards }, operator: op });
  });
  return { unfrozen_cards: unfrozenCards };
}

/** 一键重置应用的 ECDSA P-256 签名密钥对（立即生效，旧版客户端需替换新公钥重新编译） */
export function resetSignKey(appId: string, op: Operator, ip?: string): PublicApp {
  const app = getApp(appId);
  if (!app) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  const { sign_pub, sign_priv } = generateAppSignKeyPair();
  run(
    'UPDATE apps SET sign_pub = ?, sign_priv = ?, sign_pub_next = NULL, sign_priv_next = NULL WHERE app_id = ?',
    sign_pub,
    sign_priv,
    appId,
  );
  addLog('app_sign_key_reset', { appId, ip, operator: op });
  return sanitizeApp(getApp(appId)!, true);
}

// ---------- 版本发布 ----------

export function listVersions(appId: string): AppVersionRow[] {
  return all<AppVersionRow>('SELECT * FROM app_versions WHERE app_id = ? ORDER BY id DESC', appId);
}

export function publishVersion(
  appId: string,
  input: {
    version: string;
    min_version?: string;
    force_update?: boolean;
    update_url?: string;
    update_notes?: string;
    update_md5?: string;
    apply_to_app?: boolean;
  },
  op: Operator,
  ip?: string,
): AppVersionRow {
  const app = getApp(appId);
  if (!app) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  const now = Date.now();
  let createdId = 0;
  transaction(() => {
    const r = run(
      `INSERT INTO app_versions (app_id, version, min_version, force_update, update_url, update_notes, update_md5, created_by, created_at)
       VALUES (?,?,?,?,?,?,?,?,?)`,
      appId,
      input.version,
      input.min_version ?? '',
      input.force_update ? 1 : 0,
      input.update_url ?? '',
      input.update_notes ?? '',
      input.update_md5 ?? '',
      op.name ?? '',
      now,
    );
    createdId = Number(r.lastInsertRowid);
    if (input.apply_to_app !== false) {
      run(
        `UPDATE apps SET latest_version = ?, min_version = ?, force_update = ?, update_url = ?, update_notes = ?, update_md5 = ? WHERE app_id = ?`,
        input.version,
        input.min_version ?? app.min_version,
        input.force_update ? 1 : 0,
        input.update_url ?? '',
        input.update_notes ?? '',
        input.update_md5 ?? '',
        appId,
      );
    }
    addLog('app_version_publish', { appId, ip, detail: { version: input.version }, operator: op });
  });
  return one<AppVersionRow>('SELECT * FROM app_versions WHERE id = ?', createdId)!;
}

export function deleteVersion(id: number, op: Operator, ip?: string): void {
  const row = one<AppVersionRow>('SELECT * FROM app_versions WHERE id = ?', id);
  if (!row) throw new ApiError(E.BAD_REQUEST, '版本记录不存在', undefined, 404);
  run('DELETE FROM app_versions WHERE id = ?', id);
  addLog('app_version_delete', { appId: row.app_id, ip, detail: { version: row.version }, operator: op });
}

// ---------- 程序指纹（SHA-256 白名单） ----------

export function listAppHashes(appId: string): AppHashRow[] {
  return all<AppHashRow>('SELECT * FROM app_hashes WHERE app_id = ? ORDER BY id DESC', appId);
}

/** 同步更新此前由该应用同一 SHA-256 触发的 integrity_fail 历史事件状态 */
function syncIntegrityFailLogs(appId: string, hash: string, whitelisted: boolean, op?: Operator): number {
  const rows = all<{ id: number; detail: string }>(
    "SELECT id, detail FROM logs WHERE app_id = ? AND action = 'integrity_fail' AND detail LIKE ?",
    appId,
    `%${hash}%`,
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
    const bh = String(parsed.binary_hash ?? '').trim().toLowerCase();
    if (bh !== hash) continue;

    if (whitelisted) {
      const already = parsed.whitelisted === true;
      parsed.whitelisted = true;
      if (!already || !parsed.whitelisted_at) {
        parsed.whitelisted_at = now;
        parsed.whitelisted_by = actor;
      }
      run('UPDATE logs SET detail = ? WHERE id = ?', JSON.stringify(parsed), row.id);
      if (!already) updated += 1;
    } else if (parsed.whitelisted || parsed.whitelisted_at || parsed.whitelisted_by) {
      delete parsed.whitelisted;
      delete parsed.whitelisted_at;
      delete parsed.whitelisted_by;
      run('UPDATE logs SET detail = ? WHERE id = ?', JSON.stringify(parsed), row.id);
      updated += 1;
    }
  }
  return updated;
}

/** 为查询返回的日志列表动态附加实时白名单状态，兼容历史已加白数据 */
export function enrichIntegrityLogs<T extends LogRow>(rows: T[]): Array<T & { hash_whitelisted?: boolean }> {
  const appIds = new Set<string>();
  for (const row of rows) {
    if (row.action === 'integrity_fail' && row.app_id) {
      appIds.add(row.app_id);
    }
  }
  if (appIds.size === 0) return rows;

  const ids = [...appIds];
  const placeholders = ids.map(() => '?').join(',');
  const hashRows = all<{ app_id: string; sha256: string }>(
    `SELECT app_id, sha256 FROM app_hashes WHERE app_id IN (${placeholders})`,
    ...ids,
  );
  const whitelistSet = new Set(hashRows.map((h) => `${h.app_id}:${h.sha256.trim().toLowerCase()}`));

  return rows.map((row) => {
    if (row.action !== 'integrity_fail' || !row.app_id) return row;
    let parsed: Record<string, unknown> | null = null;
    try {
      const obj = row.detail ? JSON.parse(row.detail) : null;
      if (obj && typeof obj === 'object' && !Array.isArray(obj)) {
        parsed = obj as Record<string, unknown>;
      }
    } catch {
      parsed = null;
    }
    const bh = String(parsed?.binary_hash ?? '').trim().toLowerCase();
    if (!/^[a-f0-9]{64}$/.test(bh)) {
      return { ...row, hash_whitelisted: false };
    }
    const inWhitelist = whitelistSet.has(`${row.app_id}:${bh}`);
    let detail = row.detail;
    if (parsed) {
      if (inWhitelist && parsed.whitelisted !== true) {
        detail = JSON.stringify({ ...parsed, whitelisted: true });
      } else if (!inWhitelist && parsed.whitelisted) {
        const clone = { ...parsed };
        delete clone.whitelisted;
        delete clone.whitelisted_at;
        delete clone.whitelisted_by;
        detail = JSON.stringify(clone);
      }
    }
    return { ...row, detail, hash_whitelisted: inWhitelist };
  });
}

export function addAppHash(
  appId: string,
  input: { sha256: string; version?: string; note?: string },
  op: Operator,
  ip?: string,
): AppHashRow & { resolved_events: number } {
  if (!getApp(appId)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  const hash = input.sha256.trim().toLowerCase();
  if (!/^[a-f0-9]{64}$/.test(hash)) {
    throw new ApiError(E.BAD_REQUEST, 'SHA-256 指纹必须为 64 位十六进制字符串');
  }
  return transaction(() => {
    run(
      `INSERT INTO app_hashes (app_id, sha256, version, note, created_at) VALUES (?,?,?,?,?)
       ON CONFLICT(app_id, sha256) DO UPDATE SET version = excluded.version, note = excluded.note`,
      appId,
      hash,
      input.version ?? '',
      input.note ?? '',
      Date.now(),
    );
    const resolvedEvents = syncIntegrityFailLogs(appId, hash, true, op);
    addLog('app_hash_add', {
      appId,
      ip,
      detail: { sha256: hash, version: input.version ?? '', resolved_events: resolvedEvents },
      operator: op,
    });
    const row = one<AppHashRow>('SELECT * FROM app_hashes WHERE app_id = ? AND sha256 = ?', appId, hash)!;
    return { ...row, resolved_events: resolvedEvents };
  });
}

export function deleteAppHash(id: number, op: Operator, ip?: string): void {
  const row = one<AppHashRow>('SELECT * FROM app_hashes WHERE id = ?', id);
  if (!row) throw new ApiError(E.BAD_REQUEST, '指纹记录不存在', undefined, 404);
  transaction(() => {
    run('DELETE FROM app_hashes WHERE id = ?', id);
    syncIntegrityFailLogs(row.app_id, row.sha256.trim().toLowerCase(), false);
    addLog('app_hash_delete', { appId: row.app_id, ip, detail: { sha256: row.sha256 }, operator: op });
  });
}

// ---------- 远程变量 ----------

export function listVariables(appId: string): VariableRow[] {
  return all<VariableRow>('SELECT * FROM variables WHERE app_id = ? ORDER BY key ASC', appId);
}

export function upsertVariable(
  appId: string,
  input: { key: string; value: string; remark?: string; start_at?: number | null; trial_visible?: boolean },
  op: Operator,
  ip?: string,
): VariableRow {
  if (!getApp(appId)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  const now = Date.now();
  transaction(() => {
    const existing = one<VariableRow>('SELECT * FROM variables WHERE app_id = ? AND key = ?', appId, input.key);
    const nextStartAt = input.start_at === undefined ? (existing?.start_at ?? null) : input.start_at;
    setVar(appId, {
      key: input.key,
      value: input.value,
      remark: input.remark === undefined ? (existing?.remark ?? '') : input.remark,
      start_at: nextStartAt,
      trial_visible: input.trial_visible,
    });
    const wasVisible = existing ? existing.start_at === null || existing.start_at <= now : false;
    const isNowVisible = nextStartAt === null || nextStartAt <= now;
    if (wasVisible || isNowVisible) {
      run('UPDATE apps SET vars_version = vars_version + 1 WHERE app_id = ?', appId);
    }
    addLog('var_upsert', { appId, ip, detail: { key: input.key, start_at: nextStartAt }, operator: op });
  });
  return one<VariableRow>('SELECT * FROM variables WHERE app_id = ? AND key = ?', appId, input.key)!;
}

export function deleteVariable(appId: string, key: string, op: Operator, ip?: string): void {
  transaction(() => {
    const r = run('DELETE FROM variables WHERE app_id = ? AND key = ?', appId, key);
    if (Number(r.changes) === 0) throw new ApiError(E.BAD_REQUEST, '变量不存在', undefined, 404);
    run('UPDATE apps SET vars_version = vars_version + 1 WHERE app_id = ?', appId);
    addLog('var_delete', { appId, ip, detail: { key }, operator: op });
  });
}

// ---------- 客户端公告 ----------

export function listAnnouncements(appId?: string): Array<AnnouncementRow & { app_name: string }> {
  if (appId) {
    return all<AnnouncementRow & { app_name: string }>(
      `SELECT a.*, COALESCE(ap.name, a.app_id) AS app_name
       FROM announcements a
       LEFT JOIN apps ap ON ap.app_id = a.app_id
       WHERE a.app_id = ?
       ORDER BY a.sort ASC, a.id DESC`,
      appId,
    );
  }
  return all<AnnouncementRow & { app_name: string }>(
    `SELECT a.*, COALESCE(ap.name, a.app_id) AS app_name
     FROM announcements a
     LEFT JOIN apps ap ON ap.app_id = a.app_id
     ORDER BY a.sort ASC, a.id DESC`,
  );
}

export function saveAnnouncement(
  appId: string,
  input: {
    id?: number;
    title: string;
    content?: string;
    type?: 'info' | 'warning' | 'popup';
    enabled?: boolean;
    sort?: number;
    start_at?: number | null;
    end_at?: number | null;
  },
  op: Operator,
  ip?: string,
): AnnouncementRow {
  if (!getApp(appId)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  if (input.id) {
    const cur = one<AnnouncementRow>('SELECT * FROM announcements WHERE id = ? AND app_id = ?', input.id, appId);
    if (!cur) throw new ApiError(E.BAD_REQUEST, '公告不存在', undefined, 404);
    const nextStart = input.start_at === undefined ? cur.start_at : input.start_at;
    const nextEnd = input.end_at === undefined ? cur.end_at : input.end_at;
    if (nextStart !== null && nextEnd !== null && nextStart >= nextEnd) {
      throw new ApiError(E.BAD_REQUEST, '结束时间必须晚于开始时间');
    }
    run(
      'UPDATE announcements SET title = ?, content = ?, type = ?, enabled = ?, sort = ?, start_at = ?, end_at = ? WHERE id = ?',
      input.title,
      input.content ?? cur.content,
      input.type ?? cur.type,
      input.enabled === undefined ? cur.enabled : input.enabled ? 1 : 0,
      input.sort ?? cur.sort,
      nextStart,
      nextEnd,
      input.id,
    );
    addLog('announcement_update', { appId, ip, detail: { id: input.id, title: input.title }, operator: op });
    return one<AnnouncementRow>('SELECT * FROM announcements WHERE id = ?', input.id)!;
  }
  const nextStart = input.start_at ?? null;
  const nextEnd = input.end_at ?? null;
  if (nextStart !== null && nextEnd !== null && nextStart >= nextEnd) {
    throw new ApiError(E.BAD_REQUEST, '结束时间必须晚于开始时间');
  }
  const r = run(
    `INSERT INTO announcements (app_id, title, content, type, enabled, sort, start_at, end_at, created_at)
     VALUES (?,?,?,?,?,?,?,?,?)`,
    appId,
    input.title,
    input.content ?? '',
    input.type ?? 'info',
    input.enabled === false ? 0 : 1,
    input.sort ?? 0,
    nextStart,
    nextEnd,
    Date.now(),
  );
  const id = Number(r.lastInsertRowid);
  addLog('announcement_create', { appId, ip, detail: { id, title: input.title }, operator: op });
  return one<AnnouncementRow>('SELECT * FROM announcements WHERE id = ?', id)!;
}

export function deleteAnnouncement(id: number, op: Operator, ip?: string): void {
  const cur = one<AnnouncementRow>('SELECT * FROM announcements WHERE id = ?', id);
  if (!cur) throw new ApiError(E.BAD_REQUEST, '公告不存在', undefined, 404);
  run('DELETE FROM announcements WHERE id = ?', id);
  addLog('announcement_delete', { appId: cur.app_id, ip, detail: { id, title: cur.title }, operator: op });
}

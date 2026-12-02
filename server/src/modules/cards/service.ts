/**
 * 卡密与客户端鉴权核心服务：
 * - 卡种管理、卡密生成/导入/查询/批处理/解绑/换绑/云端数据、试用记录；
 * - 客户端 v2 核心业务：登录、试用、心跳、查询（含解绑扣时预告）、自助解绑（含实际扣时）、扣点、云数据、风险上报。
 */
import { all, count, likeArg, one, run, transaction } from '../../db/index.js';
import type { AppRow, CardDataRow, CardRow, CardTypeRow, Operator, TrialRow } from '../../db/types.js';
import {
  addLog,
  addLogSurviving,
  getActiveAnnouncements,
  getApp,
  getCard,
  getCardType,
  getDevices,
  getVars,
  isBlacklisted,
  resolveCardTypeLimitLogs,
  resolveRiskLogsByCard,
} from '../../core/audit.js';
import {
  addTimePatch,
  compareVersion,
  denyCode,
  displayRemainingSeconds,
  displayStatus,
  effectiveMaxUnbinds,
  expireAtAfterUnfreeze,
  expireAtOnActivate,
  freeUnbindsLeft,
  planUnbind,
  remainingMsToFreeze,
} from '../../core/card-state.js';
import { config } from '../../config.js';
import { randomCardKey } from '../../crypto/index.js';
import { ApiError, E } from '../../errors.js';
import { createSession, kickCard, kickCardDevice, kickTrial, touchSession } from './sessions.js';

// ---------- 辅助 ----------

function buildUpdatePayload(app: AppRow, clientVersion?: string) {
  const hasUpdate = !!clientVersion && !!app.latest_version && compareVersion(clientVersion, app.latest_version) < 0;
  return {
    latest_version: app.latest_version,
    min_version: app.min_version,
    force_update: Boolean(app.force_update),
    update_url: app.update_url,
    update_notes: app.update_notes,
    update_md5: app.update_md5,
    has_update: hasUpdate,
  };
}

function checkAppAccess(
  app: AppRow,
  version: string | undefined,
  hwid: string | undefined,
  ip: string,
  requireVersion = true,
): void {
  if (isBlacklisted(app.app_id, 'ip', ip) || (hwid && isBlacklisted(app.app_id, 'hwid', hwid))) {
    addLogSurviving('blacklist_hit', { appId: app.app_id, ip, detail: { hwid } });
    throw new ApiError(E.BLACKLISTED);
  }
  if (app.status === 'disabled') throw new ApiError(E.APP_DISABLED);
  if (app.status === 'maintenance') {
    throw new ApiError(E.APP_MAINTENANCE, app.maintenance_msg || '应用维护中', { maintenance_msg: app.maintenance_msg });
  }
  if (app.min_version && requireVersion) {
    const cleanVer = (version ?? '').trim();
    if (!cleanVer || compareVersion(cleanVer, app.min_version) < 0) {
      throw new ApiError(E.VERSION_TOO_LOW, '客户端版本过低，请更新', { update: buildUpdatePayload(app, cleanVer) });
    }
  }
}

function checkIntegrity(app: AppRow, binaryHash: string | undefined, cardKey: string | null, hwid: string, ip: string): void {
  if (app.integrity_mode === 'off') return;
  const totalHashes = count('SELECT COUNT(*) AS c FROM app_hashes WHERE app_id = ?', app.app_id);
  if (totalHashes === 0) return;
  const normalized = (binaryHash ?? '').trim().toLowerCase();
  const matched =
    /^[a-f0-9]{64}$/.test(normalized) &&
    count('SELECT COUNT(*) AS c FROM app_hashes WHERE app_id = ? AND sha256 = ?', app.app_id, normalized) > 0;
  if (matched) return;
  addLogSurviving('integrity_fail', {
    appId: app.app_id,
    cardKey,
    ip,
    detail: { hwid, binary_hash: normalized || '(empty)', mode: app.integrity_mode },
  });
  if (app.integrity_mode === 'enforce') {
    throw new ApiError(E.INTEGRITY_FAILED);
  }
}

/** 临时封禁到期自动解封（惰性检查，读取或登录时自动恢复；若应用当前处于全局冻结态则无缝转入应用冻结） */
export function maybeAutoUnban(card: CardRow, now = Date.now()): CardRow {
  if (card.status !== 'banned' || card.ban_until === null || card.ban_until > now) return card;
  const restoredStatus = card.activated_at !== null ? 'active' : 'unused';
  const nextExpire = card.ban_freeze && card.frozen_by === 'ban' ? expireAtAfterUnfreeze(card, now) : card.expire_at;
  const app = getApp(card.app_id);
  const appFrozen = app?.frozen_at !== null && app?.frozen_at !== undefined;
  if (appFrozen && restoredStatus === 'active' && (card.frozen_by === null || card.frozen_by === 'ban')) {
    const rem = nextExpire !== null && nextExpire > now ? nextExpire - now : null;
    if (nextExpire === null || nextExpire > now) {
      run(
        `UPDATE cards SET
          status = ?, expire_at = ?, ban_until = NULL, banned_by = NULL, ban_reason = NULL, ban_freeze = 0,
          frozen_by = 'app', frozen_at = ?, frozen_remaining_ms = ?, frozen_op = 'system'
         WHERE id = ?`,
        restoredStatus,
        nextExpire,
        now,
        rem,
        card.id,
      );
      addLog('card_auto_unban', { appId: card.app_id, cardKey: card.card_key, operator: { type: 'system', name: 'system' } });
      return one<CardRow>('SELECT * FROM cards WHERE id = ?', card.id)!;
    }
  }
  const clearFreeze = card.frozen_by === 'ban' || (card.frozen_by === 'app' && !appFrozen);
  run(
    `UPDATE cards SET
      status = ?, expire_at = ?, ban_until = NULL, banned_by = NULL, ban_reason = NULL, ban_freeze = 0
      ${clearFreeze ? ', frozen_by = NULL, frozen_at = NULL, frozen_remaining_ms = NULL, frozen_op = NULL' : ''}
     WHERE id = ?`,
    restoredStatus,
    nextExpire,
    card.id,
  );
  addLog('card_auto_unban', { appId: card.app_id, cardKey: card.card_key, operator: { type: 'system', name: 'system' } });
  return one<CardRow>('SELECT * FROM cards WHERE id = ?', card.id)!;
}

export function enrichCard(card: CardRow, appFrozen: boolean, now = Date.now(), preloadedDevices?: { hwid: string }[]) {
  const devices = preloadedDevices ?? getDevices(card.id);
  return {
    ...card,
    display_status: displayStatus(card, appFrozen, now),
    remaining_seconds: displayRemainingSeconds(card, now),
    bound_devices: devices.length,
    hwids: devices.map((d) => d.hwid),
  };
}

// ---------- 卡种管理 ----------

export function listCardTypes(appId: string, onlyEnabled = false): CardTypeRow[] {
  return all<CardTypeRow>(
    `SELECT * FROM card_types WHERE app_id = ?${onlyEnabled ? ' AND enabled = 1' : ''} ORDER BY sort ASC, id ASC`,
    appId,
  );
}

export interface SaveCardTypeInput {
  name: string;
  duration_seconds: number | null;
  price?: number;
  agent_allowed?: boolean;
  enabled?: boolean;
  sort?: number;
  max_devices?: number;
  prefix?: string;
  free_unbinds?: number;
  free_unbind_period_days?: number;
  hwid_use_limit?: number;
  hwid_use_period_days?: number;
  points?: number;
}

export function listAllCardTypes(): Array<CardTypeRow & { app_name: string }> {
  return all<CardTypeRow & { app_name: string }>(
    `SELECT ct.*, COALESCE(ap.name, ct.app_id) AS app_name
     FROM card_types ct
     LEFT JOIN apps ap ON ap.app_id = ct.app_id
     ORDER BY ct.app_id ASC, ct.sort ASC, ct.id ASC`,
  );
}

export function createCardType(appId: string, input: SaveCardTypeInput, op: Operator, ip?: string): CardTypeRow {
  if (!getApp(appId)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  const r = run(
    `INSERT INTO card_types (app_id, name, duration_seconds, price, agent_allowed, enabled, sort, max_devices, prefix, free_unbinds, free_unbind_period_days, hwid_use_limit, hwid_use_period_days, points, created_at)
     VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)`,
    appId,
    input.name,
    input.duration_seconds,
    input.price ?? 0,
    input.agent_allowed === false ? 0 : 1,
    input.enabled === false ? 0 : 1,
    input.sort ?? 0,
    input.max_devices ?? 1,
    (input.prefix ?? '').trim().toUpperCase(),
    input.free_unbinds ?? 0,
    input.free_unbind_period_days ?? 0,
    input.hwid_use_limit ?? 0,
    input.hwid_use_period_days ?? 0,
    input.points ?? 0,
    Date.now(),
  );
  const id = Number(r.lastInsertRowid);
  addLog('card_type_create', { appId, ip, detail: { id, name: input.name }, operator: op });
  return getCardType(id)!;
}

export function updateCardType(id: number, patch: Partial<SaveCardTypeInput>, op: Operator, ip?: string): CardTypeRow {
  const cur = getCardType(id);
  if (!cur) throw new ApiError(E.BAD_REQUEST, '卡种不存在', undefined, 404);
  const nextPrice = patch.price ?? cur.price;
  transaction(() => {
    run(
      `UPDATE card_types SET
        name = ?, duration_seconds = ?, price = ?, agent_allowed = ?, enabled = ?, sort = ?,
        max_devices = ?, prefix = ?, free_unbinds = ?, free_unbind_period_days = ?,
        hwid_use_limit = ?, hwid_use_period_days = ?, points = ?
       WHERE id = ?`,
      patch.name ?? cur.name,
      patch.duration_seconds === undefined ? cur.duration_seconds : patch.duration_seconds,
      nextPrice,
      patch.agent_allowed === undefined ? cur.agent_allowed : patch.agent_allowed ? 1 : 0,
      patch.enabled === undefined ? cur.enabled : patch.enabled ? 1 : 0,
      patch.sort ?? cur.sort,
      patch.max_devices ?? cur.max_devices,
      patch.prefix === undefined ? cur.prefix : patch.prefix.trim().toUpperCase(),
      patch.free_unbinds ?? cur.free_unbinds,
      patch.free_unbind_period_days ?? cur.free_unbind_period_days,
      patch.hwid_use_limit ?? cur.hwid_use_limit,
      patch.hwid_use_period_days ?? cur.hwid_use_period_days,
      patch.points ?? cur.points,
      id,
    );
    // 同步改名后的冗余 card_type 名称，避免卡密筛选与导出名称分裂
    if (patch.name !== undefined && patch.name !== cur.name) {
      run('UPDATE cards SET card_type = ? WHERE card_type_id = ?', patch.name, id);
    }
    // 若修改了基准价，自顶向下修复父子代理拿货价，防止因 NULL 动态继承导致父子价格倒挂
    if (patch.price !== undefined && nextPrice !== cur.price) {
      const actRows = all<{ id: number; agent_id: number; parent_id: number | null; price: number | null }>(
        `SELECT act.id, act.agent_id, a.parent_id, act.price
         FROM agent_card_types act
         JOIN agents a ON a.id = act.agent_id
         WHERE act.card_type_id = ? AND a.status != 'deleted'
         ORDER BY a.level ASC, a.id ASC`,
        id,
      );
      const effByAgent = new Map<number, number>();
      for (const r of actRows) {
        const curEff = r.price !== null ? r.price : nextPrice;
        const parentEff = r.parent_id !== null ? effByAgent.get(r.parent_id) : undefined;
        if (parentEff !== undefined && curEff < parentEff) {
          run('UPDATE agent_card_types SET price = ? WHERE id = ?', parentEff, r.id);
          effByAgent.set(r.agent_id, parentEff);
        } else {
          effByAgent.set(r.agent_id, curEff);
        }
      }
    }
    addLog('card_type_update', { appId: cur.app_id, ip, detail: { id, name: patch.name ?? cur.name }, operator: op });
  });
  return getCardType(id)!;
}

export function deleteCardType(id: number, op: Operator, ip?: string): void {
  const cur = getCardType(id);
  if (!cur) throw new ApiError(E.BAD_REQUEST, '卡种不存在', undefined, 404);
  run('DELETE FROM card_types WHERE id = ?', id);
  addLog('card_type_delete', { appId: cur.app_id, ip, detail: { id, name: cur.name }, operator: op });
}

export interface CardTypeHwidUseSummary {
  hwid: string;
  period_used: number;
  total_used: number;
  last_card_key: string;
  last_used_at: number;
  reached_limit: boolean;
  next_available_at: number | null;
}

export function listCardTypeHwidUses(
  cardTypeId: number,
  q: string | undefined,
  page: number,
  pageSize: number,
): {
  card_type: Pick<CardTypeRow, 'id' | 'app_id' | 'name' | 'hwid_use_limit' | 'hwid_use_period_days'>;
  total: number;
  items: CardTypeHwidUseSummary[];
} {
  const ct = getCardType(cardTypeId);
  if (!ct) throw new ApiError(E.BAD_REQUEST, '卡种不存在', undefined, 404);

  const now = Date.now();
  const hasPeriod = ct.hwid_use_period_days > 0;
  const periodMs = ct.hwid_use_period_days * 86400_000;
  const cutoff = hasPeriod ? now - periodMs : 0;

  const where: string[] = ['u.card_type_id = ?'];
  const params: (string | number)[] = [cardTypeId];
  if (q?.trim()) {
    const like = likeArg(q.trim());
    where.push(
      `u.hwid IN (SELECT DISTINCT hwid FROM card_type_hwid_uses WHERE card_type_id = ? AND (hwid LIKE ? ESCAPE '\\' OR card_key LIKE ? ESCAPE '\\'))`,
    );
    params.push(cardTypeId, like, like);
  }
  const sqlWhere = where.join(' AND ');

  const total = count(`SELECT COUNT(DISTINCT u.hwid) AS c FROM card_type_hwid_uses u WHERE ${sqlWhere}`, ...params);

  const periodExpr = hasPeriod ? 'SUM(CASE WHEN u.used_at >= ? THEN 1 ELSE 0 END)' : 'COUNT(*)';
  const selectParams: (string | number)[] = hasPeriod ? [cutoff, ...params] : [...params];

  const rows = all<{
    hwid: string;
    period_used: number;
    total_used: number;
    last_used_at: number;
    last_card_key: string;
  }>(
    `SELECT
       u.hwid,
       ${periodExpr} AS period_used,
       COUNT(*) AS total_used,
       MAX(u.used_at) AS last_used_at,
       (SELECT u2.card_key
          FROM card_type_hwid_uses u2
         WHERE u2.card_type_id = u.card_type_id AND u2.hwid = u.hwid
         ORDER BY u2.used_at DESC, u2.id DESC
         LIMIT 1) AS last_card_key
     FROM card_type_hwid_uses u
     WHERE ${sqlWhere}
     GROUP BY u.hwid
     ORDER BY period_used DESC, last_used_at DESC
     LIMIT ? OFFSET ?`,
    ...selectParams,
    pageSize,
    (page - 1) * pageSize,
  );

  const items: CardTypeHwidUseSummary[] = rows.map((r) => {
    const periodUsed = Number(r.period_used ?? 0);
    const totalUsed = Number(r.total_used ?? 0);
    const reachedLimit = ct.hwid_use_limit > 0 && periodUsed >= ct.hwid_use_limit;
    let nextAvailableAt: number | null = null;
    if (reachedLimit && hasPeriod) {
      const nth = one<{ used_at: number }>(
        `SELECT used_at FROM card_type_hwid_uses
         WHERE card_type_id = ? AND hwid = ? AND used_at >= ?
         ORDER BY used_at DESC, id DESC
         LIMIT 1 OFFSET ?`,
        cardTypeId,
        r.hwid,
        cutoff,
        ct.hwid_use_limit - 1,
      );
      if (nth) nextAvailableAt = Number(nth.used_at) + periodMs;
    }
    return {
      hwid: r.hwid,
      period_used: periodUsed,
      total_used: totalUsed,
      last_card_key: r.last_card_key ?? '',
      last_used_at: Number(r.last_used_at),
      reached_limit: reachedLimit,
      next_available_at: nextAvailableAt,
    };
  });

  return {
    card_type: {
      id: ct.id,
      app_id: ct.app_id,
      name: ct.name,
      hwid_use_limit: ct.hwid_use_limit,
      hwid_use_period_days: ct.hwid_use_period_days,
    },
    total,
    items,
  };
}

export function resetCardTypeHwidUses(
  cardTypeId: number,
  hwid: string | undefined,
  op: Operator,
  ip?: string,
): { deleted: number; resolved_events: number } {
  const ct = getCardType(cardTypeId);
  if (!ct) throw new ApiError(E.BAD_REQUEST, '卡种不存在', undefined, 404);
  const cleanHwid = hwid?.trim();
  return transaction(() => {
    const r = cleanHwid
      ? run('DELETE FROM card_type_hwid_uses WHERE card_type_id = ? AND hwid = ?', cardTypeId, cleanHwid)
      : run('DELETE FROM card_type_hwid_uses WHERE card_type_id = ?', cardTypeId);
    const deleted = Number(r.changes);
    const resolvedEvents = resolveCardTypeLimitLogs(ct.app_id, ct.id, cleanHwid, op);
    addLog('card_type_hwid_reset', {
      appId: ct.app_id,
      ip,
      detail: {
        card_type_id: ct.id,
        card_type: ct.name,
        hwid: cleanHwid || 'ALL',
        affected: deleted,
        resolved_events: resolvedEvents,
      },
      operator: op,
    });
    return { deleted, resolved_events: resolvedEvents };
  });
}

// ---------- 卡密生成 / 导入 / 查询 / 批处理 ----------

export interface GenerateCardsInput {
  app_id: string;
  card_type_id?: number;
  card_type?: string;
  duration_seconds?: number | null;
  points?: number;
  count: number;
  prefix?: string;
  max_devices?: number;
  note?: string;
  owner_agent_id?: number | null;
  cost_each?: number;
}

export function generateCards(input: GenerateCardsInput, op: Operator, ip?: string): { batch_id: string; cards: string[] } {
  if (!getApp(input.app_id)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  const ct = input.card_type_id ? getCardType(input.card_type_id) : undefined;
  if (input.card_type_id && (!ct || ct.app_id !== input.app_id)) {
    throw new ApiError(E.BAD_REQUEST, '指定的卡种不存在或不属于该应用');
  }
  if (ct && !ct.enabled) {
    throw new ApiError(E.BAD_REQUEST, '该卡种已停用，无法生成卡密');
  }
  const typeName = ct?.name || (input.card_type ?? '').trim() || '自定义卡';
  const durationSeconds = ct ? ct.duration_seconds : (input.duration_seconds ?? null);
  const pointsVal = ct ? (ct.points > 0 ? ct.points : null) : input.points && input.points > 0 ? input.points : null;
  const maxDevices = Math.max(1, input.max_devices ?? ct?.max_devices ?? 1);
  const rawPrefix = input.prefix !== undefined && input.prefix.trim() !== '' ? input.prefix : (ct?.prefix ?? '');
  const prefix = rawPrefix.trim().toUpperCase();
  const now = Date.now();
  const batchId = `B${now.toString(36).toUpperCase()}${Math.floor(Math.random() * 1296).toString(36).toUpperCase().padStart(2, '0')}`;
  const keys: string[] = [];

  transaction(() => {
    for (let i = 0; i < input.count; i++) {
      let key = '';
      for (let attempt = 0; attempt < 8; attempt++) {
        const candidate = randomCardKey(prefix);
        if (!getCard(candidate)) {
          key = candidate;
          break;
        }
      }
      if (!key) throw new Error('生成唯一卡密失败');
      run(
        `INSERT INTO cards (
          app_id, card_key, card_type, card_type_id, duration_seconds, status, note, batch_id,
          owner_agent_id, cost, max_devices, points, points_total, created_at
        ) VALUES (?,?,?,?,?,'unused',?,?,?,?,?,?,?,?)`,
        input.app_id,
        key,
        typeName,
        ct?.id ?? null,
        durationSeconds,
        input.note ?? '',
        batchId,
        input.owner_agent_id ?? null,
        input.cost_each ?? 0,
        maxDevices,
        pointsVal,
        pointsVal,
        now,
      );
      keys.push(key);
    }
    addLog('cards_generate', {
      appId: input.app_id,
      ip,
      detail: { batch_id: batchId, count: keys.length, card_type: typeName },
      operator: op,
    });
  });

  return { batch_id: batchId, cards: keys };
}

export function importCards(
  input: {
    app_id: string;
    card_type_id?: number;
    card_type?: string;
    duration_seconds?: number | null;
    points?: number;
    max_devices?: number;
    note?: string;
    keys: string[];
  },
  op: Operator,
  ip?: string,
): { batch_id: string; imported: number; skipped: number } {
  if (!getApp(input.app_id)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
  const ct = input.card_type_id ? getCardType(input.card_type_id) : undefined;
  if (input.card_type_id && (!ct || ct.app_id !== input.app_id)) {
    throw new ApiError(E.BAD_REQUEST, '指定的卡种不存在或不属于该应用');
  }
  if (ct && !ct.enabled) {
    throw new ApiError(E.BAD_REQUEST, '该卡种已停用，无法导入卡密');
  }
  const typeName = ct?.name || (input.card_type ?? '').trim() || '导入卡';
  const durationSeconds = ct ? ct.duration_seconds : (input.duration_seconds ?? null);
  const pointsVal = ct ? (ct.points > 0 ? ct.points : null) : input.points && input.points > 0 ? input.points : null;
  const maxDevices = Math.max(1, input.max_devices ?? ct?.max_devices ?? 1);
  const now = Date.now();
  const batchId = `IMP${now.toString(36).toUpperCase()}${Math.floor(Math.random() * 1296).toString(36).toUpperCase().padStart(2, '0')}`;
  let imported = 0;
  let skipped = 0;

  transaction(() => {
    for (const raw of input.keys) {
      const k = raw.trim();
      if (!k || k.length < 4 || k.length > 64 || !/^[a-zA-Z0-9_.-]+$/.test(k)) {
        skipped++;
        continue;
      }
      if (getCard(k)) {
        skipped++;
        continue;
      }
      run(
        `INSERT INTO cards (
          app_id, card_key, card_type, card_type_id, duration_seconds, status, note, batch_id,
          max_devices, points, points_total, created_at
        ) VALUES (?,?,?,?,?,'unused',?,?,?,?,?,?)`,
        input.app_id,
        k,
        typeName,
        ct?.id ?? null,
        durationSeconds,
        input.note ?? '',
        batchId,
        maxDevices,
        pointsVal,
        pointsVal,
        now,
      );
      imported++;
    }
    addLog('cards_import', { appId: input.app_id, ip, detail: { batch_id: batchId, imported, skipped }, operator: op });
  });

  return { batch_id: batchId, imported, skipped };
}

export interface CardSalesStats {
  total_cards: number;
  active_cards: number;
  valid_cards: number;
  unused_cards: number;
  activation_rate: number;
  total_amount: number;
  by_card_type: Array<{
    app_id: string;
    card_type: string;
    cards: number;
    active: number;
    unused: number;
    amount: number;
  }>;
}

export interface ListCardsFilter {
  app_id?: string;
  status?: string;
  card_type?: string;
  batch_id?: string;
  q?: string;
  owner_agent_ids?: number[];
  admin_only?: boolean;
  agents_only?: boolean;
  time_field?: 'created' | 'activated';
  start_at?: number;
  end_at?: number;
  with_stats?: boolean;
  page: number;
  pageSize: number;
}

const EMPTY_CARD_STATS: CardSalesStats = {
  total_cards: 0,
  active_cards: 0,
  valid_cards: 0,
  unused_cards: 0,
  activation_rate: 0,
  total_amount: 0,
  by_card_type: [],
};

export function listCards(f: ListCardsFilter): {
  total: number;
  items: ReturnType<typeof enrichCard>[];
  stats?: CardSalesStats;
} {
  const now = Date.now();
  // 查询/统计前先批量结算已到期的临时封禁，避免筛选 status=banned 混入已自动解封的卡密
  const expiredBans = f.app_id
    ? all<CardRow>("SELECT * FROM cards WHERE app_id = ? AND status = 'banned' AND ban_until IS NOT NULL AND ban_until <= ?", f.app_id, now)
    : all<CardRow>("SELECT * FROM cards WHERE status = 'banned' AND ban_until IS NOT NULL AND ban_until <= ?", now);
  for (const b of expiredBans) maybeAutoUnban(b, now);

  const where: string[] = ['1=1'];
  const params: (string | number)[] = [];
  const whereNoType: string[] = ['1=1'];
  const paramsNoType: (string | number)[] = [];

  const pushCond = (cond: string, ...vals: (string | number)[]) => {
    where.push(cond);
    params.push(...vals);
    whereNoType.push(cond);
    paramsNoType.push(...vals);
  };

  if (f.app_id) {
    pushCond('c.app_id = ?', f.app_id);
  }
  if (f.card_type) {
    where.push('c.card_type = ?');
    params.push(f.card_type);
  }
  if (f.batch_id) {
    pushCond('c.batch_id = ?', f.batch_id);
  }
  if (f.owner_agent_ids) {
    if (f.owner_agent_ids.length === 0) {
      return f.with_stats ? { total: 0, items: [], stats: { ...EMPTY_CARD_STATS, by_card_type: [] } } : { total: 0, items: [] };
    }
    pushCond(`c.owner_agent_id IN (${f.owner_agent_ids.map(() => '?').join(',')})`, ...f.owner_agent_ids);
  } else if (f.admin_only) {
    pushCond('c.owner_agent_id IS NULL');
  } else if (f.agents_only) {
    pushCond('c.owner_agent_id IS NOT NULL');
  }
  const isActivatedMode = f.time_field === 'activated';
  const timeCol = isActivatedMode ? 'c.activated_at' : 'c.created_at';
  if (isActivatedMode) {
    pushCond('c.activated_at IS NOT NULL');
  }
  if (f.start_at !== undefined) {
    pushCond(`${timeCol} >= ?`, f.start_at);
  }
  if (f.end_at !== undefined) {
    pushCond(`${timeCol} <= ?`, f.end_at);
  }
  if (f.q?.trim()) {
    const like = likeArg(f.q.trim());
    pushCond(
      "(c.card_key LIKE ? ESCAPE '\\' OR c.note LIKE ? ESCAPE '\\' OR c.batch_id LIKE ? ESCAPE '\\' OR EXISTS (SELECT 1 FROM card_devices d WHERE d.card_id = c.id AND d.hwid LIKE ? ESCAPE '\\'))",
      like,
      like,
      like,
      like,
    );
  }
  if (f.status) {
    if (f.status === 'activated') {
      pushCond('c.activated_at IS NOT NULL');
    } else if (f.status === 'unactivated') {
      pushCond('c.activated_at IS NULL');
    } else if (f.status === 'banned') {
      pushCond("c.status = 'banned'");
    } else if (f.status === 'frozen') {
      pushCond("c.status != 'banned' AND (c.frozen_by IS NOT NULL OR a.frozen_at IS NOT NULL)");
    } else if (f.status === 'unused') {
      pushCond("c.status = 'unused' AND c.frozen_by IS NULL AND a.frozen_at IS NULL");
    } else if (f.status === 'expired') {
      pushCond(
        "c.status = 'active' AND c.frozen_by IS NULL AND a.frozen_at IS NULL AND ((c.expire_at IS NOT NULL AND c.expire_at <= ?) OR (c.expire_at IS NULL AND c.points IS NOT NULL AND c.points <= 0 AND COALESCE(c.points_total, -1) != 0))",
        now,
      );
    } else if (f.status === 'active') {
      pushCond(
        "c.status = 'active' AND c.frozen_by IS NULL AND a.frozen_at IS NULL AND (c.expire_at IS NULL OR c.expire_at > ?) AND NOT (c.expire_at IS NULL AND c.points IS NOT NULL AND c.points <= 0 AND COALESCE(c.points_total, -1) != 0)",
        now,
      );
    }
  }

  const sqlWhere = where.join(' AND ');
  const orderBy = isActivatedMode ? 'c.activated_at DESC, c.id DESC' : 'c.id DESC';
  const total = count(`SELECT COUNT(*) AS c FROM cards c JOIN apps a ON a.app_id = c.app_id WHERE ${sqlWhere}`, ...params);
  const offset = (f.page - 1) * f.pageSize;
  const rows = all<CardRow & { app_frozen_at: number | null; owner_name: string | null }>(
    `SELECT c.*, a.frozen_at AS app_frozen_at, ag.username AS owner_name
     FROM cards c
     JOIN apps a ON a.app_id = c.app_id
     LEFT JOIN agents ag ON ag.id = c.owner_agent_id
     WHERE ${sqlWhere}
     ORDER BY ${orderBy}
     LIMIT ? OFFSET ?`,
    ...params,
    f.pageSize,
    offset,
  );

  let stats: CardSalesStats | undefined;
  if (f.with_stats) {
    const sumRow = one<{
      total_cards: number;
      active_cards: number;
      valid_cards: number;
      unused_cards: number;
      total_amount: number;
    }>(
      `SELECT
         COUNT(*) AS total_cards,
         COALESCE(SUM(CASE WHEN c.activated_at IS NOT NULL THEN 1 ELSE 0 END), 0) AS active_cards,
         COALESCE(SUM(CASE WHEN c.status = 'active' AND c.frozen_by IS NULL AND a.frozen_at IS NULL AND (c.expire_at IS NULL OR c.expire_at > ?) AND NOT (c.expire_at IS NULL AND c.points IS NOT NULL AND c.points <= 0 AND COALESCE(c.points_total, -1) != 0) THEN 1 ELSE 0 END), 0) AS valid_cards,
         COALESCE(SUM(CASE WHEN c.activated_at IS NULL THEN 1 ELSE 0 END), 0) AS unused_cards,
         COALESCE(SUM(c.cost), 0) AS total_amount
       FROM cards c
       JOIN apps a ON a.app_id = c.app_id
       WHERE ${sqlWhere}`,
      now,
      ...params,
    );
    const totalCards = Number(sumRow?.total_cards ?? 0);
    const activeCards = Number(sumRow?.active_cards ?? 0);
    const validCards = Number(sumRow?.valid_cards ?? 0);
    const unusedCards = Number(sumRow?.unused_cards ?? 0);
    const totalAmount = Number(sumRow?.total_amount ?? 0);

    const sqlWhereNoType = whereNoType.join(' AND ');
    const byCardType = all<{
      app_id: string;
      card_type: string;
      cards: number;
      active: number;
      unused: number;
      amount: number;
    }>(
      `SELECT
         c.app_id,
         c.card_type,
         COUNT(*) AS cards,
         COALESCE(SUM(CASE WHEN c.activated_at IS NOT NULL THEN 1 ELSE 0 END), 0) AS active,
         COALESCE(SUM(CASE WHEN c.activated_at IS NULL THEN 1 ELSE 0 END), 0) AS unused,
         COALESCE(SUM(c.cost), 0) AS amount
       FROM cards c
       JOIN apps a ON a.app_id = c.app_id
       WHERE ${sqlWhereNoType}
       GROUP BY c.app_id, c.card_type
       ORDER BY amount DESC, cards DESC`,
      ...paramsNoType,
    ).map((r) => ({
      app_id: r.app_id,
      card_type: r.card_type,
      cards: Number(r.cards),
      active: Number(r.active),
      unused: Number(r.unused),
      amount: Number(r.amount),
    }));

    stats = {
      total_cards: totalCards,
      active_cards: activeCards,
      valid_cards: validCards,
      unused_cards: unusedCards,
      activation_rate: totalCards > 0 ? Math.round((activeCards / totalCards) * 100) : 0,
      total_amount: totalAmount,
      by_card_type: byCardType,
    };
  }

  // 一次性批量查询本页所有卡密的绑定设备，消除列表与 5000 行导出时的 N+1 查询
  const devicesByCard = new Map<number, { hwid: string }[]>();
  if (rows.length > 0) {
    const chunkSize = 500;
    for (let i = 0; i < rows.length; i += chunkSize) {
      const sliceIds = rows.slice(i, i + chunkSize).map((r) => r.id);
      const ph = sliceIds.map(() => '?').join(',');
      const devRows = all<{ card_id: number; hwid: string }>(
        `SELECT card_id, hwid FROM card_devices WHERE card_id IN (${ph}) ORDER BY bound_at`,
        ...sliceIds,
      );
      for (const d of devRows) {
        const list = devicesByCard.get(d.card_id);
        if (list) list.push({ hwid: d.hwid });
        else devicesByCard.set(d.card_id, [{ hwid: d.hwid }]);
      }
    }
  }

  return {
    total,
    items: rows.map((r) => {
      const { app_frozen_at, owner_name, ...card } = r;
      return Object.assign(enrichCard(card, app_frozen_at !== null, now, devicesByCard.get(card.id) ?? []), { owner_name });
    }),
    ...(stats ? { stats } : {}),
  };
}

export function getCardDetail(id: number, ownerAgentIds?: number[]) {
  const row = one<CardRow>('SELECT * FROM cards WHERE id = ?', id);
  if (!row) throw new ApiError(E.CARD_NOT_FOUND, '卡密不存在', undefined, 404);
  if (ownerAgentIds && (row.owner_agent_id === null || !ownerAgentIds.includes(row.owner_agent_id))) {
    throw new ApiError(403, '无权查看非名下卡密详情', undefined, 403);
  }
  const app = getApp(row.app_id)!;
  const now = Date.now();
  const card = maybeAutoUnban(row, now);
  const devices = getDevices(card.id);
  const data = all<CardDataRow>('SELECT * FROM card_data WHERE card_id = ? ORDER BY key ASC', card.id);
  const ct = card.card_type_id ? getCardType(card.card_type_id) : undefined;
  return {
    ...enrichCard(card, app.frozen_at !== null, now),
    max_unbinds: effectiveMaxUnbinds(app.max_unbinds, card.extra_unbinds),
    free_unbinds_left: freeUnbindsLeft(card, ct, now),
    unbind_deduct_hours: app.unbind_deduct_hours,
    devices,
    data,
  };
}

export interface BatchCardsInput {
  ids: number[];
  action: 'ban' | 'unban' | 'freeze' | 'unfreeze' | 'delete' | 'add_time' | 'add_points' | 'set_note' | 'extra_unbinds' | 'unbind_all';
  ban_hours?: number;
  ban_reason?: string;
  ban_freeze?: boolean;
  delta_seconds?: number;
  delta_points?: number;
  note?: string;
  extra_unbinds?: number;
}

function formatOperatorTag(op: Operator): string {
  if (op.type === 'agent' && op.id) return `agent:${op.id}`;
  if (op.type === 'admin') return `admin:${op.name ?? ''}`;
  return op.name ?? op.type;
}

function isAgentOwnedTag(tag: string | null | undefined, scopeAgentIds: number[]): boolean {
  if (!tag || !tag.startsWith('agent:')) return false;
  const id = Number(tag.slice(6));
  return Number.isInteger(id) && scopeAgentIds.includes(id);
}

export function batchCards(input: BatchCardsInput, op: Operator, ip?: string, scopeAgentIds?: number[]): { affected: number } {
  const uniqueIds = [...new Set(input.ids)];
  if (uniqueIds.length === 0) return { affected: 0 };
  const now = Date.now();
  const opTag = formatOperatorTag(op);
  let affected = 0;
  const affectedApps = new Set<string>();
  const affectedKeys: string[] = [];

  transaction(() => {
    for (const id of uniqueIds) {
      const raw = one<CardRow>('SELECT * FROM cards WHERE id = ?', id);
      if (!raw) continue;
      if (scopeAgentIds && (raw.owner_agent_id === null || !scopeAgentIds.includes(raw.owner_agent_id))) continue;
      const card = maybeAutoUnban(raw, now);
      const recordAffected = () => {
        affected++;
        affectedApps.add(card.app_id);
        if (affectedKeys.length < 20) affectedKeys.push(card.card_key);
      };

      switch (input.action) {
        case 'ban': {
          const banUntil = input.ban_hours && input.ban_hours > 0 ? now + Math.floor(input.ban_hours * 3600_000) : null;
          const alreadyBanFrozen = card.status === 'banned' && card.frozen_by === 'ban' && card.ban_freeze === 1;
          const canFreezeNow = Boolean(
            input.ban_freeze &&
              banUntil &&
              card.status === 'active' &&
              card.frozen_by === null &&
              (card.expire_at === null || card.expire_at > now),
          );
          if (canFreezeNow) {
            const rem = remainingMsToFreeze(card, now);
            run(
              `UPDATE cards SET status = 'banned', ban_until = ?, banned_by = ?, ban_reason = ?, ban_freeze = 1,
                frozen_by = 'ban', frozen_at = ?, frozen_remaining_ms = ?, frozen_op = ?
               WHERE id = ?`,
              banUntil,
              opTag,
              input.ban_reason ?? '',
              now,
              rem,
              opTag,
              card.id,
            );
          } else if (alreadyBanFrozen && banUntil && input.ban_freeze !== false) {
            // 重复封禁已开启封禁冻结的临时封禁卡时，保留原剩余冻结时长
            run(
              `UPDATE cards SET status = 'banned', ban_until = ?, banned_by = ?, ban_reason = ?, ban_freeze = 1 WHERE id = ?`,
              banUntil,
              opTag,
              input.ban_reason ?? '',
              card.id,
            );
          } else {
            // 清除旧的 frozen_by（如 'app' 或 'ban'），避免应用解冻跳过已封禁卡导致解封后陷入永久僵尸冻结
            run(
              `UPDATE cards SET status = 'banned', ban_until = ?, banned_by = ?, ban_reason = ?, ban_freeze = 0,
                frozen_by = NULL, frozen_at = NULL, frozen_remaining_ms = NULL, frozen_op = NULL
               WHERE id = ?`,
              banUntil,
              opTag,
              input.ban_reason ?? '',
              card.id,
            );
          }
          kickCard(card.card_key, E.CARD_BANNED);
          resolveRiskLogsByCard(card.app_id, card.card_key, 'ban_card', op);
          recordAffected();
          break;
        }
        case 'unban': {
          if (card.status !== 'banned') break;
          if (scopeAgentIds && !isAgentOwnedTag(card.banned_by, scopeAgentIds)) break;
          const restoredStatus = card.activated_at !== null ? 'active' : 'unused';
          const nextExpire = card.ban_freeze && card.frozen_by === 'ban' ? expireAtAfterUnfreeze(card, now) : card.expire_at;
          const app = getApp(card.app_id);
          const appFrozen = app?.frozen_at !== null && app?.frozen_at !== undefined;
          if (appFrozen && restoredStatus === 'active' && (card.frozen_by === null || card.frozen_by === 'ban') && (nextExpire === null || nextExpire > now)) {
            const rem = nextExpire !== null ? nextExpire - now : null;
            run(
              `UPDATE cards SET status = ?, expire_at = ?, ban_until = NULL, banned_by = NULL, ban_reason = NULL, ban_freeze = 0,
                frozen_by = 'app', frozen_at = ?, frozen_remaining_ms = ?, frozen_op = ?
               WHERE id = ?`,
              restoredStatus,
              nextExpire,
              now,
              rem,
              opTag,
              card.id,
            );
          } else {
            const clearFreeze = card.frozen_by === 'ban' || (card.frozen_by === 'app' && !appFrozen);
            run(
              `UPDATE cards SET status = ?, expire_at = ?, ban_until = NULL, banned_by = NULL, ban_reason = NULL, ban_freeze = 0
               ${clearFreeze ? ', frozen_by = NULL, frozen_at = NULL, frozen_remaining_ms = NULL, frozen_op = NULL' : ''}
               WHERE id = ?`,
              restoredStatus,
              nextExpire,
              card.id,
            );
          }
          recordAffected();
          break;
        }
        case 'freeze': {
          if (card.status === 'banned' || card.frozen_by !== null) break;
          if (card.expire_at !== null && card.expire_at <= now) break;
          if (card.expire_at === null && card.points !== null && card.points <= 0 && card.points_total !== 0) break;
          const rem = remainingMsToFreeze(card, now);
          run(
            "UPDATE cards SET frozen_by = 'manual', frozen_at = ?, frozen_remaining_ms = ?, frozen_op = ? WHERE id = ?",
            now,
            rem,
            opTag,
            card.id,
          );
          kickCard(card.card_key, E.FROZEN);
          recordAffected();
          break;
        }
        case 'unfreeze': {
          if (card.frozen_by !== 'manual') break;
          if (scopeAgentIds && !isAgentOwnedTag(card.frozen_op, scopeAgentIds)) break;
          const app = getApp(card.app_id);
          const appFrozen = app?.frozen_at !== null && app?.frozen_at !== undefined;
          if (appFrozen && card.status === 'active') {
            // 应用正处于全局冻结期：解除手动冻结后无缝转交应用冻结，防止剩余时长空转流失
            run("UPDATE cards SET frozen_by = 'app', frozen_op = 'system' WHERE id = ?", card.id);
          } else {
            const nextExpire = expireAtAfterUnfreeze(card, now);
            run(
              'UPDATE cards SET expire_at = ?, frozen_by = NULL, frozen_at = NULL, frozen_remaining_ms = NULL, frozen_op = NULL WHERE id = ?',
              nextExpire,
              card.id,
            );
          }
          recordAffected();
          break;
        }
        case 'delete': {
          if (scopeAgentIds && (card.status !== 'unused' || card.frozen_by !== null)) break;
          kickCard(card.card_key, E.CARD_NOT_FOUND);
          run('DELETE FROM cards WHERE id = ?', card.id);
          recordAffected();
          break;
        }
        case 'add_time': {
          const deltaMs = (input.delta_seconds ?? 0) * 1000;
          if (!deltaMs) break;
          const patch = addTimePatch(card, deltaMs, now);
          if (!patch) break;
          run(`UPDATE cards SET ${patch.field} = ? WHERE id = ?`, patch.value, card.id);
          recordAffected();
          break;
        }
        case 'add_points': {
          const delta = Math.trunc(input.delta_points ?? 0);
          if (!delta) break;
          if (delta < 0 && card.points === null) break;
          const curPts = card.points ?? 0;
          const nextPts = Math.max(0, curPts + delta);
          // 永久时间卡（duration_seconds === null && points === null）附赠点数时用 points_total = 0 标记，避免点数耗尽锁死永久授权
          const isPermanentBonus = card.duration_seconds === null && card.expire_at === null && (card.points === null || card.points_total === 0);
          const curTotal = card.points_total ?? 0;
          const nextTotal = isPermanentBonus ? 0 : delta > 0 ? curTotal + delta : curTotal;
          run('UPDATE cards SET points = ?, points_total = ? WHERE id = ?', nextPts, nextTotal, card.id);
          recordAffected();
          break;
        }
        case 'set_note': {
          run('UPDATE cards SET note = ? WHERE id = ?', input.note ?? '', card.id);
          recordAffected();
          break;
        }
        case 'extra_unbinds': {
          const next = Math.max(0, Math.trunc(input.extra_unbinds ?? 0));
          run('UPDATE cards SET extra_unbinds = ? WHERE id = ?', next, card.id);
          recordAffected();
          break;
        }
        case 'unbind_all': {
          const r = run('DELETE FROM card_devices WHERE card_id = ?', card.id);
          if (Number(r.changes) > 0) {
            kickCard(card.card_key, E.KICKED);
            recordAffected();
          }
          break;
        }
      }
    }
    const singleAppId = affectedApps.size === 1 ? [...affectedApps][0] : undefined;
    const singleCardKey = affectedKeys.length === 1 ? affectedKeys[0] : undefined;
    addLog(`cards_batch_${input.action}`, {
      appId: singleAppId,
      cardKey: singleCardKey,
      ip,
      detail: {
        count: uniqueIds.length,
        affected,
        ...(affectedKeys.length > 1 ? { keys: affectedKeys } : {}),
        ...(input.ban_hours !== undefined ? { ban_hours: input.ban_hours } : {}),
        ...(input.ban_reason ? { ban_reason: input.ban_reason } : {}),
        ...(input.delta_seconds !== undefined ? { delta_seconds: input.delta_seconds } : {}),
        ...(input.delta_points !== undefined ? { delta_points: input.delta_points } : {}),
        ...(input.extra_unbinds !== undefined ? { extra_unbinds: input.extra_unbinds } : {}),
      },
      operator: op,
    });
  });

  return { affected };
}

export function adminUnbindDevice(cardId: number, hwid: string | undefined, op: Operator, ip?: string, scopeAgentIds?: number[]): void {
  const card = one<CardRow>('SELECT * FROM cards WHERE id = ?', cardId);
  if (!card) throw new ApiError(E.CARD_NOT_FOUND, '卡密不存在', undefined, 404);
  if (scopeAgentIds && (card.owner_agent_id === null || !scopeAgentIds.includes(card.owner_agent_id))) {
    throw new ApiError(403, '无权操作非名下卡密', undefined, 403);
  }
  if (hwid) {
    run('DELETE FROM card_devices WHERE card_id = ? AND hwid = ?', card.id, hwid);
    kickCardDevice(card.card_key, hwid, E.KICKED);
  } else {
    run('DELETE FROM card_devices WHERE card_id = ?', card.id);
    kickCard(card.card_key, E.KICKED);
  }
  addLog('card_admin_unbind', { appId: card.app_id, cardKey: card.card_key, ip, detail: { hwid: hwid ?? 'ALL' }, operator: op });
}

export function adminRebindDevice(cardId: number, oldHwid: string, newHwid: string, op: Operator, ip?: string): void {
  const card = one<CardRow>('SELECT * FROM cards WHERE id = ?', cardId);
  if (!card) throw new ApiError(E.CARD_NOT_FOUND, '卡密不存在', undefined, 404);
  const trimmed = newHwid.trim();
  if (!trimmed) throw new ApiError(E.BAD_REQUEST, '新设备码不能为空');
  if (trimmed === oldHwid) return;
  transaction(() => {
    if (count('SELECT COUNT(*) AS c FROM card_devices WHERE card_id = ? AND hwid = ?', card.id, trimmed) > 0) {
      throw new ApiError(E.BAD_REQUEST, '新设备码已绑定在此卡密上');
    }
    const r = run('UPDATE card_devices SET hwid = ?, bound_at = ? WHERE card_id = ? AND hwid = ?', trimmed, Date.now(), card.id, oldHwid);
    if (Number(r.changes) === 0) throw new ApiError(E.BAD_REQUEST, '原设备未绑定');
    kickCardDevice(card.card_key, oldHwid, E.KICKED);
    addLog('card_rebind', { appId: card.app_id, cardKey: card.card_key, ip, detail: { oldHwid, newHwid: trimmed }, operator: op });
  });
}

function checkCardTypeHwidLimit(appId: string, card: CardRow, hwid: string, ip: string, now: number): void {
  if (!card.card_type_id) return;
  const ct = getCardType(card.card_type_id);
  if (!ct || ct.hwid_use_limit <= 0) return;

  // 同一设备再次使用同一张卡密（如自助解绑后同机重绑）不重复消耗该卡种周期配额
  const alreadyUsedThisCard =
    count(
      'SELECT COUNT(*) AS c FROM card_type_hwid_uses WHERE card_type_id = ? AND hwid = ? AND card_key = ?',
      ct.id,
      hwid,
      card.card_key,
    ) > 0;
  if (alreadyUsedThisCard) return;

  const used =
    ct.hwid_use_period_days > 0
      ? count(
          'SELECT COUNT(*) AS c FROM card_type_hwid_uses WHERE card_type_id = ? AND hwid = ? AND used_at >= ?',
          ct.id,
          hwid,
          now - ct.hwid_use_period_days * 86400_000,
        )
      : count('SELECT COUNT(*) AS c FROM card_type_hwid_uses WHERE card_type_id = ? AND hwid = ?', ct.id, hwid);

  if (used >= ct.hwid_use_limit) {
    addLogSurviving('card_type_limit', {
      appId,
      cardKey: card.card_key,
      ip,
      detail: {
        code: E.CARD_TYPE_LIMIT,
        hwid,
        card_type_id: ct.id,
        card_type: ct.name,
        limit: ct.hwid_use_limit,
        period_days: ct.hwid_use_period_days,
        used,
      },
    });
    const msg =
      ct.hwid_use_period_days > 0
        ? `当前设备每 ${ct.hwid_use_period_days} 天最多使用 ${ct.hwid_use_limit} 次「${ct.name}」`
        : `当前设备累计最多使用 ${ct.hwid_use_limit} 次「${ct.name}」`;
    throw new ApiError(E.CARD_TYPE_LIMIT, msg, {
      card_type: ct.name,
      limit: ct.hwid_use_limit,
      period_days: ct.hwid_use_period_days,
      used,
    });
  }
}

function recordCardTypeHwidUse(appId: string, card: CardRow, hwid: string, now: number): void {
  if (!card.card_type_id) return;
  run(
    'INSERT OR IGNORE INTO card_type_hwid_uses (app_id, card_type_id, hwid, card_key, used_at) VALUES (?,?,?,?,?)',
    appId,
    card.card_type_id,
    hwid,
    card.card_key,
    now,
  );
}

// ---------- 客户端 v2 核心业务 ----------

export function clientLogin(input: {
  app: AppRow;
  card_key: string;
  hwid: string;
  version?: string;
  binary_hash?: string;
  ip: string;
}) {
  const { app, ip } = input;
  const hwid = input.hwid.trim();
  const cardKey = input.card_key.trim();
  checkAppAccess(app, input.version, hwid, ip);
  checkIntegrity(app, input.binary_hash, cardKey, hwid, ip);

  return transaction(() => {
    const raw = one<CardRow>('SELECT * FROM cards WHERE app_id = ? AND card_key = ?', app.app_id, cardKey);
    if (!raw) {
      addLogSurviving('login_fail', { appId: app.app_id, cardKey, ip, detail: { reason: 'not_found', hwid } });
      throw new ApiError(E.CARD_NOT_FOUND);
    }
    const now = Date.now();
    const card = maybeAutoUnban(raw, now);
    const denied = denyCode(card, app.frozen_at !== null, now);
    if (denied !== null) {
      addLogSurviving('login_fail', { appId: app.app_id, cardKey, ip, detail: { code: denied, hwid } });
      throw new ApiError(denied);
    }
    if (card.points !== null && card.points <= 0 && card.duration_seconds === null && card.points_total !== 0) {
      throw new ApiError(E.POINTS_EXHAUSTED);
    }

    let expireAt = card.expire_at;
    if (card.status === 'unused') {
      checkCardTypeHwidLimit(app.app_id, card, hwid, ip, now);
      expireAt = expireAtOnActivate(card.duration_seconds, now);
      run(
        `UPDATE cards SET status = 'active', activated_at = ?, expire_at = ?, last_login_at = ?, last_ip = ?, login_count = login_count + 1 WHERE id = ?`,
        now,
        expireAt,
        now,
        ip,
        card.id,
      );
      run(
        `INSERT INTO card_devices (card_id, hwid, bound_at, last_login_at, last_ip, login_count) VALUES (?,?,?,?,?,1)`,
        card.id,
        hwid,
        now,
        now,
        ip,
      );
      recordCardTypeHwidUse(app.app_id, card, hwid, now);
      addLog('card_activate', { appId: app.app_id, cardKey, ip, detail: { hwid, version: input.version ?? '' } });
    } else {
      const devices = getDevices(card.id);
      const bound = devices.find((d) => d.hwid === hwid);
      if (bound) {
        run('UPDATE card_devices SET last_login_at = ?, last_ip = ?, login_count = login_count + 1 WHERE id = ?', now, ip, bound.id);
      } else if (devices.length < card.max_devices) {
        checkCardTypeHwidLimit(app.app_id, card, hwid, ip, now);
        run(
          `INSERT INTO card_devices (card_id, hwid, bound_at, last_login_at, last_ip, login_count) VALUES (?,?,?,?,?,1)`,
          card.id,
          hwid,
          now,
          now,
          ip,
        );
        recordCardTypeHwidUse(app.app_id, card, hwid, now);
      } else {
        const code = card.max_devices > 1 ? E.DEVICE_LIMIT : E.HWID_MISMATCH;
        addLogSurviving('login_fail', { appId: app.app_id, cardKey, ip, detail: { code, hwid, bound: devices.length } });
        throw new ApiError(code);
      }
      run('UPDATE cards SET last_login_at = ?, last_ip = ?, login_count = login_count + 1 WHERE id = ?', now, ip, card.id);
    }

    const { token } = createSession({
      appId: app.app_id,
      cardKey,
      hwid,
      version: input.version ?? '',
      isTrial: false,
      ip,
      heartbeatInterval: app.heartbeat_interval,
      allowMultiLogin: Boolean(app.allow_multi_login),
      maxDevices: card.max_devices,
    });

    addLog('card_login', { appId: app.app_id, cardKey, ip, detail: { hwid, version: input.version ?? '' } });

    const remainingSeconds = expireAt === null ? null : Math.max(0, Math.floor((expireAt - now) / 1000));
    return {
      token,
      card_key: cardKey,
      card_type: card.card_type,
      is_trial: false,
      expire_at: expireAt,
      remaining_seconds: remainingSeconds,
      points: card.points,
      points_total: card.points_total,
      heartbeat_interval: app.heartbeat_interval,
      vars_version: app.vars_version,
      vars: getVars(app.app_id, false),
      announcements: getActiveAnnouncements(app.app_id),
      update: buildUpdatePayload(app, input.version),
      server_time: now,
    };
  });
}

export function clientTrial(input: { app: AppRow; hwid: string; version?: string; binary_hash?: string; ip: string }) {
  const { app, ip } = input;
  const hwid = input.hwid.trim();
  checkAppAccess(app, input.version, hwid, ip);
  checkIntegrity(app, input.binary_hash, null, hwid, ip);
  if (!app.trial_enabled) throw new ApiError(E.TRIAL_DISABLED);
  if (app.frozen_at !== null) throw new ApiError(E.FROZEN);

  return transaction(() => {
    const now = Date.now();
    let trial = one<TrialRow>('SELECT * FROM trials WHERE app_id = ? AND hwid = ?', app.app_id, hwid);
    if (!trial) {
      // 防止单 IP 刷大量新 HWID 试用（使用真正的本地当日零点时间戳）
      const todayMidnight = new Date(now);
      todayMidnight.setHours(0, 0, 0, 0);
      const dayStart = todayMidnight.getTime();
      const ipTrialsToday = count(
        'SELECT COUNT(*) AS c FROM trials WHERE app_id = ? AND last_ip = ? AND created_at >= ?',
        app.app_id,
        ip,
        dayStart,
      );
      if (ipTrialsToday >= config.trialPerIpPerDay) {
        throw new ApiError(E.RATE_LIMIT, '当前网络今日试用次数已达上限');
      }
      const expireAt = now + app.trial_seconds * 1000;
      run(
        'INSERT INTO trials (app_id, hwid, created_at, expire_at, last_login_at, last_ip, login_count) VALUES (?,?,?,?,?,?,1)',
        app.app_id,
        hwid,
        now,
        expireAt,
        now,
        ip,
      );
      trial = one<TrialRow>('SELECT * FROM trials WHERE app_id = ? AND hwid = ?', app.app_id, hwid)!;
      addLog('trial_start', { appId: app.app_id, ip, detail: { hwid, expire_at: expireAt } });
    } else {
      if (trial.expire_at <= now) throw new ApiError(E.TRIAL_ENDED);
      run('UPDATE trials SET last_login_at = ?, last_ip = ?, login_count = login_count + 1 WHERE id = ?', now, ip, trial.id);
    }

    const { token } = createSession({
      appId: app.app_id,
      cardKey: null,
      hwid,
      version: input.version ?? '',
      isTrial: true,
      ip,
      heartbeatInterval: app.heartbeat_interval,
      allowMultiLogin: Boolean(app.allow_multi_login),
      maxDevices: 1,
    });

    return {
      token,
      card_key: '',
      card_type: '免费试用',
      is_trial: true,
      expire_at: trial.expire_at,
      remaining_seconds: Math.max(0, Math.floor((trial.expire_at - now) / 1000)),
      points: null,
      points_total: null,
      heartbeat_interval: app.heartbeat_interval,
      vars_version: app.vars_version,
      vars: getVars(app.app_id, true),
      announcements: getActiveAnnouncements(app.app_id),
      update: buildUpdatePayload(app, input.version),
      server_time: now,
    };
  });
}

export function clientHeartbeat(input: {
  app: AppRow;
  tokenHash: string;
  cardKey: string | null;
  hwid: string;
  isTrial: boolean;
  varsVersion?: number;
  ip: string;
  preVerified?: { expireAt: number | null; points: number | null; pointsTotal?: number | null };
}) {
  const { app, ip } = input;
  const now = Date.now();
  let expireAt: number | null = null;
  let points: number | null = null;
  let pointsTotal: number | null = null;

  if (input.preVerified) {
    expireAt = input.preVerified.expireAt;
    points = input.preVerified.points;
    pointsTotal = input.preVerified.pointsTotal ?? null;
  } else {
    if (isBlacklisted(app.app_id, 'ip', ip) || isBlacklisted(app.app_id, 'hwid', input.hwid)) {
      addLogSurviving('blacklist_hit', { appId: app.app_id, ip, detail: { hwid: input.hwid } });
      throw new ApiError(E.BLACKLISTED);
    }
    if (app.status === 'disabled') throw new ApiError(E.APP_DISABLED);
    if (app.status === 'maintenance') throw new ApiError(E.APP_MAINTENANCE, app.maintenance_msg || '应用维护中');
    if (app.frozen_at !== null) throw new ApiError(E.FROZEN);

    if (input.isTrial) {
      const trial = one<TrialRow>('SELECT * FROM trials WHERE app_id = ? AND hwid = ?', app.app_id, input.hwid);
      if (!trial || trial.expire_at <= now) throw new ApiError(E.TRIAL_ENDED);
      expireAt = trial.expire_at;
    } else {
      if (!input.cardKey) throw new ApiError(E.SESSION_INVALID);
      const raw = one<CardRow>('SELECT * FROM cards WHERE app_id = ? AND card_key = ?', app.app_id, input.cardKey);
      if (!raw) throw new ApiError(E.CARD_NOT_FOUND);
      const card = maybeAutoUnban(raw, now);
      const denied = denyCode(card, false, now);
      if (denied !== null) throw new ApiError(denied);
      const bound = count('SELECT COUNT(*) AS c FROM card_devices WHERE card_id = ? AND hwid = ?', card.id, input.hwid) > 0;
      if (!bound) throw new ApiError(E.HWID_MISMATCH);
      expireAt = card.expire_at;
      points = card.points;
      pointsTotal = card.points_total;
    }
  }

  touchSession(input.tokenHash, app.heartbeat_interval, ip);
  const varsChanged = input.varsVersion !== undefined && input.varsVersion !== app.vars_version;
  return {
    expire_at: expireAt,
    remaining_seconds: expireAt === null ? null : Math.max(0, Math.floor((expireAt - now) / 1000)),
    points,
    points_total: pointsTotal,
    heartbeat_interval: app.heartbeat_interval,
    vars_version: app.vars_version,
    ...(varsChanged ? { vars: getVars(app.app_id, input.isTrial) } : {}),
    server_time: now,
  };
}

export function clientQueryCard(app: AppRow, cardKey: string, hwid?: string) {
  const raw = one<CardRow>('SELECT * FROM cards WHERE app_id = ? AND card_key = ?', app.app_id, cardKey.trim());
  if (!raw) throw new ApiError(E.CARD_NOT_FOUND);
  const now = Date.now();
  const card = maybeAutoUnban(raw, now);
  const devices = getDevices(card.id);
  const ct = card.card_type_id ? getCardType(card.card_type_id) : undefined;
  const maxUnbinds = effectiveMaxUnbinds(app.max_unbinds, card.extra_unbinds);
  const freeLeft = freeUnbindsLeft(card, ct, now);
  return {
    card_key: card.card_key,
    card_type: card.card_type,
    status: displayStatus(card, app.frozen_at !== null, now),
    duration_seconds: card.duration_seconds,
    activated_at: card.activated_at,
    expire_at: card.expire_at,
    remaining_seconds: displayRemainingSeconds(card, now),
    points: card.points,
    points_total: card.points_total,
    max_devices: card.max_devices,
    bound_devices: devices.length,
    hwid_bound: hwid ? devices.some((d) => d.hwid === hwid.trim()) : false,
    unbind_count: card.unbind_count,
    max_unbinds: maxUnbinds,
    free_unbinds_left: freeLeft,
    unbind_deduct_hours: app.unbind_deduct_hours,
  };
}

export function clientUnbindCard(app: AppRow, cardKey: string, hwid: string, ip: string) {
  const cleanHwid = hwid.trim();
  const cleanKey = cardKey.trim();
  checkAppAccess(app, undefined, cleanHwid, ip, false);

  return transaction(() => {
    const raw = one<CardRow>('SELECT * FROM cards WHERE app_id = ? AND card_key = ?', app.app_id, cleanKey);
    if (!raw) throw new ApiError(E.CARD_NOT_FOUND);
    const now = Date.now();
    const card = maybeAutoUnban(raw, now);
    if (card.status === 'unused') throw new ApiError(E.CARD_NOT_ACTIVATED);
    const denied = denyCode(card, app.frozen_at !== null, now);
    if (denied !== null) throw new ApiError(denied);

    const devices = getDevices(card.id);
    if (devices.length === 0) throw new ApiError(E.BAD_REQUEST, '当前卡密未绑定任何设备');

    const ct = card.card_type_id ? getCardType(card.card_type_id) : undefined;
    const limit = effectiveMaxUnbinds(app.max_unbinds, card.extra_unbinds);
    const plan = planUnbind(card, ct, limit, app.unbind_deduct_hours, now);
    if (plan.overLimit) throw new ApiError(E.UNBIND_LIMIT);

    const nextUnbindCount = plan.free ? card.unbind_count : card.unbind_count + 1;
    run(
      'UPDATE cards SET unbind_count = ?, period_idx = ?, period_free_used = ?, expire_at = ? WHERE id = ?',
      nextUnbindCount,
      plan.periodIdx,
      plan.periodUsed,
      plan.expireAt,
      card.id,
    );

    // 单设备卡解绑全部绑定；多设备卡优先解绑指定 hwid，若不在列表中则解绑最早绑定的设备
    let unboundHwid = cleanHwid;
    if (card.max_devices <= 1) {
      unboundHwid = devices[0]!.hwid;
      run('DELETE FROM card_devices WHERE card_id = ?', card.id);
      kickCard(card.card_key, E.KICKED);
    } else {
      const target = devices.find((d) => d.hwid === cleanHwid) ?? devices[0]!;
      unboundHwid = target.hwid;
      run('DELETE FROM card_devices WHERE id = ?', target.id);
      kickCardDevice(card.card_key, target.hwid, E.KICKED);
    }

    addLog('card_unbind', {
      appId: app.app_id,
      cardKey: card.card_key,
      ip,
      detail: { hwid: unboundHwid, free: plan.free, deduct_hours: plan.deductHours },
    });

    return {
      unbind_count: nextUnbindCount,
      max_unbinds: limit,
      free_unbind: plan.free,
      free_unbinds_left: plan.freeLeft,
      deduct_hours: plan.deductHours,
      expire_at: plan.expireAt,
      remaining_seconds: plan.expireAt === null ? null : Math.max(0, Math.floor((plan.expireAt - now) / 1000)),
    };
  });
}

export function clientConsumePoints(appId: string, cardKey: string, amount: number, reason: string, ip: string) {
  return transaction(() => {
    const r = run(
      'UPDATE cards SET points = points - ? WHERE app_id = ? AND card_key = ? AND points IS NOT NULL AND points >= ?',
      amount,
      appId,
      cardKey,
      amount,
    );
    if (Number(r.changes) === 0) throw new ApiError(E.POINTS_EXHAUSTED);
    const cur = one<{ points: number; points_total: number | null }>('SELECT points, points_total FROM cards WHERE card_key = ?', cardKey)!;
    addLog('points_consume', { appId, cardKey, ip, detail: { amount, reason, remaining: cur.points } });
    return { points: cur.points, points_total: cur.points_total };
  });
}

// ---------- 卡密云端 KV（客户端 + 管理端） ----------

const MAX_CARD_DATA_KEYS = 32;
const MAX_CARD_DATA_VALUE_BYTES = 16 * 1024;

export function getCardDataMap(cardId: number): Record<string, string> {
  const out = Object.create(null) as Record<string, string>;
  for (const r of all<{ key: string; value: string }>('SELECT key, value FROM card_data WHERE card_id = ?', cardId)) {
    out[r.key] = r.value;
  }
  return out;
}

export function setCardDataEntry(
  cardId: number,
  key: string,
  value: string,
  isAdmin: boolean,
  locked?: boolean,
  op?: Operator,
  ip?: string,
): void {
  if (!/^[a-zA-Z0-9_.-]{1,64}$/.test(key)) throw new ApiError(E.BAD_REQUEST, '数据键名不合法');
  if (Buffer.byteLength(value, 'utf8') > MAX_CARD_DATA_VALUE_BYTES) {
    throw new ApiError(E.BAD_REQUEST, '单条云端数据不能超过 16 KB');
  }
  const card = one<Pick<CardRow, 'id' | 'app_id' | 'card_key'>>('SELECT id, app_id, card_key FROM cards WHERE id = ?', cardId);
  if (!card) throw new ApiError(E.CARD_NOT_FOUND, '卡密不存在', undefined, 404);
  const existing = one<CardDataRow>('SELECT * FROM card_data WHERE card_id = ? AND key = ?', cardId, key);
  if (existing) {
    if (!isAdmin && existing.locked) throw new ApiError(E.BAD_REQUEST, '该云端数据已被管理员锁定，客户端不可修改');
    run(
      'UPDATE card_data SET value = ?, locked = ?, updated_at = ? WHERE card_id = ? AND key = ?',
      value,
      isAdmin && locked !== undefined ? (locked ? 1 : 0) : existing.locked,
      Date.now(),
      cardId,
      key,
    );
    if (isAdmin && op) {
      addLog('card_data_set', { appId: card.app_id, cardKey: card.card_key, ip, detail: { key, locked: Boolean(locked ?? existing.locked) }, operator: op });
    }
    return;
  }
  if (!isAdmin && count('SELECT COUNT(*) AS c FROM card_data WHERE card_id = ?', cardId) >= MAX_CARD_DATA_KEYS) {
    throw new ApiError(E.BAD_REQUEST, `单张卡密最多保存 ${MAX_CARD_DATA_KEYS} 条云端数据`);
  }
  run(
    'INSERT INTO card_data (card_id, key, value, locked, updated_at) VALUES (?,?,?,?,?)',
    cardId,
    key,
    value,
    isAdmin && locked ? 1 : 0,
    Date.now(),
  );
  if (isAdmin && op) {
    addLog('card_data_set', { appId: card.app_id, cardKey: card.card_key, ip, detail: { key, locked: Boolean(locked) }, operator: op });
  }
}

export function deleteCardDataEntry(cardId: number, key: string, isAdmin: boolean, op?: Operator, ip?: string): void {
  const existing = one<CardDataRow>('SELECT * FROM card_data WHERE card_id = ? AND key = ?', cardId, key);
  if (!existing) return;
  if (!isAdmin && existing.locked) throw new ApiError(E.BAD_REQUEST, '该云端数据已被管理员锁定，客户端不可删除');
  run('DELETE FROM card_data WHERE card_id = ? AND key = ?', cardId, key);
  if (isAdmin && op) {
    const card = one<Pick<CardRow, 'app_id' | 'card_key'>>('SELECT app_id, card_key FROM cards WHERE id = ?', cardId);
    addLog('card_data_delete', { appId: card?.app_id, cardKey: card?.card_key, ip, detail: { key }, operator: op });
  }
}

// ---------- 试用管理 ----------

export function listTrials(appId: string, q: string | undefined, page: number, pageSize: number) {
  const where: string[] = ['app_id = ?'];
  const params: (string | number)[] = [appId];
  if (q?.trim()) {
    const like = likeArg(q.trim());
    where.push("(hwid LIKE ? ESCAPE '\\' OR last_ip LIKE ? ESCAPE '\\')");
    params.push(like, like);
  }
  const sqlWhere = where.join(' AND ');
  const total = count(`SELECT COUNT(*) AS c FROM trials WHERE ${sqlWhere}`, ...params);
  const items = all<TrialRow>(
    `SELECT * FROM trials WHERE ${sqlWhere} ORDER BY id DESC LIMIT ? OFFSET ?`,
    ...params,
    pageSize,
    (page - 1) * pageSize,
  );
  return { total, items };
}

export function resetTrial(id: number, op: Operator, ip?: string): void {
  const row = one<TrialRow>('SELECT * FROM trials WHERE id = ?', id);
  if (!row) throw new ApiError(E.BAD_REQUEST, '试用记录不存在', undefined, 404);
  kickTrial(row.app_id, row.hwid, E.KICKED);
  run('DELETE FROM trials WHERE id = ?', id);
  addLog('trial_reset', { appId: row.app_id, ip, detail: { hwid: row.hwid }, operator: op });
}

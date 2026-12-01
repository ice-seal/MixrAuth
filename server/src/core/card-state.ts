/**
 * 纯领域状态机（零数据库/IO 依赖）：
 * 版本比较、卡密拒绝优先级、冻结与补时、周期免费解绑与扣时计算。
 */
import type { CardRow, CardTypeRow } from '../db/types.js';
import { E } from '../errors.js';

export type DisplayStatus = 'unused' | 'active' | 'expired' | 'banned' | 'frozen';

/** 比较分段语义版本号（忽略前导 v/V），返回 -1 / 0 / 1 */
export function compareVersion(a: string, b: string): number {
  const pa = a.trim().replace(/^[vV]/, '').split('.').map((x) => parseInt(x, 10) || 0);
  const pb = b.trim().replace(/^[vV]/, '').split('.').map((x) => parseInt(x, 10) || 0);
  const n = Math.max(pa.length, pb.length);
  for (let i = 0; i < n; i++) {
    const va = pa[i] ?? 0;
    const vb = pb[i] ?? 0;
    if (va !== vb) return va < vb ? -1 : 1;
  }
  return 0;
}

/** 校验卡密是否可用；优先级：封禁 > 冻结 > 到期/纯点卡耗尽 > 正常（points_total === 0 标记永久卡附赠点数，扣完不锁卡） */
export function denyCode(
  card: Pick<CardRow, 'status' | 'frozen_by' | 'expire_at'> & { points?: number | null; points_total?: number | null },
  appFrozen: boolean,
  now: number,
): number | null {
  if (card.status === 'banned') return E.CARD_BANNED;
  if (appFrozen || card.frozen_by !== null) return E.FROZEN;
  if (card.status === 'active' && card.expire_at !== null && card.expire_at <= now) return E.CARD_EXPIRED;
  if (
    card.status === 'active' &&
    card.expire_at === null &&
    card.points !== undefined &&
    card.points !== null &&
    card.points <= 0 &&
    card.points_total !== 0
  ) {
    return E.POINTS_EXHAUSTED;
  }
  return null;
}

export function displayStatus(
  card: Pick<CardRow, 'status' | 'frozen_by' | 'expire_at' | 'points'> & { points_total?: number | null },
  appFrozen: boolean,
  now: number,
): DisplayStatus {
  if (card.status === 'banned') return 'banned';
  if (appFrozen || card.frozen_by !== null) return 'frozen';
  if (card.status === 'unused') return 'unused';
  if (card.expire_at === null && card.points !== null && card.points <= 0 && card.points_total !== 0) return 'expired';
  if (card.expire_at !== null && card.expire_at <= now) return 'expired';
  return 'active';
}

export function displayRemainingSeconds(
  card: Pick<CardRow, 'status' | 'frozen_by' | 'frozen_remaining_ms' | 'expire_at'>,
  now: number,
): number | null {
  if (card.status === 'unused') return null;
  if (card.frozen_by !== null && card.frozen_remaining_ms !== null) {
    return Math.max(0, Math.floor(card.frozen_remaining_ms / 1000));
  }
  if (card.expire_at === null) return null;
  return Math.max(0, Math.floor((card.expire_at - now) / 1000));
}

export function expireAtOnActivate(durationSeconds: number | null, now: number): number | null {
  return durationSeconds === null ? null : now + durationSeconds * 1000;
}

export function remainingMsToFreeze(card: Pick<CardRow, 'status' | 'expire_at'>, now: number): number | null {
  if (card.status !== 'active' || card.expire_at === null) return null;
  if (card.expire_at <= now) return null;
  return card.expire_at - now;
}

export function expireAtAfterUnfreeze(
  card: Pick<CardRow, 'frozen_remaining_ms' | 'expire_at'>,
  now: number,
): number | null {
  return card.frozen_remaining_ms !== null ? now + card.frozen_remaining_ms : card.expire_at;
}

export type AddTimePatch =
  | { field: 'frozen_remaining_ms'; value: number }
  | { field: 'duration_seconds'; value: number }
  | { field: 'expire_at'; value: number }
  | null;

export function addTimePatch(
  card: Pick<CardRow, 'status' | 'frozen_by' | 'frozen_remaining_ms' | 'expire_at' | 'duration_seconds'>,
  deltaMs: number,
  now: number,
): AddTimePatch {
  if (card.frozen_by && card.frozen_remaining_ms !== null) {
    return { field: 'frozen_remaining_ms', value: Math.max(0, card.frozen_remaining_ms + deltaMs) };
  }
  if (card.status === 'unused') {
    if (card.duration_seconds === null) return null;
    return { field: 'duration_seconds', value: Math.max(60, card.duration_seconds + Math.round(deltaMs / 1000)) };
  }
  if (card.expire_at === null) return null;
  if (deltaMs < 0 && card.expire_at <= now) {
    return { field: 'expire_at', value: Math.max(0, card.expire_at + deltaMs) };
  }
  return { field: 'expire_at', value: Math.max(card.expire_at, now) + deltaMs };
}

export function effectiveMaxUnbinds(appMaxUnbinds: number, extraUnbinds: number | null | undefined): number {
  if (appMaxUnbinds < 0) return -1;
  return Math.max(0, appMaxUnbinds + (extraUnbinds ?? 0));
}

export function freeUnbindsLeft(
  card: Pick<CardRow, 'activated_at' | 'period_idx' | 'period_free_used'>,
  cardType: Pick<CardTypeRow, 'free_unbinds' | 'free_unbind_period_days'> | undefined,
  now: number,
): number {
  if (!cardType || cardType.free_unbinds <= 0) return 0;
  if (card.activated_at === null) return cardType.free_unbinds;
  // free_unbind_period_days === 0 表示终身累计免费次数（固定 period_idx = 0）
  const idx =
    cardType.free_unbind_period_days > 0
      ? Math.floor((now - card.activated_at) / (cardType.free_unbind_period_days * 86400_000))
      : 0;
  const used = card.period_idx === idx ? card.period_free_used : 0;
  return Math.max(0, cardType.free_unbinds - used);
}

export interface UnbindPlan {
  free: boolean;
  freeLeft: number;
  periodIdx: number | null;
  periodUsed: number;
  overLimit: boolean;
  expireAt: number | null;
  deductHours: number;
}

export function planUnbind(
  card: Pick<CardRow, 'activated_at' | 'period_idx' | 'period_free_used' | 'unbind_count' | 'expire_at'>,
  cardType: Pick<CardTypeRow, 'free_unbinds' | 'free_unbind_period_days'> | undefined,
  limit: number,
  deductHoursCfg: number,
  now: number,
): UnbindPlan {
  let free = false;
  let freeLeft = 0;
  let periodIdx: number | null = card.period_idx;
  let periodUsed = card.period_free_used;
  if (cardType && cardType.free_unbinds > 0 && card.activated_at !== null) {
    const idx =
      cardType.free_unbind_period_days > 0
        ? Math.floor((now - card.activated_at) / (cardType.free_unbind_period_days * 86400_000))
        : 0;
    const used = card.period_idx === idx ? card.period_free_used : 0;
    periodIdx = idx;
    if (used < cardType.free_unbinds) {
      free = true;
      periodUsed = used + 1;
    } else {
      periodUsed = used;
    }
    freeLeft = Math.max(0, cardType.free_unbinds - periodUsed);
  }
  const overLimit = !free && limit >= 0 && card.unbind_count >= limit;
  const deductHours = free || card.expire_at === null || deductHoursCfg <= 0 ? 0 : deductHoursCfg;
  const expireAt =
    deductHours > 0 && card.expire_at !== null
      ? card.expire_at - Math.floor(deductHours * 3600_000)
      : card.expire_at;
  return { free, freeLeft, periodIdx, periodUsed, overLimit, expireAt, deductHours };
}

/** 本地时区自然日序号（用于云函数每卡每日限额按 0 点重置） */
export function localDayIndex(now = Date.now()): number {
  const d = new Date(now);
  return Math.floor(Date.UTC(d.getFullYear(), d.getMonth(), d.getDate()) / 86400_000);
}

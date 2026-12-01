import assert from 'node:assert/strict';
import { describe, it } from 'node:test';
import {
  addTimePatch,
  compareVersion,
  denyCode,
  displayStatus,
  effectiveMaxUnbinds,
  expireAtAfterUnfreeze,
  expireAtOnActivate,
  freeUnbindsLeft,
  planUnbind,
  remainingMsToFreeze,
} from '../../src/core/card-state.js';
import { E } from '../../src/errors.js';

describe('core/card-state 纯状态机', () => {
  it('compareVersion 语义版本比较', () => {
    assert.equal(compareVersion('1.0.0', '1.0.0'), 0);
    assert.equal(compareVersion('v1.2.3', '1.2.3'), 0);
    assert.equal(compareVersion('1.2', '1.2.0'), 0);
    assert.equal(compareVersion('1.2.9', '1.10.0'), -1);
    assert.equal(compareVersion('2.0.0', '1.9.9'), 1);
  });

  it('denyCode 优先级：封禁 > 冻结 > 到期 > 正常', () => {
    const now = 1_700_000_000_000;
    assert.equal(denyCode({ status: 'banned', frozen_by: 'manual', expire_at: now - 1000 }, true, now), E.CARD_BANNED);
    assert.equal(denyCode({ status: 'active', frozen_by: 'manual', expire_at: now - 1000 }, false, now), E.FROZEN);
    assert.equal(denyCode({ status: 'active', frozen_by: null, expire_at: now - 1000 }, true, now), E.FROZEN);
    assert.equal(denyCode({ status: 'active', frozen_by: null, expire_at: now - 1 }, false, now), E.CARD_EXPIRED);
    assert.equal(denyCode({ status: 'active', frozen_by: null, expire_at: now + 60_000 }, false, now), null);
    assert.equal(denyCode({ status: 'unused', frozen_by: null, expire_at: null }, false, now), null);
  });

  it('displayStatus 点卡归零视为 expired', () => {
    const now = 1_700_000_000_000;
    assert.equal(displayStatus({ status: 'active', frozen_by: null, expire_at: null, points: 0 }, false, now), 'expired');
    assert.equal(displayStatus({ status: 'active', frozen_by: null, expire_at: null, points: 5 }, false, now), 'active');
  });

  it('冻结/解冻与补时计算准确', () => {
    const t0 = 1_700_000_000_000;
    const exp = expireAtOnActivate(3600, t0)!;
    assert.equal(exp, t0 + 3_600_000);
    const rem = remainingMsToFreeze({ status: 'active', expire_at: exp }, t0 + 600_000)!;
    assert.equal(rem, 3_000_000);

    // 冻结期间加时 10 分钟
    const pFrozen = addTimePatch(
      { status: 'active', frozen_by: 'manual', frozen_remaining_ms: rem, expire_at: exp, duration_seconds: 3600 },
      600_000,
      t0 + 1_000_000,
    );
    assert.deepEqual(pFrozen, { field: 'frozen_remaining_ms', value: 3_600_000 });

    const resumedExp = expireAtAfterUnfreeze({ frozen_remaining_ms: 3_600_000, expire_at: exp }, t0 + 10_000_000);
    assert.equal(resumedExp, t0 + 13_600_000);
  });

  it('周期免费解绑与扣时计划', () => {
    const t0 = 1_700_000_000_000;
    const day = 86400_000;
    const ct = { free_unbinds: 2, free_unbind_period_days: 30 };

    // 刚激活，剩余 2 次免费解绑
    const card0 = {
      activated_at: t0,
      period_idx: null,
      period_free_used: 0,
      unbind_count: 0,
      expire_at: t0 + 30 * day,
    };
    assert.equal(freeUnbindsLeft(card0, ct, t0 + day), 2);
    const plan1 = planUnbind(card0, ct, effectiveMaxUnbinds(3, 0), 2, t0 + day);
    assert.equal(plan1.free, true);
    assert.equal(plan1.freeLeft, 1);
    assert.equal(plan1.deductHours, 0);
    assert.equal(plan1.expireAt, card0.expire_at);

    // 同周期已用完 2 次免费，第 3 次应扣 2 小时且计入总解绑上限
    const card2 = { ...card0, period_idx: 0, period_free_used: 2, unbind_count: 0 };
    assert.equal(freeUnbindsLeft(card2, ct, t0 + 2 * day), 0);
    const plan3 = planUnbind(card2, ct, 3, 2, t0 + 2 * day);
    assert.equal(plan3.free, false);
    assert.equal(plan3.overLimit, false);
    assert.equal(plan3.deductHours, 2);
    assert.equal(plan3.expireAt, card2.expire_at - 2 * 3600_000);

    // 跨入下一 30 天周期，免费次数自动刷新
    assert.equal(freeUnbindsLeft(card2, ct, t0 + 31 * day), 2);
    const planNextPeriod = planUnbind(card2, ct, 0, 2, t0 + 31 * day);
    assert.equal(planNextPeriod.free, true);
    assert.equal(planNextPeriod.overLimit, false);
    assert.equal(planNextPeriod.deductHours, 0);

    // H7: free_unbind_period_days = 0 表示终身累计免费次数（不再静默失效）
    const ctLifetime = { free_unbinds: 2, free_unbind_period_days: 0 };
    assert.equal(freeUnbindsLeft(card0, ctLifetime, t0 + 100 * day), 2);
    const pLife1 = planUnbind(card0, ctLifetime, 3, 2, t0 + 100 * day);
    assert.equal(pLife1.free, true);
    assert.equal(pLife1.periodIdx, 0);
    assert.equal(pLife1.periodUsed, 1);
    assert.equal(pLife1.freeLeft, 1);
    const cardLifeExhausted = { ...card0, period_idx: 0, period_free_used: 2 };
    assert.equal(freeUnbindsLeft(cardLifeExhausted, ctLifetime, t0 + 500 * day), 0);
  });

  it('H6 & H8 回归：过期卡不冻结、纯点卡归零拦截、混合卡未到期保持 active', () => {
    const now = 1_700_000_000_000;
    // H6: 已过期卡 remainingMsToFreeze 必须返回 null
    assert.equal(remainingMsToFreeze({ status: 'active', expire_at: now - 1000 }, now), null);
    assert.equal(remainingMsToFreeze({ status: 'active', expire_at: now }, now), null);
    // addTimePatch 未激活卡最小钳制 60 秒；已过期卡减时不推进到期时间
    assert.deepEqual(
      addTimePatch({ status: 'unused', frozen_by: null, frozen_remaining_ms: null, expire_at: null, duration_seconds: 120 }, -600_000, now),
      { field: 'duration_seconds', value: 60 },
    );
    assert.deepEqual(
      addTimePatch({ status: 'active', frozen_by: null, frozen_remaining_ms: null, expire_at: now - 5000, duration_seconds: 3600 }, -60_000, now),
      { field: 'expire_at', value: now - 65_000 },
    );
    assert.deepEqual(
      addTimePatch({ status: 'active', frozen_by: null, frozen_remaining_ms: null, expire_at: now - 5000, duration_seconds: 3600 }, 60_000, now),
      { field: 'expire_at', value: now + 60_000 },
    );
    // H8: 纯点卡归零 -> denyCode 返回 POINTS_EXHAUSTED 且 displayStatus 为 expired
    assert.equal(denyCode({ status: 'active', frozen_by: null, expire_at: null, points: 0, points_total: 100 }, false, now), E.POINTS_EXHAUSTED);
    assert.equal(displayStatus({ status: 'active', frozen_by: null, expire_at: null, points: 0, points_total: 100 }, false, now), 'expired');
    assert.equal(denyCode({ status: 'active', frozen_by: null, expire_at: null, points: 0 }, false, now), E.POINTS_EXHAUSTED);
    // 永久卡额外赠点用完（points_total === 0 哨兵）-> 保持 active，不锁卡
    assert.equal(denyCode({ status: 'active', frozen_by: null, expire_at: null, points: 0, points_total: 0 }, false, now), null);
    assert.equal(displayStatus({ status: 'active', frozen_by: null, expire_at: null, points: 0, points_total: 0 }, false, now), 'active');
    // H8: 混合卡（仍有时长但点数为 0）-> denyCode 允许登录且 displayStatus 为 active
    assert.equal(denyCode({ status: 'active', frozen_by: null, expire_at: now + 60_000, points: 0, points_total: 50 }, false, now), null);
    assert.equal(displayStatus({ status: 'active', frozen_by: null, expire_at: now + 60_000, points: 0, points_total: 50 }, false, now), 'active');
  });
});

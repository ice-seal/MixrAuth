/**
 * 云函数管理与调用服务：
 * - 每日调用限额（按本地自然日 0 点重置）；
 * - 点卡按次扣点（执行失败自动原子退回点数）；
 * - 交由 worker/function-pool.ts 的 Worker + 硬化 VM 沙箱执行。
 */
import { all, one, run, transaction } from '../../db/index.js';
import type { CloudFunctionRow } from '../../db/types.js';
import { addLog, addLogSurviving, getVars } from '../../core/audit.js';
import { localDayIndex } from '../../core/card-state.js';
import { ApiError, E } from '../../errors.js';
import { runInWorkerPool } from '../../worker/function-pool.js';

const MAX_PARAMS_BYTES = 64 * 1024;
const MAX_RESULT_BYTES = 256 * 1024;

export interface FunctionContext {
  appId: string;
  cardKey: string;
  cardType: string;
  hwid: string;
  isTrial: boolean;
  expireAt: number | null;
  points: number | null;
  version: string;
  ip: string;
  now: number;
  vars: Record<string, string>;
}

export function listFunctions(appId: string, includeCode: boolean): Partial<CloudFunctionRow>[] {
  const rows = all<CloudFunctionRow>('SELECT * FROM cloud_functions WHERE app_id = ? ORDER BY id DESC', appId);
  if (includeCode) return rows;
  return rows.map(({ code: _code, ...rest }) => rest);
}

export function getFunctionById(id: number): CloudFunctionRow | undefined {
  return one<CloudFunctionRow>('SELECT * FROM cloud_functions WHERE id = ?', id);
}

export function getFunctionByName(appId: string, name: string): CloudFunctionRow | undefined {
  return one<CloudFunctionRow>('SELECT * FROM cloud_functions WHERE app_id = ? AND name = ?', appId, name);
}

export async function executeCode(
  code: string,
  params: unknown,
  ctx: FunctionContext,
  timeoutMs = 1000,
  opts?: { collectLogs?: boolean },
): Promise<{ result: unknown; ms: number; logs?: string[] }> {
  const paramsJson = JSON.stringify(params ?? {});
  if (Buffer.byteLength(paramsJson, 'utf8') > MAX_PARAMS_BYTES) {
    throw new ApiError(E.BAD_REQUEST, '云函数请求参数过大（上限 64 KB）');
  }
  const safeTimeout = Math.max(50, Math.min(5000, Math.floor(timeoutMs || 1000)));
  const out = await runInWorkerPool({
    code,
    paramsJson,
    ctxJson: JSON.stringify(ctx),
    timeoutMs: safeTimeout,
    maxResultBytes: MAX_RESULT_BYTES,
    collectLogs: Boolean(opts?.collectLogs),
  });
  return { result: JSON.parse(out.resultText), ms: out.ms, logs: out.logs };
}

export interface CallFunctionSession {
  appId: string;
  cardKey: string | null;
  cardType: string;
  hwid: string;
  isTrial: boolean;
  expireAt: number | null;
  points: number | null;
  version: string;
  ip: string;
}

export async function callFunction(
  session: CallFunctionSession,
  name: string,
  params: unknown,
): Promise<{ result: unknown; points?: number | null }> {
  const fn = getFunctionByName(session.appId, name);
  if (!fn || !fn.enabled) throw new ApiError(E.FUNC_NOT_FOUND);

  // 客户端参数大小前置校验，避免恶意大包污染云函数 last_error 或白跑事务
  const paramsJson = JSON.stringify(params ?? {});
  if (Buffer.byteLength(paramsJson, 'utf8') > MAX_PARAMS_BYTES) {
    throw new ApiError(E.BAD_REQUEST, '云函数请求参数过大（上限 64 KB）');
  }

  const subject = session.isTrial ? `trial:${session.hwid}` : `card:${session.cardKey}`;
  const day = localDayIndex();
  const cost = fn.cost > 0 ? fn.cost : 0;

  let chargedPoints = false;
  let pointsAfter: number | null = session.points;

  // 预扣每日限额与点数（在同一事务中防并发绕过）
  transaction(() => {
    if (fn.daily_limit > 0) {
      const existing = one<{ n: number }>(
        'SELECT n FROM function_calls WHERE function_id = ? AND subject = ? AND day = ?',
        fn.id,
        subject,
        day,
      );
      if ((existing?.n ?? 0) >= fn.daily_limit) {
        addLogSurviving('func_limit', {
          appId: session.appId,
          cardKey: session.cardKey,
          ip: session.ip,
          detail: { name, daily_limit: fn.daily_limit, hwid: session.hwid },
        });
        throw new ApiError(E.FUNC_LIMIT);
      }
      run(
        `INSERT INTO function_calls (function_id, subject, day, n) VALUES (?,?,?,1)
         ON CONFLICT(function_id, subject, day) DO UPDATE SET n = n + 1`,
        fn.id,
        subject,
        day,
      );
    }
    if (cost > 0) {
      if (session.isTrial || !session.cardKey) {
        throw new ApiError(E.POINTS_EXHAUSTED, '该云函数需正式点卡调用');
      }
      const r = run(
        'UPDATE cards SET points = points - ? WHERE card_key = ? AND points IS NOT NULL AND points >= ?',
        cost,
        session.cardKey,
        cost,
      );
      if (Number(r.changes) === 0) {
        throw new ApiError(E.POINTS_EXHAUSTED);
      }
      chargedPoints = true;
      const cur = one<{ points: number | null }>('SELECT points FROM cards WHERE card_key = ?', session.cardKey);
      pointsAfter = cur?.points ?? null;
    }
  });

  const ctx: FunctionContext = {
    appId: session.appId,
    cardKey: session.cardKey ?? '',
    cardType: session.cardType,
    hwid: session.hwid,
    isTrial: session.isTrial,
    expireAt: session.expireAt,
    points: pointsAfter,
    version: session.version,
    ip: session.ip,
    now: Date.now(),
    vars: getVars(session.appId, session.isTrial),
  };

  try {
    const { result } = await executeCode(fn.code, params, ctx, fn.timeout_ms);
    run(
      'UPDATE cloud_functions SET call_count = call_count + 1, last_called_at = ?, last_error = NULL WHERE id = ?',
      Date.now(),
      fn.id,
    );
    return chargedPoints ? { result, points: pointsAfter } : { result };
  } catch (err) {
    // 失败时退回点数与当日计数，并记录最近一次错误
    transaction(() => {
      if (chargedPoints && session.cardKey) {
        run('UPDATE cards SET points = points + ? WHERE card_key = ? AND points IS NOT NULL', cost, session.cardKey);
      }
      if (fn.daily_limit > 0) {
        run(
          'UPDATE function_calls SET n = MAX(0, n - 1) WHERE function_id = ? AND subject = ? AND day = ?',
          fn.id,
          subject,
          day,
        );
      }
    });
    const msg = err instanceof Error ? err.message : String(err);
    const isTransientQueueErr = err instanceof ApiError && err.code === E.RATE_LIMIT;
    if (!isTransientQueueErr) {
      run('UPDATE cloud_functions SET last_error = ?, last_called_at = ? WHERE id = ?', msg.slice(0, 300), Date.now(), fn.id);
      addLog('func_error', {
        appId: session.appId,
        cardKey: session.cardKey,
        ip: session.ip,
        detail: { name, error: msg.slice(0, 200) },
      });
    }
    throw err;
  }
}

export function pruneFunctionCalls(): number {
  return Number(run('DELETE FROM function_calls WHERE day < ?', localDayIndex() - 2).changes);
}

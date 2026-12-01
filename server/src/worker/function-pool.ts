/**
 * 云函数隔离执行池（node:worker_threads + 硬化 node:vm 双层隔离）：
 * - 独立 Worker 线程执行，不阻塞主事件循环；
 * - V8 resourceLimits 硬限堆内存，OOM 或死循环仅终止当前 Worker 并自动重建；
 * - 懒启动 + 空闲 unref()，无调用时零额外线程开销。
 */
import os from 'node:os';
import { Worker } from 'node:worker_threads';
import { ApiError, E } from '../errors.js';

const WORKER_POOL_SIZE = Math.max(2, Math.min(4, Math.floor((os.availableParallelism?.() ?? 2) / 2) || 2));
const MAX_QUEUE = 256;
const HARD_TIMEOUT_GRACE_MS = 400;
const WORKER_RESOURCE_LIMITS = {
  maxOldGenerationSizeMb: 64,
  maxYoungGenerationSizeMb: 16,
  codeRangeSizeMb: 16,
  stackSizeMb: 4,
} as const;

export interface WorkerJobInput {
  code: string;
  paramsJson: string;
  ctxJson: string;
  timeoutMs: number;
  maxResultBytes: number;
  collectLogs?: boolean;
}

export interface WorkerJobOutput {
  resultText: string;
  ms: number;
  logs?: string[];
}

interface WorkerResponse {
  id: number;
  ok: boolean;
  resultText?: string;
  logs?: string[];
  error?: string;
  ms: number;
}

const WORKER_SOURCE = `'use strict';
const { parentPort } = require('node:worker_threads');
const vm = require('node:vm');
const { types } = require('node:util');
const crypto = require('node:crypto');

const helpers = {
  sha256: (s) => crypto.createHash('sha256').update(String(s), 'utf8').digest('hex'),
  md5: (s) => crypto.createHash('md5').update(String(s), 'utf8').digest('hex'),
  hmacSha256: (key, s) => crypto.createHmac('sha256', String(key)).update(String(s), 'utf8').digest('hex'),
  base64Encode: (s) => Buffer.from(String(s), 'utf8').toString('base64'),
  base64Decode: (s) => Buffer.from(String(s), 'base64').toString('utf8'),
  randomHex: (n) => crypto.randomBytes(Math.max(1, Math.min(64, Number(n) || 16))).toString('hex'),
};
const helperNames = Object.keys(helpers);

function safeThrownMessage(e) {
  if (typeof e === 'string') return e;
  if (e !== null && typeof e === 'object' && !types.isProxy(e) && types.isNativeError(e)) {
    const d = Object.getOwnPropertyDescriptor(e, 'message');
    if (d && typeof d.value === 'string') return d.value;
  }
  return '脚本抛出了异常';
}

parentPort.on('message', (job) => {
  const { id, code, paramsJson, ctxJson, timeoutMs, maxResultBytes, collectLogs } = job;
  const t0 = Date.now();
  try {
    const sandbox = Object.create(null);
    sandbox.__paramsJson = paramsJson;
    sandbox.__ctxJson = ctxJson;
    const context = vm.createContext(sandbox, {
      codeGeneration: { strings: false, wasm: false },
      microtaskMode: 'afterEvaluate',
    });
    const wrap = vm.runInContext(
      \`(() => { 'use strict'; const S = String, E = Error; return (h) => function (a, b) {
         try { return S(h(typeof a === 'number' ? a : S(a), b === undefined ? undefined : S(b))); }
         catch (e) { throw new E('ctx 工具函数调用失败'); }
       }; })()\`,
      context,
    );
    for (const name of helperNames) sandbox['__h_' + name] = wrap(helpers[name]);
    const ctxExpr = \`Object.freeze(Object.assign(JSON.parse(__ctxJson), { \${helperNames.map((n) => \`\${n}: __h_\${n}\`).join(', ')} }))\`;
    const consoleBlock = collectLogs
      ? \`const { __console: console, __getLogBuf } = (() => {
  let buf = '', cnt = 0;
  const sep = String.fromCharCode(30);
  const reSep = new RegExp(sep, 'g');
  const slice = Function.prototype.call.bind(String.prototype.slice);
  const replace = Function.prototype.call.bind(String.prototype.replace);
  function pushLog(level, args) {
    if (cnt >= 30) return;
    let line = level === 'log' ? '' : '[' + level + '] ';
    const n = args.length < 8 ? args.length : 8;
    for (let i = 0; i < n; i++) {
      if (i > 0) line += ' ';
      const v = args[i];
      if (typeof v === 'string') line += v;
      else {
        try { const s = __stringify(v); line += s === undefined ? __S(v) : s; }
        catch (_) { line += '[Object]'; }
      }
    }
    const clean = replace(slice(line, 0, 300), reSep, ' ');
    buf = cnt === 0 ? clean : (buf + sep + clean);
    cnt++;
  }
  return {
    __console: Object.freeze({
      log() { pushLog('log', arguments); },
      info() { pushLog('info', arguments); },
      warn() { pushLog('warn', arguments); },
      error() { pushLog('error', arguments); },
    }),
    __getLogBuf: () => buf,
  };
})();\`
      : \`const __getLogBuf = () => '';
const console = Object.freeze({ log() {}, error() {}, warn() {}, info() {} });\`;
    const source = \`"use strict";
const __stringify = JSON.stringify, __S = String, __E = Error, __Promise = Promise;
\${consoleBlock}
const __params = JSON.parse(__paramsJson);
const __ctx = \${ctxExpr};
\${code}
;(function () {
  const __logs = __getLogBuf();
  try {
    if (typeof main !== 'function') throw new __E('脚本没有定义 main(params, ctx)');
    const r = main(__params, __ctx);
    if (r instanceof __Promise) throw new __E('main 只支持同步返回，不支持 async/Promise');
    const j = __stringify(r === undefined ? null : r);
    const outLogs = __getLogBuf();
    return '1' + outLogs.length + ':' + outLogs + (typeof j === 'string' ? j : 'null');
  } catch (e) {
    let m = '脚本抛出了异常';
    try { m = __S(e !== null && typeof e === 'object' && e.message !== undefined ? e.message : e); } catch (_) {}
    const errLogs = __getLogBuf() || __logs;
    return '0' + errLogs.length + ':' + errLogs + m;
  }
})()\`;
    let value;
    try {
      value = vm.runInContext(source, context, { timeout: timeoutMs, filename: 'cloud-function.js', displayErrors: false });
    } catch (e) {
      const raw = safeThrownMessage(e);
      const msg = raw.includes('Script execution timed out') ? \`执行超时（\${timeoutMs} ms）\` : raw;
      parentPort.postMessage({ id, ok: false, error: '云函数执行出错：' + msg.slice(0, 200), ms: Date.now() - t0 });
      return;
    }
    if (typeof value !== 'string' || (value[0] !== '0' && value[0] !== '1')) {
      parentPort.postMessage({ id, ok: false, error: '云函数没有正常返回', ms: Date.now() - t0 });
      return;
    }
    const colon = value.indexOf(':', 1);
    const logLen = colon > 1 ? Number(value.slice(1, colon)) : -1;
    if (!Number.isInteger(logLen) || logLen < 0 || colon + 1 + logLen > value.length) {
      parentPort.postMessage({ id, ok: false, error: '云函数没有正常返回', ms: Date.now() - t0 });
      return;
    }
    const logStr = logLen > 0 ? value.slice(colon + 1, colon + 1 + logLen) : '';
    const logs = collectLogs ? (logStr ? logStr.split(String.fromCharCode(30)) : []) : undefined;
    const payload = value.slice(colon + 1 + logLen);
    if (value[0] === '0') {
      parentPort.postMessage({ id, ok: false, error: '云函数执行出错：' + payload.slice(0, 200), logs, ms: Date.now() - t0 });
      return;
    }
    if (Buffer.byteLength(payload, 'utf8') > maxResultBytes) {
      parentPort.postMessage({ id, ok: false, error: \`云函数返回值过大（上限 \${maxResultBytes / 1024} KB）\`, logs, ms: Date.now() - t0 });
      return;
    }
    parentPort.postMessage({ id, ok: true, resultText: payload, logs, ms: Date.now() - t0 });
  } catch (e) {
    parentPort.postMessage({ id, ok: false, error: '云函数执行出错：' + safeThrownMessage(e).slice(0, 200), ms: Date.now() - t0 });
  }
});
`;

interface PendingJob {
  id: number;
  input: WorkerJobInput;
  resolve: (out: WorkerJobOutput) => void;
  reject: (err: Error) => void;
  queueTimer?: ReturnType<typeof setTimeout>;
}

interface WorkerSlot {
  worker: Worker;
  active: PendingJob | null;
  hardTimer: ReturnType<typeof setTimeout> | null;
  lastErrorCode: string | null;
  dead: boolean;
}

let nextJobId = 1;
const slots = new Set<WorkerSlot>();
const queue: PendingJob[] = [];

function spawnSlot(): WorkerSlot {
  const worker = new Worker(WORKER_SOURCE, { eval: true, env: {}, resourceLimits: WORKER_RESOURCE_LIMITS });
  worker.unref();
  const slot: WorkerSlot = { worker, active: null, hardTimer: null, lastErrorCode: null, dead: false };
  slots.add(slot);

  const finishActive = (fn: (job: PendingJob) => void) => {
    const job = slot.active;
    slot.active = null;
    if (slot.hardTimer) {
      clearTimeout(slot.hardTimer);
      slot.hardTimer = null;
    }
    if (!slot.dead) worker.unref();
    if (job) fn(job);
  };

  worker.on('message', (msg: WorkerResponse) => {
    if (slot.dead || !slot.active || msg.id !== slot.active.id) return;
    finishActive((job) => {
      if (msg.ok && typeof msg.resultText === 'string') {
        job.resolve({ resultText: msg.resultText, ms: msg.ms, logs: msg.logs });
      } else {
        job.reject(
          new ApiError(
            E.FUNC_ERROR,
            msg.error || '云函数执行出错',
            msg.logs ? { logs: msg.logs } : undefined,
          ),
        );
      }
    });
    pump();
  });

  worker.on('error', (err: Error & { code?: string }) => {
    slot.lastErrorCode = err.code ?? null;
    const isOom = err.code === 'ERR_WORKER_OUT_OF_MEMORY';
    slot.dead = true;
    slots.delete(slot);
    finishActive((job) => {
      job.reject(new ApiError(E.FUNC_ERROR, isOom ? '云函数执行出错：超出内存上限' : '云函数执行出错：执行环境异常退出'));
    });
    pump();
  });

  worker.on('exit', () => {
    slot.dead = true;
    slots.delete(slot);
    finishActive((job) => {
      const isOom = slot.lastErrorCode === 'ERR_WORKER_OUT_OF_MEMORY';
      job.reject(new ApiError(E.FUNC_ERROR, isOom ? '云函数执行出错：超出内存上限' : '云函数执行出错：执行环境意外终止'));
    });
    pump();
  });

  return slot;
}

function dispatch(slot: WorkerSlot, job: PendingJob): void {
  if (job.queueTimer) {
    clearTimeout(job.queueTimer);
    job.queueTimer = undefined;
  }
  slot.active = job;
  slot.worker.ref();
  slot.hardTimer = setTimeout(() => {
    if (slot.dead || slot.active !== job) return;
    slot.dead = true;
    slots.delete(slot);
    slot.active = null;
    slot.hardTimer = null;
    void slot.worker.terminate();
    job.reject(new ApiError(E.FUNC_ERROR, `云函数执行出错：执行超时（${job.input.timeoutMs} ms）`));
    pump();
  }, job.input.timeoutMs + HARD_TIMEOUT_GRACE_MS);
  slot.hardTimer.unref();
  slot.worker.postMessage({ id: job.id, ...job.input });
}

function pump(): void {
  while (queue.length > 0) {
    let idle: WorkerSlot | undefined;
    for (const s of slots) {
      if (!s.dead && !s.active) {
        idle = s;
        break;
      }
    }
    if (!idle) {
      if (slots.size >= WORKER_POOL_SIZE) return;
      idle = spawnSlot();
    }
    dispatch(idle, queue.shift()!);
  }
}

export function runInWorkerPool(input: WorkerJobInput): Promise<WorkerJobOutput> {
  if (queue.length >= MAX_QUEUE) {
    return Promise.reject(new ApiError(E.RATE_LIMIT, '云函数调用过于繁忙，请稍后再试'));
  }
  return new Promise<WorkerJobOutput>((resolve, reject) => {
    const job: PendingJob = { id: nextJobId++, input, resolve, reject };
    job.queueTimer = setTimeout(() => {
      const idx = queue.indexOf(job);
      if (idx >= 0) {
        queue.splice(idx, 1);
        reject(new ApiError(E.RATE_LIMIT, '云函数排队超时，请稍后再试'));
      }
    }, Math.max(input.timeoutMs * 2, 5000));
    job.queueTimer.unref();
    queue.push(job);
    pump();
  });
}

export async function closeFunctionPool(): Promise<void> {
  for (const job of queue.splice(0)) {
    if (job.queueTimer) clearTimeout(job.queueTimer);
    job.reject(new ApiError(E.FUNC_ERROR, '服务端正在关闭'));
  }
  const list = [...slots];
  slots.clear();
  await Promise.allSettled(
    list.map((s) => {
      s.dead = true;
      if (s.hardTimer) clearTimeout(s.hardTimer);
      const inflight = s.active;
      s.active = null;
      if (inflight) {
        inflight.reject(new ApiError(E.FUNC_ERROR, '服务端正在关闭'));
      }
      return s.worker.terminate();
    }),
  );
}

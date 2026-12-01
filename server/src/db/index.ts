/**
 * SQLite 数据库连接与事务封装（Node 22+ 内置 node:sqlite，零原生编译依赖）。
 * 支持嵌套 SAVEPOINT 事务与事务结束后触发的 afterTransaction 钩子（用于防回滚安全日志）。
 */
import fs from 'node:fs';
import { DatabaseSync, type SQLInputValue } from 'node:sqlite';
import { config } from '../config.js';

export const db = new DatabaseSync(config.dbPath);

db.exec('PRAGMA busy_timeout = 5000;');
db.exec('PRAGMA journal_mode = WAL;');
db.exec('PRAGMA synchronous = NORMAL;');
db.exec('PRAGMA foreign_keys = ON;');

export function tightenDataPermissions(): void {
  if (process.platform === 'win32') return;
  for (const suffix of ['', '-wal', '-shm']) {
    try {
      fs.chmodSync(config.dbPath + suffix, 0o600);
    } catch {
      /* 文件可能不存在 */
    }
  }
}

export function one<T = Record<string, unknown>>(sql: string, ...params: SQLInputValue[]): T | undefined {
  return db.prepare(sql).get(...params) as T | undefined;
}

export function all<T = Record<string, unknown>>(sql: string, ...params: SQLInputValue[]): T[] {
  return db.prepare(sql).all(...params) as T[];
}

export function run(sql: string, ...params: SQLInputValue[]): { changes: number | bigint; lastInsertRowid: number | bigint } {
  return db.prepare(sql).run(...params);
}

export function count(sql: string, ...params: SQLInputValue[]): number {
  const row = one<{ c: number }>(sql, ...params);
  return Number(row?.c ?? 0);
}

let txDepth = 0;
let afterQueue: Array<() => void> = [];

/** 事务结束后（无论提交或回滚）执行，用于记录登录被拒/黑名单命中等不可随业务回滚丢失的安全日志 */
export function afterTransaction(fn: () => void): void {
  if (txDepth > 0) afterQueue.push(fn);
  else fn();
}

export function transaction<T>(fn: () => T): T {
  const depth = txDepth;
  const sp = `sp_${depth}`;
  if (depth === 0) db.exec('BEGIN IMMEDIATE');
  else db.exec(`SAVEPOINT ${sp}`);
  txDepth = depth + 1;
  try {
    const result = fn();
    if (depth === 0) db.exec('COMMIT');
    else db.exec(`RELEASE SAVEPOINT ${sp}`);
    txDepth = depth;
    return result;
  } catch (err) {
    txDepth = depth;
    try {
      if (depth === 0) db.exec('ROLLBACK');
      else db.exec(`ROLLBACK TO SAVEPOINT ${sp}; RELEASE SAVEPOINT ${sp}`);
    } catch {
      /* 已回滚 */
    }
    throw err;
  } finally {
    if (txDepth === 0 && afterQueue.length > 0) {
      const hooks = afterQueue.splice(0);
      for (const h of hooks) {
        try {
          h();
        } catch (e) {
          console.error('[afterTransaction]', e);
        }
      }
    }
  }
}

export function likeArg(q: string): string {
  return `%${q.replace(/[\\%_]/g, (m) => '\\' + m)}%`;
}

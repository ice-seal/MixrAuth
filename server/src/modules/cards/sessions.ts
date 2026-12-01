/**
 * 持久化客户端会话管理（SQLite `sessions` 表）：
 * 进程重启不掉线、踢人原因（kicked_code）精确透传、零内存泄露。
 */
import { all, count, likeArg, one, run } from '../../db/index.js';
import type { SessionRow } from '../../db/types.js';
import { randomToken, sha256Hex } from '../../crypto/index.js';
import { ApiError, E } from '../../errors.js';

export function sessionTtlMs(heartbeatIntervalSec: number): number {
  const iv = Math.max(5, Number(heartbeatIntervalSec) || 30);
  return Math.max(180_000, iv * 4 * 1000);
}

export interface CreateSessionInput {
  appId: string;
  cardKey: string | null;
  hwid: string;
  version: string;
  isTrial: boolean;
  ip: string;
  heartbeatInterval: number;
  allowMultiLogin: boolean;
  maxDevices: number;
}

export function createSession(input: CreateSessionInput): { token: string; tokenHash: string; expiresAt: number } {
  const now = Date.now();
  const expiresAt = now + sessionTtlMs(input.heartbeatInterval);
  const token = randomToken(32);
  const tokenHash = sha256Hex(token);

  if (!input.allowMultiLogin) {
    if (input.isTrial) {
      run(
        `UPDATE sessions SET kicked_code = ?
         WHERE app_id = ? AND hwid = ? AND is_trial = 1 AND kicked_code IS NULL AND expires_at > ?`,
        E.KICKED,
        input.appId,
        input.hwid,
        now,
      );
    } else if (input.cardKey) {
      if (input.maxDevices <= 1) {
        run(
          `UPDATE sessions SET kicked_code = ?
           WHERE app_id = ? AND card_key = ? AND kicked_code IS NULL AND expires_at > ?`,
          E.KICKED,
          input.appId,
          input.cardKey,
          now,
        );
      } else {
        run(
          `UPDATE sessions SET kicked_code = ?
           WHERE app_id = ? AND card_key = ? AND hwid = ? AND kicked_code IS NULL AND expires_at > ?`,
          E.KICKED,
          input.appId,
          input.cardKey,
          input.hwid,
          now,
        );
      }
    }
  }

  run(
    `INSERT INTO sessions (token_hash, app_id, card_key, hwid, version, is_trial, ip, kicked_code, created_at, last_seen_at, expires_at)
     VALUES (?,?,?,?,?,?,?,NULL,?,?,?)`,
    tokenHash,
    input.appId,
    input.cardKey,
    input.hwid,
    input.version,
    input.isTrial ? 1 : 0,
    input.ip,
    now,
    now,
    expiresAt,
  );
  return { token, tokenHash, expiresAt };
}

export function authenticateSession(appId: string, token: string): SessionRow {
  const tokenHash = sha256Hex(token);
  const row = one<SessionRow>('SELECT * FROM sessions WHERE token_hash = ? AND app_id = ?', tokenHash, appId);
  if (!row) throw new ApiError(E.SESSION_INVALID);
  if (row.kicked_code !== null) {
    run('DELETE FROM sessions WHERE token_hash = ?', tokenHash);
    throw new ApiError(row.kicked_code);
  }
  if (row.expires_at <= Date.now()) {
    run('DELETE FROM sessions WHERE token_hash = ?', tokenHash);
    throw new ApiError(E.SESSION_INVALID);
  }
  return row;
}

export function touchSession(tokenHash: string, heartbeatInterval: number, ip?: string): number {
  const now = Date.now();
  const expiresAt = now + sessionTtlMs(heartbeatInterval);
  if (ip) {
    run('UPDATE sessions SET last_seen_at = ?, expires_at = ?, ip = ? WHERE token_hash = ?', now, expiresAt, ip, tokenHash);
  } else {
    run('UPDATE sessions SET last_seen_at = ?, expires_at = ? WHERE token_hash = ?', now, expiresAt, tokenHash);
  }
  return expiresAt;
}

export function deleteSession(tokenHash: string): void {
  run('DELETE FROM sessions WHERE token_hash = ?', tokenHash);
}

export function kickCard(cardKey: string, code: number = E.KICKED): number {
  return Number(
    run('UPDATE sessions SET kicked_code = ? WHERE card_key = ? AND kicked_code IS NULL AND expires_at > ?', code, cardKey, Date.now())
      .changes,
  );
}

export function kickCardDevice(cardKey: string, hwid: string, code: number = E.KICKED): number {
  return Number(
    run(
      'UPDATE sessions SET kicked_code = ? WHERE card_key = ? AND hwid = ? AND kicked_code IS NULL AND expires_at > ?',
      code,
      cardKey,
      hwid,
      Date.now(),
    ).changes,
  );
}

export function kickApp(appId: string, code: number = E.KICKED): number {
  return Number(
    run('UPDATE sessions SET kicked_code = ? WHERE app_id = ? AND kicked_code IS NULL AND expires_at > ?', code, appId, Date.now()).changes,
  );
}

export function kickTrial(appId: string, hwid: string, code: number = E.KICKED): number {
  return Number(
    run(
      'UPDATE sessions SET kicked_code = ? WHERE app_id = ? AND hwid = ? AND is_trial = 1 AND kicked_code IS NULL AND expires_at > ?',
      code,
      appId,
      hwid,
      Date.now(),
    ).changes,
  );
}

export function kickByHwid(appId: string | null, hwid: string, code: number = E.BLACKLISTED): number {
  const now = Date.now();
  if (appId) {
    return Number(
      run('UPDATE sessions SET kicked_code = ? WHERE app_id = ? AND hwid = ? AND kicked_code IS NULL AND expires_at > ?', code, appId, hwid, now)
        .changes,
    );
  }
  return Number(
    run('UPDATE sessions SET kicked_code = ? WHERE hwid = ? AND kicked_code IS NULL AND expires_at > ?', code, hwid, now).changes,
  );
}

export function kickByIp(ip: string, appId?: string | null, code: number = E.BLACKLISTED): number {
  const now = Date.now();
  if (appId) {
    return Number(
      run('UPDATE sessions SET kicked_code = ? WHERE app_id = ? AND ip = ? AND kicked_code IS NULL AND expires_at > ?', code, appId, ip, now)
        .changes,
    );
  }
  return Number(
    run('UPDATE sessions SET kicked_code = ? WHERE ip = ? AND kicked_code IS NULL AND expires_at > ?', code, ip, now).changes,
  );
}

export function getActiveSession(tokenHash: string): SessionRow | undefined {
  return one<SessionRow>('SELECT * FROM sessions WHERE token_hash = ? AND kicked_code IS NULL AND expires_at > ?', tokenHash, Date.now());
}

export function kickSession(tokenHash: string, code: number = E.KICKED): number {
  return Number(
    run('UPDATE sessions SET kicked_code = ? WHERE token_hash = ? AND kicked_code IS NULL AND expires_at > ?', code, tokenHash, Date.now())
      .changes,
  );
}

export function isSessionOwnedByAgents(tokenHash: string, ownerAgentIds: number[]): boolean {
  if (ownerAgentIds.length === 0) return false;
  const ph = ownerAgentIds.map(() => '?').join(',');
  return (
    count(
      `SELECT COUNT(*) AS c
       FROM sessions s
       JOIN cards c ON c.card_key = s.card_key
       WHERE s.token_hash = ? AND s.kicked_code IS NULL AND s.expires_at > ? AND c.owner_agent_id IN (${ph})`,
      tokenHash,
      Date.now(),
      ...ownerAgentIds,
    ) > 0
  );
}

export function onlineCount(appId?: string): number {
  const now = Date.now();
  if (appId) {
    return count('SELECT COUNT(*) AS c FROM sessions WHERE app_id = ? AND kicked_code IS NULL AND expires_at > ?', appId, now);
  }
  return count('SELECT COUNT(*) AS c FROM sessions WHERE kicked_code IS NULL AND expires_at > ?', now);
}

export function onlineBreakdown(appId?: string): { total: number; card: number; trial: number } {
  const now = Date.now();
  const row = appId
    ? one<{ total: number; card: number | null; trial: number | null }>(
        `SELECT
           COUNT(*) AS total,
           SUM(CASE WHEN is_trial = 0 THEN 1 ELSE 0 END) AS card,
           SUM(CASE WHEN is_trial = 1 THEN 1 ELSE 0 END) AS trial
         FROM sessions
         WHERE app_id = ? AND kicked_code IS NULL AND expires_at > ?`,
        appId,
        now,
      )
    : one<{ total: number; card: number | null; trial: number | null }>(
        `SELECT
           COUNT(*) AS total,
           SUM(CASE WHEN is_trial = 0 THEN 1 ELSE 0 END) AS card,
           SUM(CASE WHEN is_trial = 1 THEN 1 ELSE 0 END) AS trial
         FROM sessions
         WHERE kicked_code IS NULL AND expires_at > ?`,
        now,
      );
  return {
    total: Number(row?.total ?? 0),
    card: Number(row?.card ?? 0),
    trial: Number(row?.trial ?? 0),
  };
}

export interface SessionListItem extends SessionRow {
  app_name?: string;
  card_type?: string | null;
  owner_name?: string | null;
}

export function listSessions(opts: {
  appId?: string;
  q?: string;
  ownerAgentIds?: number[];
  page: number;
  pageSize: number;
}): { total: number; card_count: number; trial_count: number; items: SessionListItem[] } {
  const now = Date.now();
  const where: string[] = ['s.kicked_code IS NULL', 's.expires_at > ?'];
  const params: (string | number)[] = [now];
  let join = 'LEFT JOIN cards c ON c.card_key = s.card_key LEFT JOIN agents ag ON ag.id = c.owner_agent_id LEFT JOIN apps ap ON ap.app_id = s.app_id';
  if (opts.appId) {
    where.push('s.app_id = ?');
    params.push(opts.appId);
  }
  if (opts.ownerAgentIds) {
    if (opts.ownerAgentIds.length === 0) return { total: 0, card_count: 0, trial_count: 0, items: [] };
    join = 'JOIN cards c ON c.card_key = s.card_key LEFT JOIN agents ag ON ag.id = c.owner_agent_id LEFT JOIN apps ap ON ap.app_id = s.app_id';
    where.push(`c.owner_agent_id IN (${opts.ownerAgentIds.map(() => '?').join(',')})`);
    params.push(...opts.ownerAgentIds);
  }
  if (opts.q?.trim()) {
    const like = likeArg(opts.q.trim());
    where.push("(s.card_key LIKE ? ESCAPE '\\' OR s.hwid LIKE ? ESCAPE '\\' OR s.ip LIKE ? ESCAPE '\\')");
    params.push(like, like, like);
  }
  const sqlWhere = where.join(' AND ');
  const agg = one<{ total: number; card_count: number | null; trial_count: number | null }>(
    `SELECT
       COUNT(*) AS total,
       SUM(CASE WHEN s.is_trial = 0 THEN 1 ELSE 0 END) AS card_count,
       SUM(CASE WHEN s.is_trial = 1 THEN 1 ELSE 0 END) AS trial_count
     FROM sessions s ${join} WHERE ${sqlWhere}`,
    ...params,
  );
  const total = Number(agg?.total ?? 0);
  const card_count = Number(agg?.card_count ?? 0);
  const trial_count = Number(agg?.trial_count ?? 0);
  const offset = (opts.page - 1) * opts.pageSize;
  const items = all<SessionListItem>(
    `SELECT s.*, COALESCE(ap.name, s.app_id) AS app_name, c.card_type, ag.username AS owner_name
     FROM sessions s ${join}
     WHERE ${sqlWhere}
     ORDER BY s.last_seen_at DESC LIMIT ? OFFSET ?`,
    ...params,
    opts.pageSize,
    offset,
  );
  return { total, card_count, trial_count, items };
}

export function sweepSessions(now = Date.now()): number {
  const kickedCutoff = now - 15 * 60_000;
  return Number(
    run(
      'DELETE FROM sessions WHERE (kicked_code IS NULL AND expires_at <= ?) OR (kicked_code IS NOT NULL AND expires_at <= ? AND last_seen_at < ?)',
      now,
      now,
      kickedCutoff,
    ).changes,
  );
}

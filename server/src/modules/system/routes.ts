/**
 * 系统与平台级统一控制台路由（/console/api/*）：
 * 角色自适应仪表盘、风控事件、管理员、黑白名单、审计日志、系统设置、单库热备份。
 */
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import type { FastifyInstance } from 'fastify';
import { z } from 'zod';
import { config } from '../../config.js';
import { all, count, db, likeArg, one, run, transaction } from '../../db/index.js';
import { getSystemSettings, updateSystemSettings } from '../../db/settings.js';
import type { AdminRow, BlacklistRow, LogRow } from '../../db/types.js';
import {
  addLog,
  getActiveAgentNotices,
  getApp,
  getCard,
  invalidateWhitelistCache,
  RISK_ACTIONS,
  RISK_ACTIONS_SQL,
  resolveRiskLogsByCard,
  resolveRiskLogsByTarget,
  setRiskLogResolution,
} from '../../core/audit.js';
import { hashPasswordAsync } from '../../crypto/index.js';
import { ApiError, E } from '../../errors.js';
import { getDirectChildrenCount, getSubtreeIds } from '../agents/service.js';
import { requireConsole } from '../auth/index.js';
import { kickByHwid, kickByIp, kickCard, onlineBreakdown } from '../cards/sessions.js';
import { csvCell, idParam, nullableTs, ok, opOf, paging, parseOr400 } from '../shared.js';

const createAdminSchema = z.object({
  username: z.string().trim().regex(/^[a-zA-Z0-9_.-]{3,32}$/, '用户名仅允许 3-32 位字母、数字或 _ . -'),
  password: z.string().min(8, '密码至少 8 位').max(128),
  role: z.enum(['super_admin', 'admin', 'viewer']).default('admin'),
});

const updateAdminSchema = z.object({
  password: z.string().min(8).max(128).optional(),
  role: z.enum(['super_admin', 'admin', 'viewer']).optional(),
});

const blacklistSchema = z.object({
  app_id: z.string().trim().nullable().optional(),
  list: z.enum(['black', 'white']).default('black'),
  type: z.enum(['ip', 'hwid']),
  value: z.string().trim().min(1, '请输入 IP 或设备码').max(128),
  note: z.string().max(200).optional(),
  expire_at: nullableTs.optional(),
});

const settingsSchema = z.object({
  brand_name: z.string().trim().min(1, '品牌名不能为空').max(40, '品牌名最多 40 个字符').optional(),
  site_url: z.string().max(256).optional(),
  login_captcha: z.enum(['off', 'auto', 'always']).optional(),
  log_retention_days: z.number().int().min(0).max(3650).optional(),
  log_retention_op_days: z.number().int().min(0).max(3650).optional(),
});

const logsCleanupSchema = z.object({
  category: z.enum(['all', 'audit', 'client', 'risk']).optional(),
  app_id: z.string().trim().max(64).optional(),
  operator_type: z.enum(['admin', 'agent', 'system', 'client']).optional(),
  action: z.string().trim().max(64).optional(),
  status: z.enum(['open', 'resolved', 'ignored', 'disposed']).optional(),
  q: z.string().trim().max(128).optional(),
  start_at: z.number().int().positive().optional(),
  end_at: z.number().int().positive().optional(),
  older_than_days: z.number().int().min(0).max(3650).default(30),
  resolved_only: z.boolean().optional(),
  resolved_integrity_only: z.boolean().optional(),
  ids: z.array(z.number().int().positive()).min(1).max(500).optional(),
  dry_run: z.boolean().optional(),
});

const resolveRiskSchema = z.object({
  action: z.enum(['resolve', 'ignore', 'reopen', 'ban_card', 'blacklist_hwid', 'blacklist_ip']),
});

export function registerSystemRoutes(app: FastifyInstance): void {
  // ---------- 角色自适应仪表盘总览 ----------
  app.get('/console/api/dashboard', { preHandler: requireConsole('dashboard:view') }, async (req, reply) => {
    const principal = req.principal!;

    if (principal.kind === 'agent') {
      const ag = principal.agent!;
      const ids = getSubtreeIds(ag);
      const placeholders = ids.map(() => '?').join(',');
      const totalCards = count(`SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${placeholders})`, ...ids);
      const activeCards = count(
        `SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${placeholders}) AND activated_at IS NOT NULL`,
        ...ids,
      );
      const unusedCards = count(
        `SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${placeholders}) AND activated_at IS NULL`,
        ...ids,
      );
      const todayStart = new Date();
      todayStart.setHours(0, 0, 0, 0);
      const todayMs = todayStart.getTime();
      const todayCards = count(
        `SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${placeholders}) AND created_at >= ?`,
        ...ids,
        todayMs,
      );
      const todayActivated = count(
        `SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${placeholders}) AND activated_at IS NOT NULL AND activated_at >= ?`,
        ...ids,
        todayMs,
      );
      return ok(reply, {
        kind: 'agent',
        balance: ag.balance,
        level: ag.level,
        max_sub_agents: ag.max_sub_agents,
        sub_agent_count: getDirectChildrenCount(ag.id),
        total_cards: totalCards,
        active_cards: activeCards,
        unused_cards: unusedCards,
        today_cards: todayCards,
        today_activated: todayActivated,
        notices: getActiveAgentNotices(),
      });
    }

    const appId = ((req.query ?? {}) as { app_id?: string }).app_id || undefined;
    const now = Date.now();
    const todayStart = new Date();
    todayStart.setHours(0, 0, 0, 0);
    const t0 = todayStart.getTime();
    const whereApp = appId ? ' AND app_id = ?' : '';
    const appArg = appId ? [appId] : [];

    const whereCardApp = appId ? ' AND c.app_id = ?' : '';
    const totalApps = count('SELECT COUNT(*) AS c FROM apps');
    const totalCards = count(`SELECT COUNT(*) AS c FROM cards WHERE 1=1${whereApp}`, ...appArg);
    const activeCards = count(
      `SELECT COUNT(*) AS c FROM cards c JOIN apps a ON a.app_id = c.app_id
       WHERE c.status = 'active' AND c.frozen_by IS NULL AND a.frozen_at IS NULL
         AND (c.expire_at IS NULL OR c.expire_at > ?)
         AND NOT (c.expire_at IS NULL AND c.points IS NOT NULL AND c.points <= 0 AND COALESCE(c.points_total, -1) != 0)${whereCardApp}`,
      now,
      ...appArg,
    );
    const unusedCards = count(
      `SELECT COUNT(*) AS c FROM cards c JOIN apps a ON a.app_id = c.app_id
       WHERE c.status = 'unused' AND c.frozen_by IS NULL AND a.frozen_at IS NULL${whereCardApp}`,
      ...appArg,
    );
    const bannedCards = count(
      `SELECT COUNT(*) AS c FROM cards WHERE status = 'banned' AND (ban_until IS NULL OR ban_until > ?)${whereApp}`,
      now,
      ...appArg,
    );
    const frozenCards = count(
      `SELECT COUNT(*) AS c FROM cards c JOIN apps a ON a.app_id = c.app_id
       WHERE c.status != 'banned' AND (c.frozen_by IS NOT NULL OR a.frozen_at IS NOT NULL)${whereCardApp}`,
      ...appArg,
    );
    const expiredCards = Math.max(0, totalCards - activeCards - unusedCards - bannedCards - frozenCards);
    const todayActivations = count(`SELECT COUNT(*) AS c FROM cards WHERE activated_at >= ?${whereApp}`, t0, ...appArg);
    const totalAgents = count("SELECT COUNT(*) AS c FROM agents WHERE status != 'deleted'");
    const onlineStats = onlineBreakdown(appId);
    const online = onlineStats.total;
    const riskToday = count(
      `SELECT COUNT(*) AS c FROM logs WHERE action IN ('client_warn','client_report','integrity_fail','blacklist_hit','func_limit','card_type_limit') AND created_at >= ?${whereApp}`,
      t0,
      ...appArg,
    );
    const weekStart = t0 - 6 * 86400_000;
    const risk7d = count(
      `SELECT COUNT(*) AS c FROM logs WHERE action IN ('client_warn','client_report','integrity_fail','blacklist_hit','func_limit','card_type_limit') AND created_at >= ?${whereApp}`,
      weekStart,
      ...appArg,
    );
    const expiring7d = count(
      `SELECT COUNT(*) AS c FROM cards c JOIN apps a ON a.app_id = c.app_id
       WHERE c.status = 'active' AND c.frozen_by IS NULL AND a.frozen_at IS NULL
         AND c.expire_at IS NOT NULL AND c.expire_at > ? AND c.expire_at <= ?${whereCardApp}`,
      now,
      now + 7 * 86400_000,
      ...appArg,
    );

    const trend: Array<{ date: string; activations: number; logins: number }> = [];
    for (let i = 6; i >= 0; i--) {
      const d = new Date(t0 - i * 86400_000);
      const start = d.getTime();
      const end = start + 86400_000;
      const label = `${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`;
      const activations = count(`SELECT COUNT(*) AS c FROM cards WHERE activated_at >= ? AND activated_at < ?${whereApp}`, start, end, ...appArg);
      const logins = count(
        `SELECT COUNT(*) AS c FROM logs WHERE action = 'card_login' AND created_at >= ? AND created_at < ?${whereApp}`,
        start,
        end,
        ...appArg,
      );
      trend.push({ date: label, activations, logins });
    }
    const todayLogins = trend[trend.length - 1]?.logins ?? 0;

    const ctWhere = appId ? ' WHERE ct.app_id = ?' : '';
    const rawCtStats = all<{
      id: number;
      app_id: string;
      name: string;
      duration_seconds: number | null;
      points: number;
      price: number;
      enabled: number;
      total: number;
      active: number | null;
      unused: number | null;
      frozen: number | null;
      banned: number | null;
    }>(
      `SELECT
         ct.id, ct.app_id, ct.name, ct.duration_seconds, ct.points, ct.price, ct.enabled,
         COUNT(c.id) AS total,
         SUM(CASE WHEN c.id IS NOT NULL AND c.status = 'active' AND c.frozen_by IS NULL AND a.frozen_at IS NULL AND (c.expire_at IS NULL OR c.expire_at > ?) AND NOT (c.expire_at IS NULL AND c.points IS NOT NULL AND c.points <= 0 AND COALESCE(c.points_total, -1) != 0) THEN 1 ELSE 0 END) AS active,
         SUM(CASE WHEN c.id IS NOT NULL AND c.status = 'unused' AND c.frozen_by IS NULL AND a.frozen_at IS NULL THEN 1 ELSE 0 END) AS unused,
         SUM(CASE WHEN c.id IS NOT NULL AND c.status != 'banned' AND (c.frozen_by IS NOT NULL OR a.frozen_at IS NOT NULL) THEN 1 ELSE 0 END) AS frozen,
         SUM(CASE WHEN c.id IS NOT NULL AND c.status = 'banned' AND (c.ban_until IS NULL OR c.ban_until > ?) THEN 1 ELSE 0 END) AS banned
       FROM card_types ct
       JOIN apps a ON a.app_id = ct.app_id
       LEFT JOIN cards c ON c.card_type_id = ct.id
       ${ctWhere}
       GROUP BY ct.id
       ORDER BY ct.sort ASC, ct.id ASC`,
      now,
      now,
      ...appArg,
    );
    const cardTypeStats = rawCtStats.map((r) => {
      const total = Number(r.total ?? 0);
      const active = Number(r.active ?? 0);
      const unused = Number(r.unused ?? 0);
      const frozen = Number(r.frozen ?? 0);
      const banned = Number(r.banned ?? 0);
      const expired = Math.max(0, total - active - unused - frozen - banned);
      return {
        id: r.id,
        app_id: r.app_id,
        name: r.name,
        duration_seconds: r.duration_seconds,
        points: r.points,
        price: r.price,
        enabled: Boolean(r.enabled),
        total,
        active,
        unused,
        frozen,
        banned,
        expired,
      };
    });

    const recentLogs = appId
      ? all<LogRow>('SELECT * FROM logs WHERE app_id = ? OR app_id IS NULL ORDER BY id DESC LIMIT 12', appId)
      : all<LogRow>('SELECT * FROM logs ORDER BY id DESC LIMIT 12');

    const riskOpen = count(
      `SELECT COUNT(*) AS c FROM logs WHERE action IN (${RISK_ACTIONS_SQL}) AND resolution = ''${whereApp}`,
      ...appArg,
    );

    return ok(reply, {
      kind: 'admin',
      version: config.version,
      totals: {
        apps: totalApps,
        cards: totalCards,
        active: activeCards,
        unused: unusedCards,
        expired: expiredCards,
        banned: bannedCards,
        frozen: frozenCards,
        online,
        online_card: onlineStats.card,
        online_trial: onlineStats.trial,
        today_activations: todayActivations,
        today_logins: todayLogins,
        expiring_7d: expiring7d,
        agents: totalAgents,
        risk_today: riskToday,
        risk_7d: risk7d,
        risk_open: riskOpen,
      },
      trend,
      card_type_stats: cardTypeStats,
      recent_logs: recentLogs,
    });
  });

  // ---------- 风控风险事件（含状态筛选、待处理/已处置统计与精确 7 日按日全量聚合） ----------
  app.get('/console/api/risk-events', { preHandler: requireConsole('security:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    const baseWhere = [`action IN (${RISK_ACTIONS_SQL})`];
    const baseParams: (string | number)[] = [];
    if (q.app_id) {
      baseWhere.push('app_id = ?');
      baseParams.push(q.app_id);
    }
    const baseSql = baseWhere.join(' AND ');
    const openCount = count(`SELECT COUNT(*) AS c FROM logs WHERE ${baseSql} AND resolution = ''`, ...baseParams);
    const resolvedCount = count(`SELECT COUNT(*) AS c FROM logs WHERE ${baseSql} AND resolution != ''`, ...baseParams);

    const listWhere = [...baseWhere];
    if (q.status === 'open') listWhere.push("resolution = ''");
    else if (q.status === 'resolved') listWhere.push("resolution != ''");
    const listSql = listWhere.join(' AND ');

    const total = count(`SELECT COUNT(*) AS c FROM logs WHERE ${listSql}`, ...baseParams);
    const items = all<LogRow>(
      `SELECT * FROM logs WHERE ${listSql} ORDER BY id DESC LIMIT ? OFFSET ?`,
      ...baseParams,
      p.pageSize,
      p.offset,
    );

    const todayStart = new Date();
    todayStart.setHours(0, 0, 0, 0);
    const t0 = todayStart.getTime();
    const daily: Array<{ date: string; count: number }> = [];
    for (let i = 6; i >= 0; i--) {
      const d = new Date(t0 - i * 86400_000);
      const start = d.getTime();
      const end = start + 86400_000;
      const label = `${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`;
      const c = count(`SELECT COUNT(*) AS c FROM logs WHERE ${baseSql} AND created_at >= ? AND created_at < ?`, ...baseParams, start, end);
      daily.push({ date: label, count: c });
    }
    return ok(reply, { total, open_count: openCount, resolved_count: resolvedCount, items, daily });
  });

  // ---------- 风控事件统一处置入口（手动确认 / 忽略 / 重开 / 一键封卡 / 拉黑设备 / 拉黑 IP） ----------
  app.post('/console/api/risk-events/:id/resolve', { preHandler: requireConsole('security:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '事件 ID');
    const body = parseOr400(resolveRiskSchema, req.body ?? {});
    const row = one<LogRow>('SELECT * FROM logs WHERE id = ?', id);
    if (!row) throw new ApiError(E.BAD_REQUEST, '风控事件不存在', undefined, 404);
    if (!(RISK_ACTIONS as readonly string[]).includes(row.action)) {
      throw new ApiError(E.BAD_REQUEST, '仅支持对风控拦截类事件执行处置操作');
    }

    const op = opOf(req);
    let parsedDetail: Record<string, unknown> = {};
    try {
      const obj = row.detail ? JSON.parse(row.detail) : null;
      if (obj && typeof obj === 'object' && !Array.isArray(obj)) parsedDetail = obj as Record<string, unknown>;
    } catch {
      /* ignore */
    }

    if (body.action === 'resolve') {
      setRiskLogResolution(id, 'resolved', 'manual', op);
      return ok(reply, { event: one<LogRow>('SELECT * FROM logs WHERE id = ?', id)!, resolved_events: 1 });
    }
    if (body.action === 'ignore') {
      setRiskLogResolution(id, 'ignored', 'ignore', op);
      return ok(reply, { event: one<LogRow>('SELECT * FROM logs WHERE id = ?', id)!, resolved_events: 1 });
    }
    if (body.action === 'reopen') {
      setRiskLogResolution(id, '', '', op);
      return ok(reply, { event: one<LogRow>('SELECT * FROM logs WHERE id = ?', id)!, resolved_events: 0 });
    }

    if (body.action === 'ban_card') {
      if (!req.principal!.permSet.has('cards:ban')) {
        throw new ApiError(E.BAD_REQUEST, '当前账号无封禁卡密权限', undefined, 403);
      }
      if (!row.card_key) throw new ApiError(E.BAD_REQUEST, '该事件未关联卡密，无法封禁');
      const card = getCard(row.card_key);
      if (!card) throw new ApiError(E.CARD_NOT_FOUND, '关联卡密不存在', undefined, 404);

      const resolvedEvents = transaction(() => {
        const opTag = `admin:${req.principal!.id}`;
        run(
          `UPDATE cards SET status = 'banned', ban_until = NULL, banned_by = ?, ban_reason = ?, ban_freeze = 0,
            frozen_by = NULL, frozen_at = NULL, frozen_remaining_ms = NULL, frozen_op = NULL
           WHERE id = ?`,
          opTag,
          `风控事件 #${row.id} 处置封禁`,
          card.id,
        );
        kickCard(card.card_key, E.CARD_BANNED);
        const n = resolveRiskLogsByCard(card.app_id, card.card_key, 'ban_card', op);
        if (one<LogRow>('SELECT * FROM logs WHERE id = ?', id)?.resolution === '') {
          setRiskLogResolution(id, 'resolved', 'ban_card', op);
        }
        addLog('cards_batch_ban', {
          appId: card.app_id,
          cardKey: card.card_key,
          ip: req.ip,
          detail: { affected: 1, reason: `风控事件 #${row.id} 处置封禁` },
          operator: op,
        });
        return Math.max(n, 1);
      });
      return ok(reply, { event: one<LogRow>('SELECT * FROM logs WHERE id = ?', id)!, resolved_events: resolvedEvents });
    }

    if (body.action === 'blacklist_hwid' || body.action === 'blacklist_ip') {
      const targetType = body.action === 'blacklist_hwid' ? 'hwid' : 'ip';
      const targetValue = targetType === 'hwid' ? String(parsedDetail.hwid ?? '').trim() : String(row.ip ?? '').trim();
      if (!targetValue) {
        throw new ApiError(E.BAD_REQUEST, targetType === 'hwid' ? '该事件未记录设备码 (HWID)' : '该事件未记录来源 IP');
      }
      const appId = row.app_id || null;
      const now = Date.now();
      const resolvedEvents = transaction(() => {
        const exists = appId
          ? one('SELECT id FROM blacklist WHERE app_id = ? AND list = \'black\' AND type = ? AND value = ?', appId, targetType, targetValue)
          : one('SELECT id FROM blacklist WHERE app_id IS NULL AND list = \'black\' AND type = ? AND value = ?', targetType, targetValue);
        if (!exists) {
          run(
            'INSERT INTO blacklist (app_id, list, type, value, note, expire_at, created_at) VALUES (?,?,?,?,?,?,?)',
            appId,
            'black',
            targetType,
            targetValue,
            `由风控事件 #${row.id} 拉黑`,
            null,
            now,
          );
          addLog('blacklist_add', {
            appId,
            ip: req.ip,
            detail: { list: 'black', type: targetType, value: targetValue, note: `由风控事件 #${row.id} 拉黑` },
            operator: op,
          });
        }
        invalidateWhitelistCache();
        if (targetType === 'hwid') kickByHwid(appId, targetValue, E.BLACKLISTED);
        else kickByIp(targetValue, appId, E.BLACKLISTED);

        const resAction = targetType === 'hwid' ? 'blacklist_hwid' : 'blacklist_ip';
        const n = resolveRiskLogsByTarget(appId, targetType, targetValue, resAction, op);
        if (one<LogRow>('SELECT * FROM logs WHERE id = ?', id)?.resolution === '') {
          setRiskLogResolution(id, 'resolved', resAction, op);
        }
        return Math.max(n, 1);
      });
      return ok(reply, { event: one<LogRow>('SELECT * FROM logs WHERE id = ?', id)!, resolved_events: resolvedEvents });
    }

    throw new ApiError(E.BAD_REQUEST, '不支持的处置动作');
  });

  // ---------- 管理员管理（super_admin） ----------
  app.get('/console/api/admins', { preHandler: requireConsole('admins:manage') }, async (_req, reply) => {
    const rows = all<AdminRow>('SELECT id, username, role, last_login_at, created_at FROM admins ORDER BY id ASC');
    return ok(reply, rows);
  });

  app.post('/console/api/admins', { preHandler: requireConsole('admins:manage') }, async (req, reply) => {
    const body = parseOr400(createAdminSchema, req.body);
    const passHash = await hashPasswordAsync(body.password);
    const now = Date.now();
    const id = transaction(() => {
      if (one('SELECT id FROM admins WHERE username = ?', body.username)) {
        throw new ApiError(E.BAD_REQUEST, `管理员 "${body.username}" 已存在`);
      }
      if (one("SELECT id FROM agents WHERE username = ? AND status != 'deleted'", body.username)) {
        throw new ApiError(E.BAD_REQUEST, `用户名 "${body.username}" 已被代理账号占用`);
      }
      const r = run(
        'INSERT INTO admins (username, pass_hash, role, created_at) VALUES (?,?,?,?)',
        body.username,
        passHash,
        body.role,
        now,
      );
      const newId = Number(r.lastInsertRowid);
      addLog('admin_create', { ip: req.ip, detail: { username: body.username, role: body.role }, operator: opOf(req) });
      return newId;
    });
    return ok(reply, { id, username: body.username, role: body.role, created_at: now });
  });

  app.put('/console/api/admins/:id', { preHandler: requireConsole('admins:manage') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '管理员 ID');
    const body = parseOr400(updateAdminSchema, req.body);
    const passHash = body.password ? await hashPasswordAsync(body.password) : null;
    const now = Date.now();
    transaction(() => {
      const cur = one<AdminRow>('SELECT * FROM admins WHERE id = ?', id);
      if (!cur) throw new ApiError(E.BAD_REQUEST, '管理员不存在', undefined, 404);
      if (id === req.principal!.id && body.role && body.role !== cur.role) {
        throw new ApiError(E.BAD_REQUEST, '不能修改当前登录账号自身的角色');
      }
      if (cur.role === 'super_admin' && body.role && body.role !== 'super_admin') {
        if (count("SELECT COUNT(*) AS c FROM admins WHERE role = 'super_admin'") <= 1) {
          throw new ApiError(E.BAD_REQUEST, '至少保留一名超级管理员');
        }
      }
      if (passHash) {
        run(
          'UPDATE admins SET role = ?, pass_hash = ?, pass_changed_at = ? WHERE id = ?',
          body.role ?? cur.role,
          passHash,
          now,
          id,
        );
      } else if (body.role) {
        run('UPDATE admins SET role = ? WHERE id = ?', body.role, id);
      }
      addLog('admin_update', { ip: req.ip, detail: { id, role: body.role, reset_pass: Boolean(passHash) }, operator: opOf(req) });
    });
    return ok(reply, one('SELECT id, username, role, last_login_at, created_at FROM admins WHERE id = ?', id));
  });

  app.delete('/console/api/admins/:id', { preHandler: requireConsole('admins:manage') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '管理员 ID');
    if (id === req.principal!.id) throw new ApiError(E.BAD_REQUEST, '不能删除当前登录账号');
    transaction(() => {
      const cur = one<AdminRow>('SELECT * FROM admins WHERE id = ?', id);
      if (!cur) throw new ApiError(E.BAD_REQUEST, '管理员不存在', undefined, 404);
      if (cur.role === 'super_admin' && count("SELECT COUNT(*) AS c FROM admins WHERE role = 'super_admin'") <= 1) {
        throw new ApiError(E.BAD_REQUEST, '至少保留一名超级管理员');
      }
      run('DELETE FROM admins WHERE id = ?', id);
      addLog('admin_delete', { ip: req.ip, detail: { id, username: cur.username }, operator: opOf(req) });
    });
    return ok(reply, { deleted: true });
  });

  // ---------- 黑白名单 ----------
  app.get('/console/api/blacklist', { preHandler: requireConsole('security:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    const now = Date.now();
    const where: string[] = [];
    const params: (string | number)[] = [];
    if (q.include_expired !== '1') {
      where.push('(expire_at IS NULL OR expire_at > ?)');
      params.push(now);
    }
    if (q.app_id === '__global__') {
      where.push('app_id IS NULL');
    } else if (q.app_id) {
      where.push('(app_id IS NULL OR app_id = ?)');
      params.push(q.app_id);
    }
    if (q.list === 'black' || q.list === 'white') {
      where.push('list = ?');
      params.push(q.list);
    }
    if (q.type === 'ip' || q.type === 'hwid') {
      where.push('type = ?');
      params.push(q.type);
    }
    if (q.q?.trim()) {
      const like = likeArg(q.q.trim());
      where.push("(value LIKE ? ESCAPE '\\' OR note LIKE ? ESCAPE '\\')");
      params.push(like, like);
    }
    const sqlWhere = where.length > 0 ? where.join(' AND ') : '1=1';
    const total = count(`SELECT COUNT(*) AS c FROM blacklist WHERE ${sqlWhere}`, ...params);
    const items = all<BlacklistRow>(
      `SELECT * FROM blacklist WHERE ${sqlWhere} ORDER BY id DESC LIMIT ? OFFSET ?`,
      ...params,
      p.pageSize,
      p.offset,
    );
    return ok(reply, { total, items });
  });

  app.post('/console/api/blacklist', { preHandler: requireConsole('security:write') }, async (req, reply) => {
    const body = parseOr400(blacklistSchema, req.body);
    const appId = body.app_id || null;
    if (appId && !getApp(appId)) {
      throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
    }
    const now = Date.now();
    if (body.expire_at !== undefined && body.expire_at !== null && body.expire_at <= now) {
      throw new ApiError(E.BAD_REQUEST, '过期时间必须晚于当前时间');
    }
    const dup = appId
      ? one<{ id: number }>(
          'SELECT id FROM blacklist WHERE app_id = ? AND list = ? AND type = ? AND value = ? AND (expire_at IS NULL OR expire_at > ?)',
          appId,
          body.list,
          body.type,
          body.value,
          now,
        )
      : one<{ id: number }>(
          'SELECT id FROM blacklist WHERE app_id IS NULL AND list = ? AND type = ? AND value = ? AND (expire_at IS NULL OR expire_at > ?)',
          body.list,
          body.type,
          body.value,
          now,
        );
    if (dup) {
      throw new ApiError(E.BAD_REQUEST, '相同的生效黑白名单规则已存在');
    }
    const r = run(
      'INSERT INTO blacklist (app_id, list, type, value, note, expire_at, created_at) VALUES (?,?,?,?,?,?,?)',
      appId,
      body.list,
      body.type,
      body.value,
      body.note ?? '',
      body.expire_at ?? null,
      now,
    );
    const id = Number(r.lastInsertRowid);
    invalidateWhitelistCache();
    let resolvedEvents = 0;
    if (body.list === 'black') {
      if (body.type === 'hwid') kickByHwid(appId, body.value, E.BLACKLISTED);
      else if (body.type === 'ip') kickByIp(body.value, appId, E.BLACKLISTED);
      resolvedEvents = resolveRiskLogsByTarget(
        appId,
        body.type,
        body.value,
        body.type === 'hwid' ? 'blacklist_hwid' : 'blacklist_ip',
        opOf(req),
      );
    }
    addLog('blacklist_add', { appId, ip: req.ip, detail: { ...body, resolved_events: resolvedEvents }, operator: opOf(req) });
    return ok(reply, { ...one<BlacklistRow>('SELECT * FROM blacklist WHERE id = ?', id)!, resolved_events: resolvedEvents });
  });

  app.delete('/console/api/blacklist/:id', { preHandler: requireConsole('security:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '名单 ID');
    const row = one<BlacklistRow>('SELECT * FROM blacklist WHERE id = ?', id);
    if (!row) throw new ApiError(E.BAD_REQUEST, '记录不存在', undefined, 404);
    run('DELETE FROM blacklist WHERE id = ?', id);
    invalidateWhitelistCache();
    addLog('blacklist_delete', { appId: row.app_id, ip: req.ip, detail: { id, value: row.value }, operator: opOf(req) });
    return ok(reply, { deleted: true });
  });

  // ---------- 日志中心（互斥三分：audit 操作审计 | client 客户端流水 | risk 风控记录，查询/导出/清理同口径） ----------
  const AUDIT_COND = `action NOT IN (${RISK_ACTIONS_SQL}) AND (operator_type IN ('admin','agent','system') OR action IN ('admin_login_fail','console_login_fail'))`;
  const CLIENT_COND = `action NOT IN (${RISK_ACTIONS_SQL}) AND NOT (operator_type IN ('admin','agent','system') OR action IN ('admin_login_fail','console_login_fail'))`;
  const RISK_COND = `action IN (${RISK_ACTIONS_SQL})`;

  const buildLogFilter = (q: Record<string, string | number | undefined>) => {
    const where: string[] = ['1=1'];
    const params: (string | number)[] = [];
    if (q.category === 'audit') {
      where.push(`(${AUDIT_COND})`);
    } else if (q.category === 'client') {
      where.push(`(${CLIENT_COND})`);
    } else if (q.category === 'risk') {
      where.push(`(${RISK_COND})`);
    }
    if (q.app_id === '__platform__') {
      where.push('app_id IS NULL');
    } else if (q.app_id && q.app_id !== 'all') {
      where.push('app_id = ?');
      params.push(String(q.app_id));
    }
    if (q.operator_type && ['admin', 'agent', 'system', 'client'].includes(String(q.operator_type))) {
      where.push('operator_type = ?');
      params.push(String(q.operator_type));
    }
    if (q.action && q.action !== 'all') {
      where.push('action = ?');
      params.push(String(q.action));
    }
    if (q.status === 'open') {
      where.push("resolution = ''");
    } else if (q.status === 'resolved') {
      where.push("resolution = 'resolved'");
    } else if (q.status === 'ignored') {
      where.push("resolution = 'ignored'");
    } else if (q.status === 'disposed') {
      where.push("resolution != ''");
    }
    const startAt = q.start_at !== undefined && q.start_at !== '' ? Number(q.start_at) : NaN;
    if (Number.isFinite(startAt) && startAt > 0) {
      where.push('created_at >= ?');
      params.push(startAt);
    }
    const endAt = q.end_at !== undefined && q.end_at !== '' ? Number(q.end_at) : NaN;
    if (Number.isFinite(endAt) && endAt > 0) {
      where.push('created_at <= ?');
      params.push(endAt);
    }
    const kw = typeof q.q === 'string' ? q.q.trim() : '';
    if (kw) {
      const like = likeArg(kw);
      where.push("(card_key LIKE ? ESCAPE '\\' OR ip LIKE ? ESCAPE '\\' OR detail LIKE ? ESCAPE '\\' OR operator_name LIKE ? ESCAPE '\\' OR action LIKE ? ESCAPE '\\')");
      params.push(like, like, like, like, like);
    }
    return { sqlWhere: where.join(' AND '), params };
  };

  app.get('/console/api/logs', { preHandler: requireConsole('security:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    const { sqlWhere, params } = buildLogFilter(q);
    const total = count(`SELECT COUNT(*) AS c FROM logs WHERE ${sqlWhere}`, ...params);
    const items = all<LogRow>(
      `SELECT * FROM logs WHERE ${sqlWhere} ORDER BY id DESC LIMIT ? OFFSET ?`,
      ...params,
      p.pageSize,
      p.offset,
    );
    const counts = {
      audit: count(`SELECT COUNT(*) AS c FROM logs WHERE ${AUDIT_COND}`),
      client: count(`SELECT COUNT(*) AS c FROM logs WHERE ${CLIENT_COND}`),
      risk: count(`SELECT COUNT(*) AS c FROM logs WHERE ${RISK_COND}`),
      risk_open: count(`SELECT COUNT(*) AS c FROM logs WHERE ${RISK_COND} AND resolution = ''`),
    };
    return ok(reply, { total, items, counts });
  });

  app.get('/console/api/logs/export', { preHandler: requireConsole('security:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const { sqlWhere, params } = buildLogFilter(q);
    const items = all<LogRow>(`SELECT * FROM logs WHERE ${sqlWhere} ORDER BY id DESC LIMIT 5000`, ...params);
    const lines = [
      '\uFEFF时间,事件,应用,操作来源,操作者,关联卡密,来源IP,处置状态,处置方式,详情',
      ...items.map((l) =>
        [
          new Date(l.created_at).toISOString(),
          l.action,
          l.app_id ?? '',
          l.operator_type,
          l.operator_name || l.operator_type,
          l.card_key ?? '',
          l.ip ?? '',
          l.resolution || '',
          l.resolution_action || '',
          l.detail ?? '',
        ]
          .map(csvCell)
          .join(','),
      ),
    ];
    reply.header('Content-Type', 'text/csv; charset=utf-8');
    reply.header('Content-Disposition', 'attachment; filename="logs.csv"');
    return reply.send(lines.join('\r\n'));
  });

  app.post('/console/api/logs/cleanup', { preHandler: requireConsole('security:write') }, async (req, reply) => {
    const body = parseOr400(logsCleanupSchema, req.body ?? {});

    // 1. 按勾选 ID 批量删除
    if (body.ids && body.ids.length > 0) {
      const uniqueIds = [...new Set(body.ids)];
      const placeholders = uniqueIds.map(() => '?').join(',');
      if (body.dry_run) {
        const matched = count(`SELECT COUNT(*) AS c FROM logs WHERE id IN (${placeholders})`, ...uniqueIds);
        return ok(reply, { matched, deleted: 0, dry_run: true });
      }
      const deleted = transaction(() => {
        const res = run(`DELETE FROM logs WHERE id IN (${placeholders})`, ...uniqueIds);
        const n = Number(res.changes ?? 0);
        if (n > 0) {
          addLog('logs_cleanup', {
            ip: req.ip,
            detail: { cleanup_mode: 'selected', deleted: n },
            operator: opOf(req),
          });
        }
        return n;
      });
      return ok(reply, { matched: deleted, deleted, dry_run: false });
    }

    // 2. 按分类 / 条件 / 保留天数 / 已处置风控事件清理
    const filterInput: Record<string, string | number | undefined> = {
      category: body.resolved_integrity_only || body.resolved_only ? 'risk' : body.category,
      app_id: body.app_id,
      operator_type: body.operator_type,
      action: body.resolved_integrity_only ? 'integrity_fail' : body.action,
      status: body.status,
      q: body.q,
      start_at: body.start_at,
      end_at: body.end_at,
    };
    const { sqlWhere: baseWhere, params: baseParams } = buildLogFilter(filterInput);
    const whereParts = [baseWhere];
    const params: (string | number)[] = [...baseParams];
    if (body.older_than_days > 0) {
      whereParts.push('created_at < ?');
      params.push(Date.now() - body.older_than_days * 86400_000);
    }
    if (body.resolved_integrity_only) {
      whereParts.push("resolution = 'resolved' AND resolution_action = 'whitelist_hash'");
    } else if (body.resolved_only) {
      whereParts.push("resolution != ''");
    }
    const fullWhere = whereParts.join(' AND ');

    if (body.dry_run) {
      const matched = count(`SELECT COUNT(*) AS c FROM logs WHERE ${fullWhere}`, ...params);
      return ok(reply, { matched, deleted: 0, dry_run: true });
    }

    const cleanupMode = body.resolved_integrity_only
      ? 'resolved_integrity'
      : body.resolved_only
        ? 'resolved_risk'
        : body.older_than_days > 0
          ? 'by_age'
          : 'purge';

    const deleted = transaction(() => {
      const res = run(`DELETE FROM logs WHERE ${fullWhere}`, ...params);
      const n = Number(res.changes ?? 0);
      if (n > 0) {
        addLog('logs_cleanup', {
          appId: body.app_id && body.app_id !== '__platform__' && body.app_id !== 'all' ? body.app_id : null,
          ip: req.ip,
          detail: {
            cleanup_mode: cleanupMode,
            category: filterInput.category || 'all',
            scope: body.app_id || 'all',
            action: body.resolved_integrity_only ? 'integrity_fail' : body.action || 'all',
            older_than_days: body.older_than_days,
            deleted: n,
          },
          operator: opOf(req),
        });
      }
      return n;
    });
    return ok(reply, { matched: deleted, deleted, dry_run: false });
  });

  // ---------- 系统设置（直写 SQLite，实时生效） ----------
  app.get('/console/api/settings', { preHandler: requireConsole('settings:read') }, async (_req, reply) => {
    return ok(reply, {
      ...getSystemSettings(),
      version: config.version,
    });
  });

  app.put('/console/api/settings', { preHandler: requireConsole('settings:write') }, async (req, reply) => {
    const body = parseOr400(settingsSchema, req.body);
    const next = updateSystemSettings(body);
    addLog('settings_update', { ip: req.ip, detail: next, operator: opOf(req) });
    return ok(reply, { ...next, version: config.version });
  });

  // ---------- 一键在线数据库快照备份（流式传输，零内存整库缓冲 + 并发互斥锁） ----------
  let backupBusy = false;
  app.post('/console/api/backup/download', { preHandler: requireConsole('settings:write') }, async (req, reply) => {
    if (backupBusy) {
      throw new ApiError(E.RATE_LIMIT, '已有备份任务正在进行，请稍后再试', undefined, 429);
    }
    backupBusy = true;
    const ts = new Date().toISOString().replace(/[:.]/g, '-').slice(0, 19);
    const tmpDir = path.join(config.dataDir, '.tmp');
    fs.mkdirSync(tmpDir, { recursive: true, mode: 0o700 });
    try {
      fs.chmodSync(tmpDir, 0o700);
    } catch {
      /* ignore on Windows */
    }
    const tmpFile = path.join(tmpDir, `backup-${crypto.randomBytes(16).toString('hex')}.db`);
    let handedToStream = false;
    const cleanup = () => {
      backupBusy = false;
      try {
        if (fs.existsSync(tmpFile)) fs.unlinkSync(tmpFile);
      } catch {
        /* ignore */
      }
    };
    try {
      const escaped = tmpFile.replace(/'/g, "''");
      db.exec(`VACUUM INTO '${escaped}'`);
      try {
        fs.chmodSync(tmpFile, 0o600);
      } catch {
        /* ignore on Windows */
      }
      const size = fs.statSync(tmpFile).size;
      addLog('db_backup_download', { ip: req.ip, detail: { bytes: size }, operator: opOf(req) });
      const stream = fs.createReadStream(tmpFile);
      stream.once('close', cleanup);
      stream.once('error', cleanup);
      handedToStream = true;
      reply.header('Content-Type', 'application/octet-stream');
      reply.header('Content-Length', String(size));
      reply.header('Content-Disposition', `attachment; filename="mixrauth-${ts}.db"`);
      return reply.send(stream);
    } finally {
      if (!handedToStream) cleanup();
    }
  });
}

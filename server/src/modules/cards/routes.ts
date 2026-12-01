/**
 * 卡密、卡种、试用与在线会话后台管理路由。
 */
import type { FastifyInstance } from 'fastify';
import { z } from 'zod';
import { getAgent, getApp } from '../../core/audit.js';
import { ApiError, E } from '../../errors.js';
import { getSubtreeIds } from '../agents/service.js';
import { requireAdmin } from '../auth/index.js';
import { csvCell, idParam, ok, opOf, paging, parseOr400 } from '../shared.js';
import {
  adminRebindDevice,
  adminUnbindDevice,
  batchCards,
  createCardType,
  deleteCardDataEntry,
  deleteCardType,
  generateCards,
  getCardDetail,
  importCards,
  listCards,
  listCardTypeHwidUses,
  listCardTypes,
  listTrials,
  resetCardTypeHwidUses,
  resetTrial,
  setCardDataEntry,
  updateCardType,
} from './service.js';
import { kickApp, kickSession, listSessions } from './sessions.js';

const writeRoles = ['super_admin', 'admin'] as ('super_admin' | 'admin')[];

const cardTypeSchema = z.object({
  name: z.string().trim().min(1, '请输入卡种名称').max(64),
  duration_seconds: z.number().int().positive().nullable(),
  price: z.number().int().min(0).max(100_000_000).optional(),
  agent_allowed: z.boolean().optional(),
  enabled: z.boolean().optional(),
  sort: z.number().int().min(-9999).max(9999).optional(),
  max_devices: z.number().int().min(1).max(100).optional(),
  prefix: z.string().trim().max(12).optional(),
  free_unbinds: z.number().int().min(0).max(100).optional(),
  free_unbind_period_days: z.number().int().min(0).max(3650).optional(),
  hwid_use_limit: z.number().int().min(0).max(10000).optional(),
  hwid_use_period_days: z.number().int().min(0).max(3650).optional(),
  points: z.number().int().min(0).max(100_000_000).optional(),
});

const generateSchema = z.object({
  app_id: z.string().trim().min(1),
  card_type_id: z.number().int().positive().optional(),
  card_type: z.string().trim().max(64).optional(),
  duration_seconds: z.number().int().positive().nullable().optional(),
  points: z.number().int().min(0).max(100_000_000).optional(),
  count: z.number().int().min(1).max(500),
  prefix: z.string().trim().max(12).optional(),
  max_devices: z.number().int().min(1).max(100).optional(),
  note: z.string().max(200).optional(),
});

const importSchema = z.object({
  app_id: z.string().trim().min(1),
  card_type_id: z.number().int().positive().optional(),
  card_type: z.string().trim().max(64).optional(),
  duration_seconds: z.number().int().positive().nullable().optional(),
  points: z.number().int().min(0).max(100_000_000).optional(),
  max_devices: z.number().int().min(1).max(100).optional(),
  note: z.string().max(200).optional(),
  keys: z.array(z.string()).min(1).max(2000),
});

const batchSchema = z.object({
  ids: z.array(z.number().int().positive()).min(1).max(500),
  action: z.enum(['ban', 'unban', 'freeze', 'unfreeze', 'delete', 'add_time', 'add_points', 'set_note', 'extra_unbinds', 'unbind_all']),
  ban_hours: z.number().min(0).max(87600).optional(),
  ban_reason: z.string().max(200).optional(),
  ban_freeze: z.boolean().optional(),
  delta_seconds: z.number().int().min(-3650 * 86400).max(3650 * 86400).optional(),
  delta_points: z.number().int().min(-100_000_000).max(100_000_000).optional(),
  note: z.string().max(200).optional(),
  extra_unbinds: z.number().int().min(0).max(1000).optional(),
});

const rebindSchema = z.object({
  old_hwid: z.string().trim().min(1),
  new_hwid: z.string().trim().min(1).max(128),
});

const cardDataSchema = z.object({
  key: z.string().trim().min(1).max(64),
  value: z.string().max(16384),
  locked: z.boolean().optional(),
});

function resolveOwnerAgentIds(q: Record<string, string | undefined>): number[] | undefined {
  if (!q.owner_agent_id) return undefined;
  const aid = idParam(q.owner_agent_id, '代理 ID');
  const ag = getAgent(aid);
  if (!ag || ag.status === 'deleted') return [];
  if (q.include_sub === '1' || q.include_sub === 'true') {
    return getSubtreeIds(ag);
  }
  return [ag.id];
}

function parseOptionalTs(val?: string): number | undefined {
  if (!val) return undefined;
  const n = Number(val);
  return Number.isFinite(n) && n > 0 ? Math.floor(n) : undefined;
}

export function registerCardRoutes(app: FastifyInstance): void {
  // ---------- 卡种 ----------
  app.get('/admin/api/apps/:appId/card-types', { preHandler: requireAdmin() }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, listCardTypes(appId));
  });

  app.post('/admin/api/apps/:appId/card-types', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const body = parseOr400(cardTypeSchema, req.body);
    return ok(reply, createCardType(appId, body, opOf(req), req.ip));
  });

  app.put('/admin/api/card-types/:id', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡种 ID');
    const body = parseOr400(cardTypeSchema.partial(), req.body);
    return ok(reply, updateCardType(id, body, opOf(req), req.ip));
  });

  app.delete('/admin/api/card-types/:id', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡种 ID');
    deleteCardType(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  app.get('/admin/api/card-types/:id/hwid-uses', { preHandler: requireAdmin() }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡种 ID');
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    return ok(reply, listCardTypeHwidUses(id, q.q, p.page, p.pageSize));
  });

  app.post('/admin/api/card-types/:id/hwid-uses/reset', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡种 ID');
    const body = (req.body ?? {}) as { hwid?: unknown };
    const hwid = typeof body.hwid === 'string' ? body.hwid : undefined;
    return ok(reply, resetCardTypeHwidUses(id, hwid, opOf(req), req.ip));
  });

  // ---------- 卡密 ----------
  app.get('/admin/api/cards', { preHandler: requireAdmin() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    return ok(
      reply,
      listCards({
        app_id: q.app_id || undefined,
        status: q.status || undefined,
        card_type: q.card_type || undefined,
        batch_id: q.batch_id || undefined,
        q: q.q || undefined,
        owner_agent_ids: resolveOwnerAgentIds(q),
        admin_only: q.admin_only === '1' || q.admin_only === 'true',
        agents_only: q.agents_only === '1' || q.agents_only === 'true',
        time_field: q.time_field === 'activated' ? 'activated' : 'created',
        start_at: parseOptionalTs(q.start_at),
        end_at: parseOptionalTs(q.end_at),
        with_stats: q.with_stats === '1' || q.with_stats === 'true',
        page: p.page,
        pageSize: p.pageSize,
      }),
    );
  });

  app.get('/admin/api/cards/export', { preHandler: requireAdmin() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const format = q.format === 'txt' ? 'txt' : 'csv';
    const res = listCards({
      app_id: q.app_id || undefined,
      status: q.status || undefined,
      card_type: q.card_type || undefined,
      batch_id: q.batch_id || undefined,
      q: q.q || undefined,
      owner_agent_ids: resolveOwnerAgentIds(q),
      admin_only: q.admin_only === '1' || q.admin_only === 'true',
      agents_only: q.agents_only === '1' || q.agents_only === 'true',
      time_field: q.time_field === 'activated' ? 'activated' : 'created',
      start_at: parseOptionalTs(q.start_at),
      end_at: parseOptionalTs(q.end_at),
      page: 1,
      pageSize: 5000,
    });
    if (format === 'txt') {
      reply.header('Content-Type', 'text/plain; charset=utf-8');
      reply.header('Content-Disposition', 'attachment; filename="cards.txt"');
      return reply.send(res.items.map((c) => c.card_key).join('\n'));
    }
    const header = ['卡密', '应用', '卡种', '状态', '归属代理', '拿货成本(元)', '激活时间', '到期时间', '剩余点数', '设备数', '批次', '备注', '创建时间'];
    const lines = [
      '\uFEFF' + header.join(','),
      ...res.items.map((c) =>
        [
          c.card_key,
          c.app_id,
          c.card_type,
          c.display_status,
          (c as { owner_name?: string | null }).owner_name ?? '',
          ((c.cost ?? 0) / 100).toFixed(2),
          c.activated_at ? new Date(c.activated_at).toISOString() : '',
          c.expire_at ? new Date(c.expire_at).toISOString() : '',
          c.points ?? '',
          `${c.bound_devices}/${c.max_devices}`,
          c.batch_id,
          c.note,
          new Date(c.created_at).toISOString(),
        ]
          .map(csvCell)
          .join(','),
      ),
    ];
    reply.header('Content-Type', 'text/csv; charset=utf-8');
    reply.header('Content-Disposition', 'attachment; filename="cards.csv"');
    return reply.send(lines.join('\r\n'));
  });

  app.post('/admin/api/cards/generate', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const body = parseOr400(generateSchema, req.body);
    return ok(reply, generateCards(body, opOf(req), req.ip));
  });

  app.post('/admin/api/cards/import', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const body = parseOr400(importSchema, req.body);
    return ok(reply, importCards(body, opOf(req), req.ip));
  });

  app.post('/admin/api/cards/batch', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const body = parseOr400(batchSchema, req.body);
    return ok(reply, batchCards(body, opOf(req), req.ip));
  });

  app.get('/admin/api/cards/:id', { preHandler: requireAdmin() }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡密 ID');
    return ok(reply, getCardDetail(id));
  });

  app.post('/admin/api/cards/:id/unbind', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡密 ID');
    const body = (req.body ?? {}) as { hwid?: string };
    adminUnbindDevice(id, body.hwid, opOf(req), req.ip);
    return ok(reply, { unbound: true });
  });

  app.post('/admin/api/cards/:id/rebind', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡密 ID');
    const body = parseOr400(rebindSchema, req.body);
    adminRebindDevice(id, body.old_hwid, body.new_hwid, opOf(req), req.ip);
    return ok(reply, { rebound: true });
  });

  app.post('/admin/api/cards/:id/data', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡密 ID');
    const body = parseOr400(cardDataSchema, req.body);
    setCardDataEntry(id, body.key, body.value, true, body.locked);
    return ok(reply, { saved: true });
  });

  app.delete('/admin/api/cards/:id/data/:key', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const { id, key } = req.params as { id: string; key: string };
    deleteCardDataEntry(idParam(id, '卡密 ID'), key, true);
    return ok(reply, { deleted: true });
  });

  // ---------- 免费试用 ----------
  app.get('/admin/api/apps/:appId/trials', { preHandler: requireAdmin() }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    return ok(reply, listTrials(appId, q.q, p.page, p.pageSize));
  });

  app.delete('/admin/api/trials/:id', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '试用 ID');
    resetTrial(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  // ---------- 在线会话 ----------
  app.get('/admin/api/sessions', { preHandler: requireAdmin() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    return ok(reply, listSessions({ appId: q.app_id || undefined, q: q.q || undefined, page: p.page, pageSize: p.pageSize }));
  });

  app.post('/admin/api/sessions/:tokenHash/kick', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const { tokenHash } = req.params as { tokenHash: string };
    const kicked = kickSession(tokenHash, E.KICKED);
    return ok(reply, { kicked });
  });

  app.post('/admin/api/apps/:appId/sessions/kick-all', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    if (!getApp(appId)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
    const kicked = kickApp(appId, E.KICKED);
    return ok(reply, { kicked });
  });
}

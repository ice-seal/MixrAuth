/**
 * 统一控制台卡密、卡种、试用与在线会话路由（/console/api/*）。
 * 管理员（全站 DataScope）与代理商（子树 DataScope）共用同一套查询、导出、批量操作与会话接口。
 */
import type { FastifyInstance } from 'fastify';
import { z } from 'zod';
import { addLog, getAgent, getApp } from '../../core/audit.js';
import { ApiError, E } from '../../errors.js';
import { agentMakeCards, getAgentCardTypePerms, getSubtreeIds } from '../agents/service.js';
import { type ConsolePrincipal, requireConsole } from '../auth/index.js';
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
  listAllCardTypes,
  listCards,
  listCardTypeHwidUses,
  listCardTypes,
  listTrials,
  resetCardTypeHwidUses,
  resetTrial,
  setCardDataEntry,
  updateCardType,
} from './service.js';
import { getActiveSession, isSessionOwnedByAgents, kickApp, kickSession, listSessions } from './sessions.js';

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

const makeCardsSchema = z.object({
  card_type_id: z.number().int().positive(),
  count: z.number().int().min(1).max(200),
  note: z.string().max(200).optional(),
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

const unbindSchema = z.object({
  hwid: z.string().trim().min(1).max(128).optional(),
});

const cardDataSchema = z.object({
  key: z.string().trim().min(1).max(64),
  value: z.string().max(16384),
  locked: z.boolean().optional(),
});

function parseOptionalTs(val?: string): number | undefined {
  if (!val) return undefined;
  const n = Number(val);
  return Number.isFinite(n) && n > 0 ? Math.floor(n) : undefined;
}

/**
 * 按当前主体的 DataScope 统一解析卡密查询归属范围（防越权）。
 */
function resolveCardQueryScope(
  principal: ConsolePrincipal,
  q: Record<string, string | undefined>,
): { owner_agent_ids?: number[]; admin_only?: boolean; agents_only?: boolean } {
  if (principal.kind === 'agent') {
    const me = principal.agent!;
    const mySubtree = getSubtreeIds(me);
    if (q.owner_agent_id) {
      const aid = idParam(q.owner_agent_id, '代理 ID');
      if (!mySubtree.includes(aid)) {
        throw new ApiError(403, '无权查看非名下代理卡密', undefined, 403);
      }
      if (q.include_sub === '1' || q.include_sub === 'true') {
        const target = getAgent(aid);
        return { owner_agent_ids: target ? getSubtreeIds(target) : [aid] };
      }
      return { owner_agent_ids: [aid] };
    }
    return { owner_agent_ids: q.scope === 'subtree' ? mySubtree : [me.id] };
  }

  let owner_agent_ids: number[] | undefined;
  if (q.owner_agent_id) {
    const aid = idParam(q.owner_agent_id, '代理 ID');
    const ag = getAgent(aid);
    if (!ag || ag.status === 'deleted') {
      owner_agent_ids = [];
    } else if (q.include_sub === '1' || q.include_sub === 'true') {
      owner_agent_ids = getSubtreeIds(ag);
    } else {
      owner_agent_ids = [ag.id];
    }
  }
  return {
    owner_agent_ids,
    admin_only: q.admin_only === '1' || q.admin_only === 'true',
    agents_only: q.agents_only === '1' || q.agents_only === 'true',
  };
}

export function registerCardRoutes(app: FastifyInstance): void {
  // ---------- 卡种（统一查询：管理员看全部/按应用，代理看授权卡种与拿货价） ----------
  app.get('/console/api/card-types', { preHandler: requireConsole('card_types:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = req.principal!;
    if (p.kind === 'agent') {
      const perms = getAgentCardTypePerms(p.agent!.id).filter(
        (item) => item.agent_allowed && item.enabled && (!q.app_id || item.app_id === q.app_id),
      );
      return ok(reply, perms);
    }
    if (q.app_id) {
      return ok(reply, listCardTypes(q.app_id));
    }
    return ok(reply, listAllCardTypes());
  });

  app.get('/console/api/apps/:appId/card-types', { preHandler: requireConsole('apps:read') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, listCardTypes(appId));
  });

  app.post('/console/api/apps/:appId/card-types', { preHandler: requireConsole('card_types:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const body = parseOr400(cardTypeSchema, req.body);
    return ok(reply, createCardType(appId, body, opOf(req), req.ip));
  });

  app.put('/console/api/card-types/:id', { preHandler: requireConsole('card_types:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡种 ID');
    const body = parseOr400(cardTypeSchema.partial(), req.body);
    return ok(reply, updateCardType(id, body, opOf(req), req.ip));
  });

  app.delete('/console/api/card-types/:id', { preHandler: requireConsole('card_types:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡种 ID');
    deleteCardType(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  app.get('/console/api/card-types/:id/hwid-uses', { preHandler: requireConsole('apps:read') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡种 ID');
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    return ok(reply, listCardTypeHwidUses(id, q.q, p.page, p.pageSize));
  });

  app.post('/console/api/card-types/:id/hwid-uses/reset', { preHandler: requireConsole('card_types:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡种 ID');
    const body = (req.body ?? {}) as { hwid?: unknown };
    const hwid = typeof body.hwid === 'string' ? body.hwid : undefined;
    return ok(reply, resetCardTypeHwidUses(id, hwid, opOf(req), req.ip));
  });

  // ---------- 统一卡密查询、导出与操作 ----------
  app.get('/console/api/cards', { preHandler: requireConsole('cards:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    const scope = resolveCardQueryScope(req.principal!, q);
    return ok(
      reply,
      listCards({
        app_id: q.app_id || undefined,
        status: q.status || undefined,
        card_type: q.card_type || undefined,
        batch_id: q.batch_id || undefined,
        q: q.q || undefined,
        ...scope,
        time_field: q.time_field === 'activated' ? 'activated' : 'created',
        start_at: parseOptionalTs(q.start_at),
        end_at: parseOptionalTs(q.end_at),
        with_stats: q.with_stats === '1' || q.with_stats === 'true',
        page: p.page,
        pageSize: p.pageSize,
      }),
    );
  });

  app.get('/console/api/cards/export', { preHandler: requireConsole('cards:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const format = q.format === 'txt' ? 'txt' : 'csv';
    const scope = resolveCardQueryScope(req.principal!, q);
    const res = listCards({
      app_id: q.app_id || undefined,
      status: q.status || undefined,
      card_type: q.card_type || undefined,
      batch_id: q.batch_id || undefined,
      q: q.q || undefined,
      ...scope,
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

  app.post('/console/api/cards/generate', { preHandler: requireConsole('cards:generate') }, async (req, reply) => {
    const body = parseOr400(generateSchema, req.body);
    return ok(reply, generateCards(body, opOf(req), req.ip));
  });

  app.post('/console/api/cards/import', { preHandler: requireConsole('cards:generate') }, async (req, reply) => {
    const body = parseOr400(importSchema, req.body);
    return ok(reply, importCards(body, opOf(req), req.ip));
  });

  app.post('/console/api/cards/make', { preHandler: requireConsole('cards:make') }, async (req, reply) => {
    const body = parseOr400(makeCardsSchema, req.body);
    return ok(reply, agentMakeCards(req.principal!.agent!, body, opOf(req), req.ip));
  });

  app.post('/console/api/cards/batch', { preHandler: requireConsole('cards:read') }, async (req, reply) => {
    const body = parseOr400(batchSchema, req.body);
    const p = req.principal!;
    const perms = p.permSet;
    if ((body.action === 'ban' || body.action === 'unban') && !perms.has('cards:ban')) {
      throw new ApiError(403, '无封禁/解封卡密权限', undefined, 403);
    }
    if (body.action === 'ban' && body.ban_freeze && !perms.has('cards:freeze')) {
      throw new ApiError(403, '无冻结卡密权限，不可启用封禁冻结', undefined, 403);
    }
    if ((body.action === 'freeze' || body.action === 'unfreeze') && !perms.has('cards:freeze')) {
      throw new ApiError(403, '无冻结/解冻卡密权限', undefined, 403);
    }
    if (body.action === 'unbind_all' && !perms.has('cards:unbind')) {
      throw new ApiError(403, '无解绑设备权限', undefined, 403);
    }
    if (body.action === 'delete' && !perms.has('cards:delete')) {
      throw new ApiError(403, '无删除卡密权限', undefined, 403);
    }
    if (body.action === 'set_note' && p.kind !== 'agent' && !perms.has('cards:manage_advanced')) {
      throw new ApiError(403, '无修改卡密备注权限', undefined, 403);
    }
    if (
      (body.action === 'add_time' || body.action === 'add_points' || body.action === 'extra_unbinds') &&
      !perms.has('cards:manage_advanced')
    ) {
      throw new ApiError(403, '无高级改卡权限', undefined, 403);
    }

    const ownerAgentIds = p.kind === 'agent' ? getSubtreeIds(p.agent!) : undefined;
    return ok(reply, batchCards(body, opOf(req), req.ip, ownerAgentIds));
  });

  app.get('/console/api/cards/:id', { preHandler: requireConsole('cards:read') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡密 ID');
    const ownerAgentIds = req.principal!.kind === 'agent' ? getSubtreeIds(req.principal!.agent!) : undefined;
    return ok(reply, getCardDetail(id, ownerAgentIds));
  });

  app.post('/console/api/cards/:id/unbind', { preHandler: requireConsole('cards:unbind') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡密 ID');
    const body = parseOr400(unbindSchema, req.body ?? {});
    const ownerAgentIds = req.principal!.kind === 'agent' ? getSubtreeIds(req.principal!.agent!) : undefined;
    adminUnbindDevice(id, body.hwid, opOf(req), req.ip, ownerAgentIds);
    return ok(reply, { unbound: true });
  });

  app.post('/console/api/cards/:id/rebind', { preHandler: requireConsole('cards:manage_advanced') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡密 ID');
    const body = parseOr400(rebindSchema, req.body);
    adminRebindDevice(id, body.old_hwid, body.new_hwid, opOf(req), req.ip);
    return ok(reply, { rebound: true });
  });

  app.post('/console/api/cards/:id/data', { preHandler: requireConsole('cards:manage_advanced') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡密 ID');
    const body = parseOr400(cardDataSchema, req.body);
    setCardDataEntry(id, body.key, body.value, true, body.locked, opOf(req), req.ip);
    return ok(reply, { saved: true });
  });

  app.delete('/console/api/cards/:id/data/:key', { preHandler: requireConsole('cards:manage_advanced') }, async (req, reply) => {
    const { id, key } = req.params as { id: string; key: string };
    deleteCardDataEntry(idParam(id, '卡密 ID'), key, true, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  // ---------- 免费试用 ----------
  app.get('/console/api/apps/:appId/trials', { preHandler: requireConsole('apps:read') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    return ok(reply, listTrials(appId, q.q, p.page, p.pageSize));
  });

  app.delete('/console/api/trials/:id', { preHandler: requireConsole('cards:manage_advanced') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '试用 ID');
    resetTrial(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  // ---------- 统一在线会话 ----------
  app.get('/console/api/sessions', { preHandler: requireConsole('sessions:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    const ownerAgentIds = req.principal!.kind === 'agent' ? getSubtreeIds(req.principal!.agent!) : undefined;
    return ok(
      reply,
      listSessions({
        appId: q.app_id || undefined,
        q: q.q || undefined,
        ownerAgentIds,
        page: p.page,
        pageSize: p.pageSize,
      }),
    );
  });

  app.post('/console/api/sessions/:tokenHash/kick', { preHandler: requireConsole('sessions:kick') }, async (req, reply) => {
    const { tokenHash } = req.params as { tokenHash: string };
    const p = req.principal!;
    const active = getActiveSession(tokenHash);
    if (!active) return ok(reply, { kicked: 0 });
    if (p.kind === 'agent') {
      if (!isSessionOwnedByAgents(tokenHash, getSubtreeIds(p.agent!))) {
        throw new ApiError(403, '无权踢出非名下会话', undefined, 403);
      }
    }
    const kicked = kickSession(tokenHash, E.KICKED);
    if (kicked > 0) {
      addLog('session_kick', {
        appId: active.app_id,
        cardKey: active.card_key,
        ip: req.ip,
        detail: { hwid: active.hwid, is_trial: Boolean(active.is_trial) },
        operator: opOf(req),
      });
    }
    return ok(reply, { kicked });
  });

  app.post('/console/api/apps/:appId/sessions/kick-all', { preHandler: requireConsole('sessions:kick') }, async (req, reply) => {
    if (req.principal!.kind !== 'admin') throw new ApiError(403, '仅管理员可批量踢出整应用会话', undefined, 403);
    const { appId } = req.params as { appId: string };
    if (!getApp(appId)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
    const kicked = kickApp(appId, E.KICKED);
    addLog('sessions_kick_all', { appId, ip: req.ip, detail: { kicked }, operator: opOf(req) });
    return ok(reply, { kicked });
  });
}

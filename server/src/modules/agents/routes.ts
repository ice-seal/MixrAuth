/**
 * 代理管理后台路由（/admin/api/agents/*）与代理独立端路由（/agent/api/*）。
 */
import type { FastifyInstance } from 'fastify';
import { z } from 'zod';
import { count } from '../../db/index.js';
import { getActiveAgentNotices } from '../../core/audit.js';
import { ApiError, E } from '../../errors.js';
import { requireAdmin, requireAgent } from '../auth/index.js';
import { adminUnbindDevice, batchCards, listCards } from '../cards/service.js';
import { kickSession, listSessions } from '../cards/sessions.js';
import { csvCell, idParam, nullableTs, ok, opOf, paging, parseOr400 } from '../shared.js';
import {
  adjustAgentBalance,
  agentMakeCards,
  createAgent,
  deleteAgent,
  deleteAgentNotice,
  getAgentCardTypePerms,
  getAgentSalesStats,
  getDirectChildrenCount,
  getSubtreeIds,
  listAgentNotices,
  listAgents,
  listBalanceLogs,
  saveAgentNotice,
  transferToSubAgent,
  updateAgent,
  type AgentSalesRange,
} from './service.js';

const writeRoles = ['super_admin', 'admin'] as ('super_admin' | 'admin')[];

const permSchema = z.object({
  card_type_id: z.number().int().positive(),
  price: z.number().int().min(0).max(100_000_000).nullable(),
});

const createAgentSchema = z.object({
  username: z.string().trim().regex(/^[a-zA-Z0-9_.-]{3,32}$/, '用户名仅允许 3-32 位字母、数字或 _ . -'),
  password: z.string().min(6, '密码至少 6 位').max(128),
  nickname: z.string().trim().max(64).optional(),
  parent_id: z.number().int().positive().nullable().optional(),
  balance: z.number().int().min(0).max(1_000_000_000).optional(),
  max_sub_agents: z.number().int().min(0).max(1000).optional(),
  expire_at: nullableTs.optional(),
  note: z.string().max(200).optional(),
  caps: z.array(z.string()).optional(),
  perms: z.array(permSchema).optional(),
});

const updateAgentSchema = z.object({
  nickname: z.string().trim().max(64).optional(),
  password: z.string().min(6).max(128).optional(),
  status: z.enum(['enabled', 'frozen']).optional(),
  max_sub_agents: z.number().int().min(0).max(1000).optional(),
  expire_at: nullableTs.optional(),
  note: z.string().max(200).optional(),
  caps: z.array(z.string()).optional(),
  perms: z.array(permSchema).optional(),
});

const balanceAdjustSchema = z.object({
  delta: z.number().int().min(-1_000_000_000).max(1_000_000_000),
  note: z.string().max(200).optional(),
});

const transferSchema = z.object({
  amount: z.number().int().positive().max(1_000_000_000),
  note: z.string().max(200).optional(),
});

const makeCardsSchema = z.object({
  card_type_id: z.number().int().positive(),
  count: z.number().int().min(1).max(200),
  note: z.string().max(200).optional(),
});

const agentCardBatchSchema = z.object({
  ids: z.array(z.number().int().positive()).min(1).max(200),
  action: z.enum(['ban', 'unban', 'freeze', 'unfreeze', 'delete', 'unbind_all', 'set_note']),
  note: z.string().max(200).optional(),
  ban_reason: z.string().max(200).optional(),
});

const agentNoticeSchema = z.object({
  title: z.string().trim().min(1, '请输入标题').max(120),
  content: z.string().max(5000).optional(),
  type: z.enum(['info', 'warning', 'popup']).optional(),
  enabled: z.boolean().optional(),
  sort: z.number().int().min(-9999).max(9999).optional(),
  start_at: nullableTs.optional(),
  end_at: nullableTs.optional(),
});

const VALID_SALES_RANGES = new Set<AgentSalesRange>(['today', '7d', '30d', 'month', 'all', 'custom']);

function parseSalesQuery(q: Record<string, string | undefined>) {
  const rawRange = (q.range ?? '7d') as AgentSalesRange;
  const range: AgentSalesRange = VALID_SALES_RANGES.has(rawRange) ? rawRange : '7d';
  const startAt = q.start_at ? Number(q.start_at) : undefined;
  const endAt = q.end_at ? Number(q.end_at) : undefined;
  return {
    range,
    start_at: Number.isFinite(startAt) ? startAt : undefined,
    end_at: Number.isFinite(endAt) ? endAt : undefined,
    app_id: q.app_id || undefined,
    agent_id: q.agent_id ? idParam(q.agent_id, '代理 ID') : undefined,
    include_sub: q.include_sub === '1' || q.include_sub === 'true',
  };
}

export function registerAgentRoutes(app: FastifyInstance): void {
  // ================= 管理员侧代理管理 =================
  app.get('/admin/api/agents/sales', { preHandler: requireAdmin() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    return ok(reply, getAgentSalesStats(parseSalesQuery(q)));
  });

  app.get('/admin/api/agents/sales/export', { preHandler: requireAdmin() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const stats = getAgentSalesStats(parseSalesQuery(q));
    const header = [
      '排名',
      '代理账号',
      '昵称',
      '层级',
      '上级代理',
      '状态',
      '个人制卡',
      '个人已激活',
      '个人拿货额(元)',
      '团队总制卡',
      '团队已激活',
      '团队总拿货额(元)',
    ];
    const lines = [
      '\uFEFF' + header.join(','),
      ...stats.by_agent.map((a, idx) =>
        [
          idx + 1,
          a.username,
          a.nickname,
          `L${a.level}`,
          a.parent_username || '直属',
          a.status === 'enabled' ? '正常' : '冻结',
          a.own_cards,
          a.own_active,
          (a.own_amount / 100).toFixed(2),
          a.team_cards,
          a.team_active,
          (a.team_amount / 100).toFixed(2),
        ]
          .map(csvCell)
          .join(','),
      ),
    ];
    reply.header('Content-Type', 'text/csv; charset=utf-8');
    reply.header('Content-Disposition', 'attachment; filename="agent-sales.csv"');
    return reply.send(lines.join('\r\n'));
  });

  app.get('/admin/api/agents', { preHandler: requireAdmin() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q, 1000);
    return ok(reply, listAgents({ q: q.q, page: p.page, pageSize: p.pageSize }));
  });

  app.post('/admin/api/agents', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const body = parseOr400(createAgentSchema, req.body);
    return ok(reply, createAgent(body, opOf(req), req.ip));
  });

  app.put('/admin/api/agents/:id', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '代理 ID');
    const body = parseOr400(updateAgentSchema, req.body);
    return ok(reply, updateAgent(id, body, opOf(req), req.ip));
  });

  app.delete('/admin/api/agents/:id', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '代理 ID');
    deleteAgent(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  app.post('/admin/api/agents/:id/balance', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '代理 ID');
    const body = parseOr400(balanceAdjustSchema, req.body);
    return ok(reply, adjustAgentBalance(id, body.delta, body.note ?? '', opOf(req), req.ip));
  });

  app.get('/admin/api/agent-balance-logs', { preHandler: requireAdmin() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    const agentId = q.agent_id ? idParam(q.agent_id, '代理 ID') : undefined;
    return ok(reply, listBalanceLogs(agentId, p.page, p.pageSize));
  });

  app.get('/admin/api/agent-notices', { preHandler: requireAdmin() }, async (_req, reply) => ok(reply, listAgentNotices()));

  app.post('/admin/api/agent-notices', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const body = parseOr400(agentNoticeSchema, req.body);
    return ok(reply, saveAgentNotice(body, opOf(req), req.ip));
  });

  app.put('/admin/api/agent-notices/:id', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '公告 ID');
    const body = parseOr400(agentNoticeSchema, req.body);
    return ok(reply, saveAgentNotice({ ...body, id }, opOf(req), req.ip));
  });

  app.delete('/admin/api/agent-notices/:id', { preHandler: requireAdmin(writeRoles) }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '公告 ID');
    deleteAgentNotice(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  // ================= 代理独立端 /agent/api/* =================
  app.get('/agent/api/dashboard', { preHandler: requireAgent() }, async (req, reply) => {
    const ag = req.agent!;
    const ids = getSubtreeIds(ag);
    const placeholders = ids.map(() => '?').join(',');
    const totalCards = count(`SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${placeholders})`, ...ids);
    const activeCards = count(`SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${placeholders}) AND status = 'active'`, ...ids);
    const unusedCards = count(`SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${placeholders}) AND status = 'unused'`, ...ids);
    const todayStart = new Date();
    todayStart.setHours(0, 0, 0, 0);
    const todayCards = count(
      `SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${placeholders}) AND created_at >= ?`,
      ...ids,
      todayStart.getTime(),
    );
    return ok(reply, {
      balance: ag.balance,
      level: ag.level,
      max_sub_agents: ag.max_sub_agents,
      sub_agent_count: getDirectChildrenCount(ag.id),
      total_cards: totalCards,
      active_cards: activeCards,
      unused_cards: unusedCards,
      today_cards: todayCards,
      notices: getActiveAgentNotices(),
    });
  });

  app.get('/agent/api/card-types', { preHandler: requireAgent() }, async (req, reply) => {
    const perms = getAgentCardTypePerms(req.agent!.id).filter((p) => p.agent_allowed && p.enabled);
    return ok(reply, perms);
  });

  app.post('/agent/api/cards/make', { preHandler: requireAgent() }, async (req, reply) => {
    const body = parseOr400(makeCardsSchema, req.body);
    return ok(reply, agentMakeCards(req.agent!, body, opOf(req), req.ip));
  });

  app.get('/agent/api/cards', { preHandler: requireAgent() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    const scopeIds = q.scope === 'mine' ? [req.agent!.id] : getSubtreeIds(req.agent!);
    return ok(
      reply,
      listCards({
        app_id: q.app_id || undefined,
        status: q.status || undefined,
        batch_id: q.batch_id || undefined,
        q: q.q || undefined,
        owner_agent_ids: scopeIds,
        page: p.page,
        pageSize: p.pageSize,
      }),
    );
  });

  app.get('/agent/api/cards/export', { preHandler: requireAgent() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const scopeIds = q.scope === 'mine' ? [req.agent!.id] : getSubtreeIds(req.agent!);
    const res = listCards({
      app_id: q.app_id || undefined,
      status: q.status || undefined,
      batch_id: q.batch_id || undefined,
      q: q.q || undefined,
      owner_agent_ids: scopeIds,
      page: 1,
      pageSize: 3000,
    });
    if (q.format === 'txt') {
      reply.header('Content-Type', 'text/plain; charset=utf-8');
      reply.header('Content-Disposition', 'attachment; filename="agent-cards.txt"');
      return reply.send(res.items.map((c) => c.card_key).join('\n'));
    }
    const lines = [
      '\uFEFF卡密,应用,卡种,状态,批次,备注,创建时间',
      ...res.items.map((c) =>
        [c.card_key, c.app_id, c.card_type, c.display_status, c.batch_id, c.note, new Date(c.created_at).toISOString()]
          .map(csvCell)
          .join(','),
      ),
    ];
    reply.header('Content-Type', 'text/csv; charset=utf-8');
    reply.header('Content-Disposition', 'attachment; filename="agent-cards.csv"');
    return reply.send(lines.join('\r\n'));
  });

  app.post('/agent/api/cards/batch', { preHandler: requireAgent() }, async (req, reply) => {
    const body = parseOr400(agentCardBatchSchema, req.body);
    const caps = req.agent!.capSet;
    if ((body.action === 'ban' || body.action === 'unban') && !caps.has('ban')) {
      throw new ApiError(403, '未开通封禁/解封权限', undefined, 403);
    }
    if ((body.action === 'freeze' || body.action === 'unfreeze') && !caps.has('freeze')) {
      throw new ApiError(403, '未开通冻结/解冻权限', undefined, 403);
    }
    if (body.action === 'unbind_all' && !caps.has('unbind')) {
      throw new ApiError(403, '未开通解绑权限', undefined, 403);
    }
    if (body.action === 'delete' && !caps.has('delete_unused')) {
      throw new ApiError(403, '未开通删除未使用卡密权限', undefined, 403);
    }
    return ok(reply, batchCards(body, opOf(req), req.ip, getSubtreeIds(req.agent!)));
  });

  app.post('/agent/api/cards/:id/unbind', { preHandler: requireAgent('unbind') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '卡密 ID');
    const body = (req.body ?? {}) as { hwid?: string };
    adminUnbindDevice(id, body.hwid, opOf(req), req.ip, getSubtreeIds(req.agent!));
    return ok(reply, { unbound: true });
  });

  app.get('/agent/api/sessions', { preHandler: requireAgent('online') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    return ok(
      reply,
      listSessions({
        appId: q.app_id || undefined,
        q: q.q || undefined,
        ownerAgentIds: getSubtreeIds(req.agent!),
        page: p.page,
        pageSize: p.pageSize,
      }),
    );
  });

  app.post('/agent/api/sessions/:tokenHash/kick', { preHandler: requireAgent('online') }, async (req, reply) => {
    const { tokenHash } = req.params as { tokenHash: string };
    const { items } = listSessions({ ownerAgentIds: getSubtreeIds(req.agent!), page: 1, pageSize: 500 });
    if (!items.some((s) => s.token_hash === tokenHash)) throw new ApiError(403, '无权踢出非名下会话', undefined, 403);
    return ok(reply, { kicked: kickSession(tokenHash, E.KICKED) });
  });

  // 下级代理
  app.get('/agent/api/sub-agents', { preHandler: requireAgent('sub_agent') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    return ok(reply, listAgents({ subtreeOf: req.agent!, q: q.q, page: p.page, pageSize: p.pageSize }));
  });

  app.post('/agent/api/sub-agents', { preHandler: requireAgent('sub_agent') }, async (req, reply) => {
    const body = parseOr400(createAgentSchema, req.body);
    return ok(reply, createAgent(body, opOf(req), req.ip, req.agent!));
  });

  app.put('/agent/api/sub-agents/:id', { preHandler: requireAgent('sub_agent') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '下级代理 ID');
    const body = parseOr400(updateAgentSchema, req.body);
    return ok(reply, updateAgent(id, body, opOf(req), req.ip, req.agent!));
  });

  app.post('/agent/api/sub-agents/:id/transfer', { preHandler: requireAgent('sub_agent') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '下级代理 ID');
    const body = parseOr400(transferSchema, req.body);
    return ok(reply, transferToSubAgent(req.agent!, id, body.amount, body.note ?? '', opOf(req), req.ip));
  });

  app.get('/agent/api/balance-logs', { preHandler: requireAgent() }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    return ok(reply, listBalanceLogs(req.agent!.id, p.page, p.pageSize));
  });
}

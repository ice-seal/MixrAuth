/**
 * 统一控制台代理管理、余额流水与代理公告路由（/console/api/*）。
 * 管理员（全站树）与代理商（本人 + 下级子树）共用同一套接口。
 */
import type { FastifyInstance } from 'fastify';
import { z } from 'zod';
import { count } from '../../db/index.js';
import { getActiveAgentNotices } from '../../core/audit.js';
import { requireConsole } from '../auth/index.js';
import { idParam, nullableTs, ok, opOf, paging, parseOr400 } from '../shared.js';
import {
  adjustAgentBalance,
  createAgent,
  deleteAgent,
  deleteAgentNotice,
  getAgentCardTypePerms,
  getDirectChildrenCount,
  listAgentNotices,
  listAgents,
  listBalanceLogs,
  sanitizeAgent,
  saveAgentNotice,
  transferToSubAgent,
  updateAgent,
} from './service.js';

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

const agentNoticeSchema = z.object({
  title: z.string().trim().min(1, '请输入标题').max(120),
  content: z.string().max(5000).optional(),
  type: z.enum(['info', 'warning', 'popup']).optional(),
  enabled: z.boolean().optional(),
  sort: z.number().int().min(-9999).max(9999).optional(),
  start_at: nullableTs.optional(),
  end_at: nullableTs.optional(),
});

export function registerAgentRoutes(app: FastifyInstance): void {
  // ---------- 统一代理树查询 ----------
  app.get('/console/api/agents', { preHandler: requireConsole('agents:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q, 1000);
    const principal = req.principal!;

    if (principal.kind === 'agent') {
      const ag = principal.agent!;
      const myCardCount = count('SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id = ?', ag.id);
      const subData = principal.permSet.has('agents:manage')
        ? listAgents({ subtreeOf: ag, q: q.q, page: p.page, pageSize: p.pageSize })
        : { total: 0, items: [] };
      const self = {
        ...sanitizeAgent(ag),
        sub_agent_count: getDirectChildrenCount(ag.id),
        card_count: myCardCount,
        perms: getAgentCardTypePerms(ag.id).filter((x) => x.agent_allowed && x.enabled),
      };
      return ok(reply, {
        kind: 'agent',
        ...subData,
        my_card_count: myCardCount,
        self,
      });
    }

    return ok(reply, {
      kind: 'admin',
      ...listAgents({ q: q.q, page: p.page, pageSize: p.pageSize }),
      admin_card_count: count('SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id IS NULL'),
    });
  });

  // ---------- 统一新建 / 编辑代理 ----------
  app.post('/console/api/agents', { preHandler: requireConsole('agents:manage') }, async (req, reply) => {
    const body = parseOr400(createAgentSchema, req.body);
    const byParent = req.principal!.kind === 'agent' ? req.principal!.agent! : undefined;
    return ok(reply, await createAgent(body, opOf(req), req.ip, byParent));
  });

  app.put('/console/api/agents/:id', { preHandler: requireConsole('agents:manage') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '代理 ID');
    const body = parseOr400(updateAgentSchema, req.body);
    const byParent = req.principal!.kind === 'agent' ? req.principal!.agent! : undefined;
    return ok(reply, await updateAgent(id, body, opOf(req), req.ip, byParent));
  });

  app.delete('/console/api/agents/:id', { preHandler: requireConsole('agents:delete') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '代理 ID');
    deleteAgent(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  // ---------- 资金：管理员加扣款 / 代理给下级划转 ----------
  app.post('/console/api/agents/:id/balance', { preHandler: requireConsole('agents:balance_adjust') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '代理 ID');
    const body = parseOr400(balanceAdjustSchema, req.body);
    return ok(reply, adjustAgentBalance(id, body.delta, body.note ?? '', opOf(req), req.ip));
  });

  app.post('/console/api/agents/:id/transfer', { preHandler: requireConsole('agents:transfer') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '下级代理 ID');
    const body = parseOr400(transferSchema, req.body);
    return ok(reply, transferToSubAgent(req.principal!.agent!, id, body.amount, body.note ?? '', opOf(req), req.ip));
  });

  // ---------- 统一余额流水 ----------
  app.get('/console/api/balance-logs', { preHandler: requireConsole('balance_logs:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as Record<string, string | undefined>;
    const p = paging(q);
    const principal = req.principal!;
    const agentId =
      principal.kind === 'agent'
        ? principal.agent!.id
        : q.agent_id
          ? idParam(q.agent_id, '代理 ID')
          : undefined;
    return ok(reply, listBalanceLogs(agentId, p.page, p.pageSize));
  });

  // ---------- 代理公告管理与生效查询 ----------
  app.get('/console/api/agent-notices/active', { preHandler: requireConsole('dashboard:view') }, async (_req, reply) =>
    ok(reply, getActiveAgentNotices()),
  );

  app.get('/console/api/agent-notices', { preHandler: requireConsole('agents:notices:read') }, async (_req, reply) =>
    ok(reply, listAgentNotices()),
  );

  app.post('/console/api/agent-notices', { preHandler: requireConsole('agents:notices:write') }, async (req, reply) => {
    const body = parseOr400(agentNoticeSchema, req.body);
    return ok(reply, saveAgentNotice(body, opOf(req), req.ip));
  });

  app.put('/console/api/agent-notices/:id', { preHandler: requireConsole('agents:notices:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '公告 ID');
    const body = parseOr400(agentNoticeSchema, req.body);
    return ok(reply, saveAgentNotice({ ...body, id }, opOf(req), req.ip));
  });

  app.delete('/console/api/agent-notices/:id', { preHandler: requireConsole('agents:notices:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '公告 ID');
    deleteAgentNotice(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });
}

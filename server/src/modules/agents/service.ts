/**
 * 多级代理分销服务：
 * - 物化路径 `path` 树形代理（默认最多 3 级，防循环）；
 * - 防价格倒挂（下级卡种单价 >= 上级拿货价，能力集合 <= 上级能力集合）；
 * - 余额充值、上下级 1:1 划转、代理自助制卡扣费，全量账本流水 `agent_balance_logs`；
 * - 代理公告管理。
 */
import { all, count, likeArg, one, run, transaction } from '../../db/index.js';
import type {
  AgentBalanceLogRow,
  AgentCap,
  AgentNoticeRow,
  AgentRow,
  CardTypeRow,
  Operator,
} from '../../db/types.js';
import { ALL_AGENT_CAPS } from '../../db/types.js';
import { config } from '../../config.js';
import { addLog, getAgent, getCardType } from '../../core/audit.js';
import { hashPassword } from '../../crypto/index.js';
import { ApiError, E } from '../../errors.js';
import { parseAgentCaps } from '../auth/index.js';
import { generateCards } from '../cards/service.js';

export interface AgentCardTypePerm {
  card_type_id: number;
  price: number | null;
}

export function sanitizeAgent(row: AgentRow) {
  const { pass_hash: _p, ...rest } = row;
  return {
    ...rest,
    caps: [...parseAgentCaps(row.caps)],
  };
}

export function getSubtreeIds(agent: Pick<AgentRow, 'id' | 'path'>): number[] {
  const rows = all<{ id: number }>(
    "SELECT id FROM agents WHERE status != 'deleted' AND (id = ? OR path LIKE ?)",
    agent.id,
    `${agent.path}%`,
  );
  return rows.map((r) => r.id);
}

export function getDirectChildrenCount(agentId: number): number {
  return count("SELECT COUNT(*) AS c FROM agents WHERE parent_id = ? AND status != 'deleted'", agentId);
}

export function getAgentCardTypePerms(agentId: number) {
  return all<{
    card_type_id: number;
    price: number | null;
    app_id: string;
    app_name: string;
    name: string;
    duration_seconds: number | null;
    base_price: number;
    effective_price: number;
    points: number;
    max_devices: number;
    agent_allowed: number;
    enabled: number;
  }>(
    `SELECT act.card_type_id, act.price, ct.app_id, a.name AS app_name, ct.name,
            ct.duration_seconds, ct.price AS base_price,
            COALESCE(act.price, ct.price) AS effective_price,
            ct.points, ct.max_devices, ct.agent_allowed, ct.enabled
     FROM agent_card_types act
     JOIN card_types ct ON ct.id = act.card_type_id
     JOIN apps a ON a.app_id = ct.app_id
     WHERE act.agent_id = ?
     ORDER BY ct.app_id, ct.sort, ct.id`,
    agentId,
  );
}

export function getEffectivePrice(agentId: number, cardTypeId: number): number | null {
  const row = one<{ price: number | null; base_price: number; agent_allowed: number; enabled: number }>(
    `SELECT act.price, ct.price AS base_price, ct.agent_allowed, ct.enabled
     FROM agent_card_types act
     JOIN card_types ct ON ct.id = act.card_type_id
     WHERE act.agent_id = ? AND act.card_type_id = ?`,
    agentId,
    cardTypeId,
  );
  if (!row || !row.agent_allowed || !row.enabled) return null;
  return row.price !== null ? row.price : row.base_price;
}

function normalizeCaps(caps: string[] | undefined, parentCaps?: Set<AgentCap>): AgentCap[] {
  const valid = new Set<string>(ALL_AGENT_CAPS);
  const out = [...new Set((caps ?? []).filter((c): c is AgentCap => valid.has(c)))];
  if (parentCaps) {
    for (const c of out) {
      if (!parentCaps.has(c)) throw new ApiError(E.BAD_REQUEST, `不能授予上级自身不具备的权限：${c}`);
    }
  }
  return out;
}

function setAgentPermsTx(agentId: number, perms: AgentCardTypePerm[], parentAgent?: AgentRow): void {
  const parentPermMap = new Map<number, number>();
  if (parentAgent) {
    for (const p of getAgentCardTypePerms(parentAgent.id)) {
      if (p.agent_allowed && p.enabled) parentPermMap.set(p.card_type_id, p.effective_price);
    }
  }
  run('DELETE FROM agent_card_types WHERE agent_id = ?', agentId);
  for (const p of perms) {
    const ct = getCardType(p.card_type_id);
    if (!ct || !ct.agent_allowed) throw new ApiError(E.BAD_REQUEST, `卡种 #${p.card_type_id} 不存在或未对代理开放`);
    const effPrice = p.price !== null && p.price !== undefined ? p.price : ct.price;
    if (effPrice < 0) throw new ApiError(E.BAD_REQUEST, '拿货单价不能为负数');
    if (parentAgent) {
      const parentPrice = parentPermMap.get(ct.id);
      if (parentPrice === undefined) throw new ApiError(E.BAD_REQUEST, `上级无权授权卡种「${ct.name}」`);
      if (effPrice < parentPrice) {
        throw new ApiError(E.BAD_REQUEST, `防价格倒挂：卡种「${ct.name}」的下级单价不能低于上级拿货价（${(parentPrice / 100).toFixed(2)} 元）`);
      }
    }
    run('INSERT INTO agent_card_types (agent_id, card_type_id, price) VALUES (?,?,?)', agentId, ct.id, p.price ?? null);
  }
}

export interface CreateAgentInput {
  username: string;
  password: string;
  nickname?: string;
  parent_id?: number | null;
  balance?: number;
  max_sub_agents?: number;
  expire_at?: number | null;
  note?: string;
  caps?: string[];
  perms?: AgentCardTypePerm[];
}

export function createAgent(input: CreateAgentInput, op: Operator, ip?: string, byParent?: AgentRow) {
  const exists = one<{ id: number }>('SELECT id FROM agents WHERE username = ?', input.username);
  if (exists) throw new ApiError(E.BAD_REQUEST, `代理用户名 "${input.username}" 已存在`);

  const parent = byParent ?? (input.parent_id ? getAgent(input.parent_id) : undefined);
  if ((byParent || input.parent_id) && (!parent || parent.status === 'deleted')) {
    throw new ApiError(E.BAD_REQUEST, '指定的上级代理不存在');
  }

  const level = parent ? parent.level + 1 : 1;
  if (level > config.maxAgentLevel) {
    throw new ApiError(E.BAD_REQUEST, `最多允许 ${config.maxAgentLevel} 级代理`);
  }
  if (byParent) {
    if (byParent.max_sub_agents <= 0) throw new ApiError(403, '当前代理不允许发展下级', undefined, 403);
    if (getDirectChildrenCount(byParent.id) >= byParent.max_sub_agents) {
      throw new ApiError(E.BAD_REQUEST, `已达到下级代理名额上限（${byParent.max_sub_agents}）`);
    }
  }

  const parentCaps = parent ? parseAgentCaps(parent.caps) : undefined;
  const caps = normalizeCaps(input.caps, parentCaps);
  const initBalance = Math.max(0, Math.floor(input.balance ?? 0));
  const now = Date.now();
  let newId = 0;

  transaction(() => {
    // 若由上级代理开户且带初始余额，从上级 1:1 划扣
    if (byParent && initBalance > 0) {
      const r = run('UPDATE agents SET balance = balance - ? WHERE id = ? AND balance >= ?', initBalance, byParent.id, initBalance);
      if (Number(r.changes) === 0) throw new ApiError(E.BAD_REQUEST, '余额不足，无法划转初始余额');
      const after = one<{ balance: number }>('SELECT balance FROM agents WHERE id = ?', byParent.id)!.balance;
      run(
        `INSERT INTO agent_balance_logs (agent_id, delta, balance_after, reason, note, operator_type, operator_id, operator_name, created_at)
         VALUES (?,?,?,'transfer_out',?,?,?,?,?)`,
        byParent.id,
        -initBalance,
        after,
        `创建下级代理 ${input.username} 初始划转`,
        op.type,
        op.id ?? null,
        op.name ?? '',
        now,
      );
    }

    const r = run(
      `INSERT INTO agents (username, pass_hash, nickname, status, parent_id, path, level, balance, max_sub_agents, expire_at, note, caps, created_at)
       VALUES (?,?,?,'enabled',?,?,?,?,?,?,?,?,?)`,
      input.username,
      hashPassword(input.password),
      input.nickname ?? '',
      parent?.id ?? null,
      '',
      level,
      initBalance,
      byParent ? 0 : Math.max(0, input.max_sub_agents ?? 0),
      input.expire_at ?? null,
      input.note ?? '',
      JSON.stringify(caps),
      now,
    );
    newId = Number(r.lastInsertRowid);
    const fullPath = parent ? `${parent.path}${newId}/` : `/${newId}/`;
    run('UPDATE agents SET path = ? WHERE id = ?', fullPath, newId);

    if (initBalance > 0) {
      run(
        `INSERT INTO agent_balance_logs (agent_id, delta, balance_after, reason, note, operator_type, operator_id, operator_name, created_at)
         VALUES (?,?,?,?,?,?,?,?,?)`,
        newId,
        initBalance,
        initBalance,
        byParent ? 'transfer_in' : 'recharge',
        byParent ? `来自上级 ${byParent.username} 初始划转` : '开户初始余额',
        op.type,
        op.id ?? null,
        op.name ?? '',
        now,
      );
    }

    if (input.perms && input.perms.length > 0) {
      setAgentPermsTx(newId, input.perms, parent);
    }
    addLog('agent_create', { ip, targetAgentId: newId, detail: { username: input.username, level }, operator: op });
  });

  const row = getAgent(newId)!;
  return { ...sanitizeAgent(row), perms: getAgentCardTypePerms(newId) };
}

export function listAgents(opts: { parentId?: number; subtreeOf?: AgentRow; q?: string; page: number; pageSize: number }) {
  const where: string[] = ["a.status != 'deleted'"];
  const params: (string | number)[] = [];
  if (opts.subtreeOf) {
    where.push('a.parent_id = ?');
    params.push(opts.subtreeOf.id);
  } else if (opts.parentId !== undefined) {
    where.push('a.parent_id = ?');
    params.push(opts.parentId);
  }
  if (opts.q?.trim()) {
    const like = likeArg(opts.q.trim());
    where.push("(a.username LIKE ? ESCAPE '\\' OR a.nickname LIKE ? ESCAPE '\\' OR a.note LIKE ? ESCAPE '\\')");
    params.push(like, like, like);
  }
  const sqlWhere = where.join(' AND ');
  const total = count(`SELECT COUNT(*) AS c FROM agents a WHERE ${sqlWhere}`, ...params);
  const rows = all<AgentRow & { parent_username: string | null }>(
    `SELECT a.*, p.username AS parent_username
     FROM agents a
     LEFT JOIN agents p ON p.id = a.parent_id
     WHERE ${sqlWhere}
     ORDER BY a.path ASC, a.id ASC
     LIMIT ? OFFSET ?`,
    ...params,
    opts.pageSize,
    (opts.page - 1) * opts.pageSize,
  );
  return {
    total,
    items: rows.map((r) => {
      const { parent_username, ...ag } = r;
      return {
        ...sanitizeAgent(ag),
        parent_username,
        card_count: count('SELECT COUNT(*) AS c FROM cards WHERE owner_agent_id = ?', ag.id),
        sub_agent_count: getDirectChildrenCount(ag.id),
        perms: getAgentCardTypePerms(ag.id),
      };
    }),
  };
}

export function updateAgent(
  id: number,
  patch: {
    nickname?: string;
    password?: string;
    status?: 'enabled' | 'frozen';
    max_sub_agents?: number;
    expire_at?: number | null;
    note?: string;
    caps?: string[];
    perms?: AgentCardTypePerm[];
  },
  op: Operator,
  ip?: string,
  byParent?: AgentRow,
) {
  const ag = getAgent(id);
  if (!ag || ag.status === 'deleted') throw new ApiError(E.BAD_REQUEST, '代理不存在', undefined, 404);
  if (byParent && ag.parent_id !== byParent.id) {
    throw new ApiError(403, '仅可管理自己的直属下级代理', undefined, 403);
  }
  const parent = ag.parent_id ? getAgent(ag.parent_id) : undefined;
  const parentCaps = parent ? parseAgentCaps(parent.caps) : undefined;
  const nextCaps = patch.caps !== undefined ? JSON.stringify(normalizeCaps(patch.caps, parentCaps)) : ag.caps;
  const now = Date.now();

  transaction(() => {
    run(
      `UPDATE agents SET
        nickname = ?, status = ?, max_sub_agents = ?, expire_at = ?, note = ?, caps = ?
        ${patch.password ? ', pass_hash = ?, pass_changed_at = ?' : ''}
       WHERE id = ?`,
      ...(patch.password
        ? [
            patch.nickname ?? ag.nickname,
            patch.status ?? ag.status,
            byParent ? ag.max_sub_agents : (patch.max_sub_agents ?? ag.max_sub_agents),
            patch.expire_at === undefined ? ag.expire_at : patch.expire_at,
            patch.note ?? ag.note,
            nextCaps,
            hashPassword(patch.password),
            now,
            id,
          ]
        : [
            patch.nickname ?? ag.nickname,
            patch.status ?? ag.status,
            byParent ? ag.max_sub_agents : (patch.max_sub_agents ?? ag.max_sub_agents),
            patch.expire_at === undefined ? ag.expire_at : patch.expire_at,
            patch.note ?? ag.note,
            nextCaps,
            id,
          ]),
    );
    if (patch.perms !== undefined) {
      setAgentPermsTx(id, patch.perms, parent);
    }
    addLog('agent_update', { ip, targetAgentId: id, detail: { status: patch.status, hasPass: !!patch.password }, operator: op });
  });

  const updated = getAgent(id)!;
  return { ...sanitizeAgent(updated), perms: getAgentCardTypePerms(id) };
}

export function deleteAgent(id: number, op: Operator, ip?: string): void {
  const ag = getAgent(id);
  if (!ag || ag.status === 'deleted') throw new ApiError(E.BAD_REQUEST, '代理不存在', undefined, 404);
  if (getDirectChildrenCount(id) > 0) throw new ApiError(E.BAD_REQUEST, '该代理仍有下级代理，请先处理下级代理');
  run("UPDATE agents SET status = 'deleted', pass_changed_at = ? WHERE id = ?", Date.now(), id);
  addLog('agent_delete', { ip, targetAgentId: id, detail: { username: ag.username }, operator: op });
}

export function adjustAgentBalance(id: number, delta: number, note: string, op: Operator, ip?: string) {
  const ag = getAgent(id);
  if (!ag || ag.status === 'deleted') throw new ApiError(E.BAD_REQUEST, '代理不存在', undefined, 404);
  const amt = Math.trunc(delta);
  if (amt === 0) throw new ApiError(E.BAD_REQUEST, '变动金额不能为 0');

  return transaction(() => {
    const r =
      amt > 0
        ? run('UPDATE agents SET balance = balance + ? WHERE id = ?', amt, id)
        : run('UPDATE agents SET balance = balance + ? WHERE id = ? AND balance + ? >= 0', amt, id, amt);
    if (Number(r.changes) === 0) throw new ApiError(E.BAD_REQUEST, '代理余额不足以扣减');
    const balanceAfter = one<{ balance: number }>('SELECT balance FROM agents WHERE id = ?', id)!.balance;
    run(
      `INSERT INTO agent_balance_logs (agent_id, delta, balance_after, reason, note, operator_type, operator_id, operator_name, created_at)
       VALUES (?,?,?,?,?,?,?,?,?)`,
      id,
      amt,
      balanceAfter,
      amt > 0 ? 'recharge' : 'deduct',
      note || (amt > 0 ? '管理员充值' : '管理员扣款'),
      op.type,
      op.id ?? null,
      op.name ?? '',
      Date.now(),
    );
    addLog('agent_balance', { ip, targetAgentId: id, detail: { delta: amt, balance_after: balanceAfter, note }, operator: op });
    return { balance: balanceAfter };
  });
}

export function transferToSubAgent(parent: AgentRow, childId: number, amount: number, note: string, op: Operator, ip?: string) {
  const child = getAgent(childId);
  if (!child || child.status === 'deleted' || child.parent_id !== parent.id) {
    throw new ApiError(403, '仅可向自己的直属下级代理划转余额', undefined, 403);
  }
  const amt = Math.trunc(amount);
  if (amt <= 0) throw new ApiError(E.BAD_REQUEST, '划转金额必须大于 0');

  return transaction(() => {
    const r = run('UPDATE agents SET balance = balance - ? WHERE id = ? AND balance >= ?', amt, parent.id, amt);
    if (Number(r.changes) === 0) throw new ApiError(E.BAD_REQUEST, '当前余额不足');
    run('UPDATE agents SET balance = balance + ? WHERE id = ?', amt, child.id);
    const parentAfter = one<{ balance: number }>('SELECT balance FROM agents WHERE id = ?', parent.id)!.balance;
    const childAfter = one<{ balance: number }>('SELECT balance FROM agents WHERE id = ?', child.id)!.balance;
    const now = Date.now();
    run(
      `INSERT INTO agent_balance_logs (agent_id, delta, balance_after, reason, note, operator_type, operator_id, operator_name, created_at)
       VALUES (?,?,?,'transfer_out',?,?,?,?,?)`,
      parent.id,
      -amt,
      parentAfter,
      note || `划转给下级 ${child.username}`,
      op.type,
      op.id ?? null,
      op.name ?? '',
      now,
    );
    run(
      `INSERT INTO agent_balance_logs (agent_id, delta, balance_after, reason, note, operator_type, operator_id, operator_name, created_at)
       VALUES (?,?,?,'transfer_in',?,?,?,?,?)`,
      child.id,
      amt,
      childAfter,
      note || `来自上级 ${parent.username} 划转`,
      op.type,
      op.id ?? null,
      op.name ?? '',
      now,
    );
    addLog('agent_transfer', { ip, targetAgentId: child.id, detail: { from: parent.id, amount: amt }, operator: op });
    return { balance: parentAfter, child_balance: childAfter };
  });
}

export function agentMakeCards(
  agent: AgentRow,
  input: { card_type_id: number; count: number; note?: string },
  op: Operator,
  ip?: string,
) {
  const ct = getCardType(input.card_type_id);
  if (!ct || !ct.enabled || !ct.agent_allowed) {
    throw new ApiError(E.BAD_REQUEST, '该卡种不可用或未对代理开放');
  }
  const unitPrice = getEffectivePrice(agent.id, ct.id);
  if (unitPrice === null) throw new ApiError(403, '您未被授权制作此卡种', undefined, 403);
  const totalCost = unitPrice * input.count;

  return transaction(() => {
    if (totalCost > 0) {
      const r = run('UPDATE agents SET balance = balance - ? WHERE id = ? AND balance >= ?', totalCost, agent.id, totalCost);
      if (Number(r.changes) === 0) throw new ApiError(E.BAD_REQUEST, '余额不足，请联系上级或管理员充值');
      const after = one<{ balance: number }>('SELECT balance FROM agents WHERE id = ?', agent.id)!.balance;
      run(
        `INSERT INTO agent_balance_logs (agent_id, delta, balance_after, reason, note, operator_type, operator_id, operator_name, created_at)
         VALUES (?,?,?,'make_cards',?,?,?,?,?)`,
        agent.id,
        -totalCost,
        after,
        `制卡 ${ct.name} × ${input.count}`,
        op.type,
        op.id ?? null,
        op.name ?? '',
        Date.now(),
      );
    }
    const generated = generateCards(
      {
        app_id: ct.app_id,
        card_type_id: ct.id,
        count: input.count,
        note: input.note,
        owner_agent_id: agent.id,
        cost_each: unitPrice,
      },
      op,
      ip,
    );
    const balance = one<{ balance: number }>('SELECT balance FROM agents WHERE id = ?', agent.id)!.balance;
    return { ...generated, total_cost: totalCost, balance };
  });
}

export function listBalanceLogs(agentId: number | undefined, page: number, pageSize: number) {
  const where = agentId ? 'WHERE l.agent_id = ?' : '';
  const params = agentId ? [agentId] : [];
  const total = count(`SELECT COUNT(*) AS c FROM agent_balance_logs l ${where}`, ...params);
  const items = all<AgentBalanceLogRow & { username: string }>(
    `SELECT l.*, a.username FROM agent_balance_logs l JOIN agents a ON a.id = l.agent_id ${where} ORDER BY l.id DESC LIMIT ? OFFSET ?`,
    ...params,
    pageSize,
    (page - 1) * pageSize,
  );
  return { total, items };
}

// ---------- 代理销量统计与业绩排行 ----------

export type AgentSalesRange = 'today' | '7d' | '30d' | 'month' | 'all' | 'custom';

export interface AgentSalesQuery {
  range?: AgentSalesRange;
  start_at?: number;
  end_at?: number;
  app_id?: string;
  agent_id?: number;
  include_sub?: boolean;
}

function startOfLocalDay(ts: number): number {
  const d = new Date(ts);
  d.setHours(0, 0, 0, 0);
  return d.getTime();
}

function formatMonthDay(ts: number): string {
  const d = new Date(ts);
  return `${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`;
}

export function getAgentSalesStats(q: AgentSalesQuery) {
  const now = Date.now();
  const todayStart = startOfLocalDay(now);
  const range: AgentSalesRange = q.range ?? '7d';

  let startMs: number | null = null;
  let endMs: number | null = null;
  let hourly = false;

  if (range === 'today') {
    startMs = todayStart;
    endMs = todayStart + 86400_000 - 1;
    hourly = true;
  } else if (range === '7d') {
    startMs = todayStart - 6 * 86400_000;
    endMs = now;
  } else if (range === '30d') {
    startMs = todayStart - 29 * 86400_000;
    endMs = now;
  } else if (range === 'month') {
    const d = new Date(todayStart);
    d.setDate(1);
    startMs = d.getTime();
    endMs = now;
  } else if (range === 'custom' && q.start_at && q.end_at) {
    const s = startOfLocalDay(Math.min(q.start_at, q.end_at));
    const e = startOfLocalDay(Math.max(q.start_at, q.end_at)) + 86400_000 - 1;
    startMs = s;
    endMs = e;
    if (e - s < 86400_000) hourly = true;
  }

  let scopeIds: number[] | null = null;
  if (q.agent_id !== undefined) {
    const ag = getAgent(q.agent_id);
    if (!ag || ag.status === 'deleted') throw new ApiError(E.BAD_REQUEST, '代理不存在', undefined, 404);
    scopeIds = q.include_sub ? getSubtreeIds(ag) : [ag.id];
  }

  const where: string[] = [];
  const params: (string | number)[] = [];
  if (scopeIds) {
    if (scopeIds.length === 0) {
      where.push('1 = 0');
    } else {
      where.push(`c.owner_agent_id IN (${scopeIds.map(() => '?').join(',')})`);
      params.push(...scopeIds);
    }
  } else {
    where.push('c.owner_agent_id IS NOT NULL');
  }
  if (q.app_id) {
    where.push('c.app_id = ?');
    params.push(q.app_id);
  }
  if (startMs !== null) {
    where.push('c.created_at >= ?');
    params.push(startMs);
  }
  if (endMs !== null) {
    where.push('c.created_at <= ?');
    params.push(endMs);
  }
  const sqlWhere = where.join(' AND ');

  const sumRow = one<{
    total_cards: number;
    active_cards: number;
    unused_cards: number;
    total_amount: number;
    active_agents: number;
  }>(
    `SELECT
       COUNT(*) AS total_cards,
       COALESCE(SUM(CASE WHEN c.activated_at IS NOT NULL THEN 1 ELSE 0 END), 0) AS active_cards,
       COALESCE(SUM(CASE WHEN c.status = 'unused' THEN 1 ELSE 0 END), 0) AS unused_cards,
       COALESCE(SUM(c.cost), 0) AS total_amount,
       COUNT(DISTINCT c.owner_agent_id) AS active_agents
     FROM cards c
     WHERE ${sqlWhere}`,
    ...params,
  );

  const totalCards = Number(sumRow?.total_cards ?? 0);
  const activeCards = Number(sumRow?.active_cards ?? 0);
  const unusedCards = Number(sumRow?.unused_cards ?? 0);
  const totalAmount = Number(sumRow?.total_amount ?? 0);
  const activeAgents = Number(sumRow?.active_agents ?? 0);
  const activationRate = totalCards > 0 ? Math.round((activeCards / totalCards) * 100) : 0;

  const byCardType = all<{
    app_id: string;
    card_type: string;
    cards: number;
    active: number;
    unused: number;
    amount: number;
  }>(
    `SELECT
       c.app_id,
       c.card_type,
       COUNT(*) AS cards,
       COALESCE(SUM(CASE WHEN c.activated_at IS NOT NULL THEN 1 ELSE 0 END), 0) AS active,
       COALESCE(SUM(CASE WHEN c.status = 'unused' THEN 1 ELSE 0 END), 0) AS unused,
       COALESCE(SUM(c.cost), 0) AS amount
     FROM cards c
     WHERE ${sqlWhere}
     GROUP BY c.app_id, c.card_type
     ORDER BY amount DESC, cards DESC`,
    ...params,
  ).map((r) => ({
    app_id: r.app_id,
    card_type: r.card_type,
    cards: Number(r.cards),
    active: Number(r.active),
    unused: Number(r.unused),
    amount: Number(r.amount),
  }));

  // 按代理聚合本人销量，再基于物化路径聚合团队（含全部下级）销量
  const ownMap = new Map<number, { cards: number; active: number; unused: number; amount: number }>();
  for (const r of all<{
    agent_id: number;
    cards: number;
    active: number;
    unused: number;
    amount: number;
  }>(
    `SELECT
       c.owner_agent_id AS agent_id,
       COUNT(*) AS cards,
       COALESCE(SUM(CASE WHEN c.activated_at IS NOT NULL THEN 1 ELSE 0 END), 0) AS active,
       COALESCE(SUM(CASE WHEN c.status = 'unused' THEN 1 ELSE 0 END), 0) AS unused,
       COALESCE(SUM(c.cost), 0) AS amount
     FROM cards c
     WHERE ${sqlWhere}
     GROUP BY c.owner_agent_id`,
    ...params,
  )) {
    ownMap.set(Number(r.agent_id), {
      cards: Number(r.cards),
      active: Number(r.active),
      unused: Number(r.unused),
      amount: Number(r.amount),
    });
  }

  const agentRows = scopeIds
    ? all<{
        id: number;
        username: string;
        nickname: string;
        level: number;
        parent_id: number | null;
        path: string;
        status: string;
        parent_username: string | null;
      }>(
        `SELECT a.id, a.username, a.nickname, a.level, a.parent_id, a.path, a.status, p.username AS parent_username
         FROM agents a
         LEFT JOIN agents p ON p.id = a.parent_id
         WHERE a.status != 'deleted' AND a.id IN (${scopeIds.map(() => '?').join(',')})`,
        ...scopeIds,
      )
    : all<{
        id: number;
        username: string;
        nickname: string;
        level: number;
        parent_id: number | null;
        path: string;
        status: string;
        parent_username: string | null;
      }>(
        `SELECT a.id, a.username, a.nickname, a.level, a.parent_id, a.path, a.status, p.username AS parent_username
         FROM agents a
         LEFT JOIN agents p ON p.id = a.parent_id
         WHERE a.status != 'deleted'`,
      );

  const byAgent = agentRows
    .map((a) => {
      const own = ownMap.get(a.id) ?? { cards: 0, active: 0, unused: 0, amount: 0 };
      let teamCards = 0;
      let teamActive = 0;
      let teamUnused = 0;
      let teamAmount = 0;
      for (const b of agentRows) {
        if (b.id === a.id || (a.path && b.path.startsWith(a.path))) {
          const s = ownMap.get(b.id);
          if (s) {
            teamCards += s.cards;
            teamActive += s.active;
            teamUnused += s.unused;
            teamAmount += s.amount;
          }
        }
      }
      return {
        agent_id: a.id,
        username: a.username,
        nickname: a.nickname,
        level: a.level,
        parent_username: a.parent_username,
        status: a.status,
        own_cards: own.cards,
        own_active: own.active,
        own_unused: own.unused,
        own_amount: own.amount,
        team_cards: teamCards,
        team_active: teamActive,
        team_unused: teamUnused,
        team_amount: teamAmount,
      };
    })
    .sort(
      (x, y) =>
        y.team_amount - x.team_amount ||
        y.team_cards - x.team_cards ||
        y.own_amount - x.own_amount ||
        y.own_cards - x.own_cards ||
        x.agent_id - y.agent_id,
    );

  // 趋势序列：今日/单日按 24 小时分桶，多日按天分桶（all 展示近 30 天）
  const trendStart = startMs !== null ? startMs : todayStart - 29 * 86400_000;
  const trendEnd = endMs !== null ? endMs : now;
  const trendWhere = [...where];
  const trendParams = [...params];
  if (startMs === null) {
    trendWhere.push('c.created_at >= ?');
    trendParams.push(trendStart);
  }
  const cardRows = all<{ created_at: number; activated_at: number | null; cost: number }>(
    `SELECT c.created_at, c.activated_at, c.cost FROM cards c WHERE ${trendWhere.join(' AND ')}`,
    ...trendParams,
  );

  const trend: Array<{ label: string; cards: number; active: number; amount: number }> = [];
  if (hourly) {
    const buckets = Array.from({ length: 24 }, (_, hour) => ({
      label: `${String(hour).padStart(2, '0')}:00`,
      cards: 0,
      active: 0,
      amount: 0,
    }));
    for (const r of cardRows) {
      const idx = Math.floor((r.created_at - trendStart) / 3600_000);
      if (idx >= 0 && idx < 24) {
        buckets[idx]!.cards += 1;
        if (r.activated_at !== null) buckets[idx]!.active += 1;
        buckets[idx]!.amount += Number(r.cost ?? 0);
      }
    }
    trend.push(...buckets);
  } else {
    const startDay = startOfLocalDay(trendStart);
    const endDay = startOfLocalDay(trendEnd);
    const totalDays = Math.min(90, Math.max(1, Math.floor((endDay - startDay) / 86400_000) + 1));
    const effectiveStart = endDay - (totalDays - 1) * 86400_000;
    const buckets = Array.from({ length: totalDays }, (_, i) => ({
      label: formatMonthDay(effectiveStart + i * 86400_000),
      cards: 0,
      active: 0,
      amount: 0,
    }));
    for (const r of cardRows) {
      const idx = Math.floor((startOfLocalDay(r.created_at) - effectiveStart) / 86400_000);
      if (idx >= 0 && idx < totalDays) {
        buckets[idx]!.cards += 1;
        if (r.activated_at !== null) buckets[idx]!.active += 1;
        buckets[idx]!.amount += Number(r.cost ?? 0);
      }
    }
    trend.push(...buckets);
  }

  return {
    range,
    granularity: hourly ? 'hour' : 'day',
    start_at: startMs,
    end_at: endMs,
    summary: {
      total_cards: totalCards,
      active_cards: activeCards,
      unused_cards: unusedCards,
      total_amount: totalAmount,
      active_agents: activeAgents,
      activation_rate: activationRate,
    },
    trend,
    by_card_type: byCardType,
    by_agent: byAgent,
  };
}

// ---------- 代理公告 ----------

export function listAgentNotices(): AgentNoticeRow[] {
  return all<AgentNoticeRow>('SELECT * FROM agent_notices ORDER BY sort ASC, id DESC');
}

export function saveAgentNotice(
  input: {
    id?: number;
    title: string;
    content?: string;
    type?: 'info' | 'warning' | 'popup';
    enabled?: boolean;
    sort?: number;
    start_at?: number | null;
    end_at?: number | null;
  },
  op: Operator,
  ip?: string,
): AgentNoticeRow {
  if (input.id) {
    const cur = one<AgentNoticeRow>('SELECT * FROM agent_notices WHERE id = ?', input.id);
    if (!cur) throw new ApiError(E.BAD_REQUEST, '代理公告不存在', undefined, 404);
    run(
      'UPDATE agent_notices SET title = ?, content = ?, type = ?, enabled = ?, sort = ?, start_at = ?, end_at = ? WHERE id = ?',
      input.title,
      input.content ?? cur.content,
      input.type ?? cur.type,
      input.enabled === undefined ? cur.enabled : input.enabled ? 1 : 0,
      input.sort ?? cur.sort,
      input.start_at === undefined ? cur.start_at : input.start_at,
      input.end_at === undefined ? cur.end_at : input.end_at,
      input.id,
    );
    addLog('agent_notice_update', { ip, detail: { id: input.id, title: input.title }, operator: op });
    return one<AgentNoticeRow>('SELECT * FROM agent_notices WHERE id = ?', input.id)!;
  }
  const r = run(
    'INSERT INTO agent_notices (title, content, type, enabled, sort, start_at, end_at, created_at) VALUES (?,?,?,?,?,?,?,?)',
    input.title,
    input.content ?? '',
    input.type ?? 'info',
    input.enabled === false ? 0 : 1,
    input.sort ?? 0,
    input.start_at ?? null,
    input.end_at ?? null,
    Date.now(),
  );
  const id = Number(r.lastInsertRowid);
  addLog('agent_notice_create', { ip, detail: { id, title: input.title }, operator: op });
  return one<AgentNoticeRow>('SELECT * FROM agent_notices WHERE id = ?', id)!;
}

export function deleteAgentNotice(id: number, op: Operator, ip?: string): void {
  const cur = one<AgentNoticeRow>('SELECT * FROM agent_notices WHERE id = ?', id);
  if (!cur) throw new ApiError(E.BAD_REQUEST, '代理公告不存在', undefined, 404);
  run('DELETE FROM agent_notices WHERE id = ?', id);
  addLog('agent_notice_delete', { ip, detail: { id, title: cur.title }, operator: op });
}

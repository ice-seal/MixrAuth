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
import { addLog, getAgent, getApp, getCardType } from '../../core/audit.js';
import { hashPasswordAsync } from '../../crypto/index.js';
import { ApiError, E } from '../../errors.js';
import { getAgentAncestorIds, parseAgentCaps, resolveEffectiveAgentState } from '../auth/index.js';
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
  if (!agent.path) return [agent.id];
  const rows = all<{ id: number }>(
    "SELECT id FROM agents WHERE status != 'deleted' AND (id = ? OR path GLOB ?)",
    agent.id,
    `${agent.path}*`,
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
  const seen = new Set<number>();
  for (const p of perms) {
    if (seen.has(p.card_type_id)) {
      throw new ApiError(E.BAD_REQUEST, `存在重复的卡种配置（卡种 #${p.card_type_id}）`);
    }
    seen.add(p.card_type_id);
  }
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

/** 向上游改价或撤权时，自顶向下级联回收下级已撤卡种并抬高低于上级底价的下级拿货价（防价格倒挂绕过） */
function cascadeAgentPermsDownTx(agentId: number, agentPath: string): void {
  if (!agentPath) return;
  const descendants = all<AgentRow>(
    "SELECT * FROM agents WHERE status != 'deleted' AND path GLOB ? AND id != ? ORDER BY level ASC, id ASC",
    `${agentPath}*`,
    agentId,
  );
  if (descendants.length === 0) return;

  const effectiveByAgent = new Map<number, Map<number, number>>();
  const rootMap = new Map<number, number>();
  for (const p of getAgentCardTypePerms(agentId)) {
    // 保留暂时停用卡种的归属，避免卡种临时停用期间编辑上级误删下级授权
    if (p.agent_allowed) rootMap.set(p.card_type_id, p.effective_price);
  }
  effectiveByAgent.set(agentId, rootMap);

  for (const desc of descendants) {
    const parentMap = (desc.parent_id ? effectiveByAgent.get(desc.parent_id) : undefined) ?? new Map<number, number>();
    const descRows = all<{ id: number; card_type_id: number; price: number | null; base_price: number }>(
      `SELECT act.id, act.card_type_id, act.price, ct.price AS base_price
       FROM agent_card_types act
       JOIN card_types ct ON ct.id = act.card_type_id
       WHERE act.agent_id = ?`,
      desc.id,
    );
    const nextMap = new Map<number, number>();
    for (const r of descRows) {
      const parentPrice = parentMap.get(r.card_type_id);
      if (parentPrice === undefined) {
        run('DELETE FROM agent_card_types WHERE id = ?', r.id);
        continue;
      }
      const curEff = r.price !== null ? r.price : r.base_price;
      if (curEff < parentPrice) {
        run('UPDATE agent_card_types SET price = ? WHERE id = ?', parentPrice, r.id);
        nextMap.set(r.card_type_id, parentPrice);
      } else {
        nextMap.set(r.card_type_id, curEff);
      }
    }
    effectiveByAgent.set(desc.id, nextMap);
  }
}

/** 上级能力缩减时，自顶向下级联裁剪所有后代代理不再被允许的能力 */
function cascadeAgentCapsDownTx(agentId: number, agentPath: string, allowedCaps: Set<AgentCap>): void {
  if (!agentPath) return;
  const descendants = all<Pick<AgentRow, 'id' | 'caps'>>(
    "SELECT id, caps FROM agents WHERE status != 'deleted' AND path GLOB ? AND id != ?",
    `${agentPath}*`,
    agentId,
  );
  for (const desc of descendants) {
    const cur = [...parseAgentCaps(desc.caps)];
    const filtered = cur.filter((c) => allowedCaps.has(c));
    if (filtered.length !== cur.length) {
      run('UPDATE agents SET caps = ? WHERE id = ?', JSON.stringify(filtered), desc.id);
    }
  }
}

/** 上级缩短到期时间时，自顶向下级联收敛所有后代代理的到期时间，防止下级编辑陷入死锁 */
function cascadeAgentExpireDownTx(agentId: number, agentPath: string, expireAt: number | null): void {
  if (!agentPath || expireAt === null) return;
  run(
    "UPDATE agents SET expire_at = ? WHERE status != 'deleted' AND path GLOB ? AND id != ? AND (expire_at IS NULL OR expire_at > ?)",
    expireAt,
    `${agentPath}*`,
    agentId,
    expireAt,
  );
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

export async function createAgent(input: CreateAgentInput, op: Operator, ip?: string, byParent?: AgentRow) {
  const exists = one<{ id: number }>('SELECT id FROM agents WHERE username = ?', input.username);
  if (exists) throw new ApiError(E.BAD_REQUEST, `代理用户名 "${input.username}" 已存在`);
  const adminExists = one<{ id: number }>('SELECT id FROM admins WHERE username = ?', input.username);
  if (adminExists) throw new ApiError(E.BAD_REQUEST, `用户名 "${input.username}" 已被管理员占用`);

  const parent = byParent ?? (input.parent_id ? getAgent(input.parent_id) : undefined);
  if ((byParent || input.parent_id) && (!parent || parent.status === 'deleted')) {
    throw new ApiError(E.BAD_REQUEST, '指定的上级代理不存在');
  }
  if (parent && parent.status !== 'enabled') {
    throw new ApiError(E.BAD_REQUEST, '上级代理已被冻结，无法在其名下新建下级');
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
  let targetExpireAt = input.expire_at ?? null;
  if (parent && parent.expire_at !== null) {
    if (targetExpireAt === null) {
      if (byParent) targetExpireAt = parent.expire_at;
      else throw new ApiError(E.BAD_REQUEST, '上级代理有到期时间限制，下级代理不能设为永久有效');
    } else if (targetExpireAt > parent.expire_at) {
      throw new ApiError(E.BAD_REQUEST, '下级代理到期时间不能晚于上级代理到期时间');
    }
  }
  const initBalance = Math.max(0, Math.floor(input.balance ?? 0));
  const passHash = await hashPasswordAsync(input.password);
  const now = Date.now();
  // 允许具备发展下级权限且未达最大层级的上级代理为直属下级分配发展名额（上限不超过自身名额）
  const maxSubAgents = byParent
    ? level < config.maxAgentLevel && caps.includes('sub_agent')
      ? Math.max(0, Math.min(byParent.max_sub_agents, Math.floor(input.max_sub_agents ?? 0)))
      : 0
    : Math.max(0, Math.floor(input.max_sub_agents ?? 0));
  let newId = 0;

  transaction(() => {
    if (one<{ id: number }>('SELECT id FROM agents WHERE username = ?', input.username)) {
      throw new ApiError(E.BAD_REQUEST, `代理用户名 "${input.username}" 已存在`);
    }
    if (one<{ id: number }>('SELECT id FROM admins WHERE username = ?', input.username)) {
      throw new ApiError(E.BAD_REQUEST, `用户名 "${input.username}" 已被管理员占用`);
    }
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
      passHash,
      input.nickname ?? '',
      parent?.id ?? null,
      '',
      level,
      initBalance,
      maxSubAgents,
      targetExpireAt,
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
    if (opts.subtreeOf.path) {
      where.push('a.path GLOB ? AND a.id != ?');
      params.push(`${opts.subtreeOf.path}*`, opts.subtreeOf.id);
    } else {
      where.push('a.parent_id = ?');
      params.push(opts.subtreeOf.id);
    }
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
  if (rows.length === 0) return { total, items: [] };

  // 批量聚合当前页代理的卡密数、直属下级数与授权卡种，消除 3×N 查询
  const ids = rows.map((r) => r.id);
  const ph = ids.map(() => '?').join(',');
  const cardCounts = new Map<number, number>(
    all<{ owner_agent_id: number; c: number }>(
      `SELECT owner_agent_id, COUNT(*) AS c FROM cards WHERE owner_agent_id IN (${ph}) GROUP BY owner_agent_id`,
      ...ids,
    ).map((r) => [r.owner_agent_id, Number(r.c)]),
  );
  const subCounts = new Map<number, number>(
    all<{ parent_id: number; c: number }>(
      `SELECT parent_id, COUNT(*) AS c FROM agents WHERE parent_id IN (${ph}) AND status != 'deleted' GROUP BY parent_id`,
      ...ids,
    ).map((r) => [r.parent_id, Number(r.c)]),
  );
  const permsByAgent = new Map<number, ReturnType<typeof getAgentCardTypePerms>>();
  const permRows = all<ReturnType<typeof getAgentCardTypePerms>[number] & { agent_id: number }>(
    `SELECT act.agent_id, act.card_type_id, act.price, ct.app_id, a.name AS app_name, ct.name,
            ct.duration_seconds, ct.price AS base_price,
            COALESCE(act.price, ct.price) AS effective_price,
            ct.points, ct.max_devices, ct.agent_allowed, ct.enabled
     FROM agent_card_types act
     JOIN card_types ct ON ct.id = act.card_type_id
     JOIN apps a ON a.app_id = ct.app_id
     WHERE act.agent_id IN (${ph})
     ORDER BY ct.app_id, ct.sort, ct.id`,
    ...ids,
  );
  for (const pr of permRows) {
    const { agent_id, ...rest } = pr;
    const list = permsByAgent.get(agent_id);
    if (list) list.push(rest);
    else permsByAgent.set(agent_id, [rest]);
  }

  return {
    total,
    items: rows.map((r) => {
      const { parent_username, ...ag } = r;
      return {
        ...sanitizeAgent(ag),
        parent_username,
        card_count: cardCounts.get(ag.id) ?? 0,
        sub_agent_count: subCounts.get(ag.id) ?? 0,
        perms: permsByAgent.get(ag.id) ?? [],
      };
    }),
  };
}

export async function updateAgent(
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
  const nextCapsArr = patch.caps !== undefined ? normalizeCaps(patch.caps, parentCaps) : [...parseAgentCaps(ag.caps)];
  const nextCaps = patch.caps !== undefined ? JSON.stringify(nextCapsArr) : ag.caps;

  const nextStatus = patch.status ?? ag.status;
  let nextFrozenOp = ag.frozen_op;
  if (patch.status === 'frozen' && ag.status !== 'frozen') {
    nextFrozenOp = byParent ? `agent:${byParent.id}` : `admin:${op.name ?? ''}`;
  } else if (patch.status === 'enabled' && ag.status === 'frozen') {
    if (byParent && ag.frozen_op && !ag.frozen_op.startsWith('agent:')) {
      throw new ApiError(403, '该下级代理已被管理员冻结，无权自行解冻', undefined, 403);
    }
    nextFrozenOp = null;
  }

  const nextExpireAt = patch.expire_at === undefined ? ag.expire_at : patch.expire_at;
  if (parent && parent.expire_at !== null) {
    if (nextExpireAt === null || nextExpireAt > parent.expire_at) {
      throw new ApiError(E.BAD_REQUEST, '下级代理到期时间不能晚于上级代理到期时间');
    }
  }

  const nextMaxSub = byParent
    ? patch.max_sub_agents === undefined
      ? ag.max_sub_agents
      : ag.level < config.maxAgentLevel && nextCapsArr.includes('sub_agent')
        ? Math.max(0, Math.min(byParent.max_sub_agents, Math.floor(patch.max_sub_agents)))
        : 0
    : Math.max(0, Math.floor(patch.max_sub_agents ?? ag.max_sub_agents));

  const nextPassHash = patch.password ? await hashPasswordAsync(patch.password) : null;
  const now = Date.now();

  transaction(() => {
    run(
      `UPDATE agents SET
        nickname = ?, status = ?, frozen_op = ?, max_sub_agents = ?, expire_at = ?, note = ?, caps = ?
        ${nextPassHash ? ', pass_hash = ?, pass_changed_at = ?' : ''}
       WHERE id = ?`,
      ...(nextPassHash
        ? [
            patch.nickname ?? ag.nickname,
            nextStatus,
            nextFrozenOp,
            nextMaxSub,
            nextExpireAt,
            patch.note ?? ag.note,
            nextCaps,
            nextPassHash,
            now,
            id,
          ]
        : [
            patch.nickname ?? ag.nickname,
            nextStatus,
            nextFrozenOp,
            nextMaxSub,
            nextExpireAt,
            patch.note ?? ag.note,
            nextCaps,
            id,
          ]),
    );
    if (patch.expire_at !== undefined && nextExpireAt !== null) {
      cascadeAgentExpireDownTx(id, ag.path, nextExpireAt);
    }
    if (patch.caps !== undefined) {
      cascadeAgentCapsDownTx(id, ag.path, new Set(nextCapsArr));
    }
    if (patch.perms !== undefined) {
      setAgentPermsTx(id, patch.perms, parent);
      cascadeAgentPermsDownTx(id, ag.path);
    }
    addLog('agent_update', { ip, targetAgentId: id, detail: { status: patch.status, hasPass: !!patch.password, expire_at: nextExpireAt }, operator: op });
  });

  const updated = getAgent(id)!;
  return { ...sanitizeAgent(updated), perms: getAgentCardTypePerms(id) };
}

export function deleteAgent(id: number, op: Operator, ip?: string): void {
  const ag = getAgent(id);
  if (!ag || ag.status === 'deleted') throw new ApiError(E.BAD_REQUEST, '代理不存在', undefined, 404);
  if (getDirectChildrenCount(id) > 0) throw new ApiError(E.BAD_REQUEST, '该代理仍有下级代理，请先处理下级代理');
  if (ag.balance > 0) throw new ApiError(E.BAD_REQUEST, '该代理尚有未结清余额，请先清零余额后再删除');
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
  if (child.status !== 'enabled') {
    throw new ApiError(E.BAD_REQUEST, '目标下级代理已冻结，无法划转余额');
  }
  if (child.expire_at !== null && child.expire_at <= Date.now()) {
    throw new ApiError(E.BAD_REQUEST, '目标下级代理已过期，无法划转余额');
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
  const appRow = getApp(ct.app_id);
  if (!appRow || appRow.status === 'disabled' || appRow.frozen_at !== null) {
    throw new ApiError(E.BAD_REQUEST, '目标应用已停用或处于冻结状态，暂时无法制卡');
  }
  const state = resolveEffectiveAgentState(agent);
  if (!state.ok) throw new ApiError(state.code, state.message, undefined, state.httpStatus);

  const unitPrice = getEffectivePrice(agent.id, ct.id);
  if (unitPrice === null) throw new ApiError(403, '您未被授权制作此卡种', undefined, 403);

  // 校验整条祖先链依然拥有该卡种授权且不低于祖先拿货价（防价格倒挂与撤权绕过）
  for (const ancId of getAgentAncestorIds(agent)) {
    const ancPrice = getEffectivePrice(ancId, ct.id);
    if (ancPrice === null) {
      throw new ApiError(403, '上级代理已失去该卡种授权，暂时无法制卡', undefined, 403);
    }
    if (unitPrice < ancPrice) {
      throw new ApiError(403, '当前卡种单价低于上级拿货价，请联系上级重新配置单价', undefined, 403);
    }
  }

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
    const nextStart = input.start_at === undefined ? cur.start_at : input.start_at;
    const nextEnd = input.end_at === undefined ? cur.end_at : input.end_at;
    if (nextStart !== null && nextEnd !== null && nextStart >= nextEnd) {
      throw new ApiError(E.BAD_REQUEST, '结束时间必须晚于开始时间');
    }
    run(
      'UPDATE agent_notices SET title = ?, content = ?, type = ?, enabled = ?, sort = ?, start_at = ?, end_at = ? WHERE id = ?',
      input.title,
      input.content ?? cur.content,
      input.type ?? cur.type,
      input.enabled === undefined ? cur.enabled : input.enabled ? 1 : 0,
      input.sort ?? cur.sort,
      nextStart,
      nextEnd,
      input.id,
    );
    addLog('agent_notice_update', { ip, detail: { id: input.id, title: input.title }, operator: op });
    return one<AgentNoticeRow>('SELECT * FROM agent_notices WHERE id = ?', input.id)!;
  }
  const nextStart = input.start_at ?? null;
  const nextEnd = input.end_at ?? null;
  if (nextStart !== null && nextEnd !== null && nextStart >= nextEnd) {
    throw new ApiError(E.BAD_REQUEST, '结束时间必须晚于开始时间');
  }
  const r = run(
    'INSERT INTO agent_notices (title, content, type, enabled, sort, start_at, end_at, created_at) VALUES (?,?,?,?,?,?,?,?)',
    input.title,
    input.content ?? '',
    input.type ?? 'info',
    input.enabled === false ? 0 : 1,
    input.sort ?? 0,
    nextStart,
    nextEnd,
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

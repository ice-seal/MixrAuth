/**
 * 统一控制台鉴权与 RBAC 权限模块（/console/api/auth/*）。
 * 管理员（admins）与代理商（agents）共用单登录入口、统一 Principal、细粒度 Permission 码与 DataScope。
 */
import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import { z } from 'zod';
import { config } from '../../config.js';
import { all, one, run } from '../../db/index.js';
import { getSystemSettings } from '../../db/settings.js';
import type { AdminRole, AdminRow, AgentCap, AgentRow } from '../../db/types.js';
import {
  DUMMY_PASS_HASH,
  hashPasswordAsync,
  signJwt,
  verifyJwt,
  verifyPasswordAsync,
} from '../../crypto/index.js';
import {
  captchaInfo,
  captchaRequired,
  checkLoginCaptcha,
  clearLoginFail,
  loginThrottled,
  recordLoginFail,
  rememberGoodIp,
} from '../../crypto/captcha.js';
import { addLog } from '../../core/audit.js';
import { ApiError, E } from '../../errors.js';
import { fail, LOGIN_RATE_CONFIG, ok, parseOr400 } from '../shared.js';

export type Permission =
  | 'dashboard:view'
  | 'apps:read'
  | 'apps:write'
  | 'apps:delete'
  | 'card_types:read'
  | 'card_types:write'
  | 'cards:read'
  | 'cards:generate'
  | 'cards:make'
  | 'cards:freeze'
  | 'cards:ban'
  | 'cards:unbind'
  | 'cards:delete'
  | 'cards:manage_advanced'
  | 'agents:read'
  | 'agents:manage'
  | 'agents:delete'
  | 'agents:balance_adjust'
  | 'agents:transfer'
  | 'agents:notices:read'
  | 'agents:notices:write'
  | 'balance_logs:read'
  | 'sessions:read'
  | 'sessions:kick'
  | 'cloud:read'
  | 'cloud:write'
  | 'functions:write'
  | 'security:read'
  | 'security:write'
  | 'admins:manage'
  | 'settings:read'
  | 'settings:write';

export interface ConsoleScope {
  type: 'all' | 'subtree';
  agentId?: number;
  agentPath?: string;
  level?: number;
  maxSubAgents?: number;
}

export interface ConsolePrincipal {
  kind: 'admin' | 'agent';
  id: number;
  username: string;
  nickname: string;
  role: AdminRole | 'agent';
  permissions: Permission[];
  permSet: Set<Permission>;
  scope: ConsoleScope;
  admin?: AdminRow;
  agent?: AgentRow & { capSet: Set<AgentCap> };
}

declare module 'fastify' {
  interface FastifyRequest {
    principal?: ConsolePrincipal;
    admin?: AdminRow;
    agent?: AgentRow & { capSet: Set<AgentCap> };
  }
}

function bearerToken(req: FastifyRequest): string | null {
  const h = req.headers.authorization;
  if (!h || !h.startsWith('Bearer ')) return null;
  const t = h.slice(7).trim();
  return t || null;
}

export function parseAgentCaps(raw: string): Set<AgentCap> {
  try {
    const arr = JSON.parse(raw);
    if (Array.isArray(arr)) return new Set(arr.filter((x): x is AgentCap => typeof x === 'string') as AgentCap[]);
  } catch {
    /* ignore */
  }
  return new Set();
}

const VIEWER_PERMS: Permission[] = [
  'dashboard:view',
  'apps:read',
  'card_types:read',
  'cards:read',
  'agents:read',
  'agents:notices:read',
  'balance_logs:read',
  'sessions:read',
  'cloud:read',
  'security:read',
  'settings:read',
];

const ADMIN_WRITE_PERMS: Permission[] = [
  ...VIEWER_PERMS,
  'apps:write',
  'card_types:write',
  'cards:generate',
  'cards:freeze',
  'cards:ban',
  'cards:unbind',
  'cards:delete',
  'cards:manage_advanced',
  'agents:manage',
  'agents:delete',
  'agents:balance_adjust',
  'agents:notices:write',
  'sessions:kick',
  'cloud:write',
  'security:write',
];

const SUPER_ADMIN_PERMS: Permission[] = [
  ...ADMIN_WRITE_PERMS,
  'apps:delete',
  'functions:write',
  'admins:manage',
  'settings:write',
];

export function computeAdminPermissions(role: AdminRole): Permission[] {
  if (role === 'super_admin') return [...SUPER_ADMIN_PERMS];
  if (role === 'admin') return [...ADMIN_WRITE_PERMS];
  return [...VIEWER_PERMS];
}

export function computeAgentPermissions(caps: Set<AgentCap>): Permission[] {
  const perms: Permission[] = [
    'dashboard:view',
    'card_types:read',
    'cards:read',
    'cards:make',
    'agents:read',
    'balance_logs:read',
  ];
  if (caps.has('freeze')) perms.push('cards:freeze');
  if (caps.has('ban')) perms.push('cards:ban');
  if (caps.has('unbind')) perms.push('cards:unbind');
  if (caps.has('delete_unused')) perms.push('cards:delete');
  if (caps.has('online')) perms.push('sessions:read', 'sessions:kick');
  if (caps.has('sub_agent')) perms.push('agents:manage', 'agents:transfer');
  return perms;
}

export function buildAdminPrincipal(admin: AdminRow): ConsolePrincipal {
  const permissions = computeAdminPermissions(admin.role);
  return {
    kind: 'admin',
    id: admin.id,
    username: admin.username,
    nickname: admin.username,
    role: admin.role,
    permissions,
    permSet: new Set(permissions),
    scope: { type: 'all' },
    admin,
  };
}

export function getAgentAncestorIds(agent: Pick<AgentRow, 'id' | 'path'>): number[] {
  if (!agent.path) return [];
  const out: number[] = [];
  for (const part of agent.path.split('/')) {
    if (!part) continue;
    const id = Number(part);
    if (Number.isInteger(id) && id > 0 && id !== agent.id) out.push(id);
  }
  return out;
}

export function resolveEffectiveAgentState(
  agent: AgentRow,
  now = Date.now(),
): { ok: true; effectiveCaps: Set<AgentCap> } | { ok: false; code: number; message: string; httpStatus: number } {
  if (agent.status === 'deleted') return { ok: false, code: E.NOT_LOGGED_IN, message: '代理账号不存在', httpStatus: 401 };
  if (agent.status === 'frozen') return { ok: false, code: E.FROZEN, message: '代理账号已被冻结', httpStatus: 403 };
  if (agent.expire_at !== null && agent.expire_at <= now) {
    return { ok: false, code: E.CARD_EXPIRED, message: '代理账号已到期', httpStatus: 403 };
  }
  const effectiveCaps = parseAgentCaps(agent.caps);
  const ancestorIds = getAgentAncestorIds(agent);
  if (ancestorIds.length > 0) {
    const rows = all<AgentRow>(
      `SELECT * FROM agents WHERE id IN (${ancestorIds.map(() => '?').join(',')})`,
      ...ancestorIds,
    );
    const byId = new Map(rows.map((r) => [r.id, r]));
    for (const ancId of ancestorIds) {
      const anc = byId.get(ancId);
      if (!anc || anc.status === 'deleted') {
        return { ok: false, code: E.NOT_LOGGED_IN, message: '上级代理账号已失效', httpStatus: 401 };
      }
      if (anc.status === 'frozen') {
        return { ok: false, code: E.FROZEN, message: '上级代理账号已被冻结', httpStatus: 403 };
      }
      if (anc.expire_at !== null && anc.expire_at <= now) {
        return { ok: false, code: E.CARD_EXPIRED, message: '上级代理账号已到期', httpStatus: 403 };
      }
      const ancCaps = parseAgentCaps(anc.caps);
      for (const c of [...effectiveCaps]) {
        if (!ancCaps.has(c)) effectiveCaps.delete(c);
      }
    }
  }
  return { ok: true, effectiveCaps };
}

export function buildAgentPrincipal(agent: AgentRow, overrideCapSet?: Set<AgentCap>): ConsolePrincipal {
  const capSet = overrideCapSet ?? parseAgentCaps(agent.caps);
  const permissions = computeAgentPermissions(capSet);
  return {
    kind: 'agent',
    id: agent.id,
    username: agent.username,
    nickname: agent.nickname || agent.username,
    role: 'agent',
    permissions,
    permSet: new Set(permissions),
    scope: {
      type: 'subtree',
      agentId: agent.id,
      agentPath: agent.path,
      level: agent.level,
      maxSubAgents: agent.max_sub_agents,
    },
    agent: { ...agent, capSet },
  };
}

export function principalToPublic(p: ConsolePrincipal) {
  const settings = getSystemSettings();
  return {
    id: p.id,
    kind: p.kind,
    username: p.username,
    nickname: p.nickname,
    role: p.role,
    permissions: p.permissions,
    scope: p.scope,
    last_login_at: p.admin?.last_login_at ?? p.agent?.last_login_at ?? null,
    agent_profile: p.agent
      ? {
          balance: p.agent.balance,
          level: p.agent.level,
          max_sub_agents: p.agent.max_sub_agents,
          expire_at: p.agent.expire_at,
          caps: [...p.agent.capSet],
        }
      : undefined,
    brand_name: settings.brand_name,
    site_url: settings.site_url,
    version: config.version,
    max_agent_level: config.maxAgentLevel,
  };
}

function isTokenIssuedBeforePasswordChange(claims: { iat: number; iat_ms?: number }, passChangedAt: number | null): boolean {
  if (!passChangedAt) return false;
  if (typeof claims.iat_ms === 'number') return claims.iat_ms < passChangedAt;
  return claims.iat * 1000 < passChangedAt - 1000;
}

/**
 * 统一控制台鉴权守卫：校验 Bearer JWT、账号实时状态以及细粒度权限码。
 */
export function requireConsole(required?: Permission | Permission[]) {
  const reqList = required ? (Array.isArray(required) ? required : [required]) : [];
  return async (req: FastifyRequest, reply: FastifyReply) => {
    const token = bearerToken(req);
    if (!token) return fail(reply, E.NOT_LOGGED_IN, '请先登录控制台', 401);
    const claims = verifyJwt(token);
    if (!claims || (claims.kind !== 'admin' && claims.kind !== 'agent')) {
      return fail(reply, E.NOT_LOGGED_IN, '登录已失效，请重新登录', 401);
    }

    let principal: ConsolePrincipal;
    if (claims.kind === 'admin') {
      const admin = one<AdminRow>('SELECT * FROM admins WHERE id = ?', claims.uid);
      if (!admin) return fail(reply, E.NOT_LOGGED_IN, '账号不存在或已被删除', 401);
      if (isTokenIssuedBeforePasswordChange(claims, admin.pass_changed_at)) {
        return fail(reply, E.NOT_LOGGED_IN, '密码已修改，请重新登录', 401);
      }
      principal = buildAdminPrincipal(admin);
      req.admin = admin;
    } else {
      const agent = one<AgentRow>('SELECT * FROM agents WHERE id = ?', claims.uid);
      if (!agent) return fail(reply, E.NOT_LOGGED_IN, '代理账号不存在', 401);
      const state = resolveEffectiveAgentState(agent);
      if (!state.ok) return fail(reply, state.code, state.message, state.httpStatus);
      if (isTokenIssuedBeforePasswordChange(claims, agent.pass_changed_at)) {
        return fail(reply, E.NOT_LOGGED_IN, '密码已修改，请重新登录', 401);
      }
      principal = buildAgentPrincipal(agent, state.effectiveCaps);
      req.agent = principal.agent;
    }

    if (reqList.length > 0 && !reqList.every((p) => principal.permSet.has(p))) {
      return fail(reply, 403, '当前账号无权限执行此操作', 403);
    }
    req.principal = principal;
  };
}

const loginSchema = z.object({
  username: z.string().trim().min(1, '请输入用户名').max(64),
  password: z.string().min(1, '请输入密码').max(128),
  account_type: z.enum(['auto', 'admin', 'agent']).optional(),
  captcha_id: z.string().optional(),
  captcha_code: z.string().optional(),
});

const changePasswordSchema = z.object({
  old_password: z.string().min(1, '请输入原密码'),
  new_password: z.string().min(8, '新密码至少 8 位').max(128),
});

export function registerAuthRoutes(app: FastifyInstance): void {
  app.get(
    '/console/api/auth/captcha',
    { config: LOGIN_RATE_CONFIG(Math.max(60, config.rateLoginPerMin * 3)) },
    async (_req, reply) => ok(reply, captchaInfo()),
  );

  app.post('/console/api/auth/login', { config: LOGIN_RATE_CONFIG(config.rateLoginPerMin) }, async (req, reply) => {
    const body = parseOr400(loginSchema, req.body);
    const ip = req.ip;
    const mode = body.account_type ?? 'auto';

    if (loginThrottled('console', ip, body.username)) {
      return fail(reply, E.RATE_LIMIT, '密码错误次数过多，请 15 分钟后再试', 429);
    }
    const capErr = checkLoginCaptcha('console', ip, body.username, body.captcha_id, body.captcha_code);
    if (capErr) {
      return fail(reply, E.BAD_REQUEST, capErr, 400, { captcha_required: true });
    }

    const admin = mode !== 'agent' ? one<AdminRow>('SELECT * FROM admins WHERE username = ?', body.username) : undefined;
    const agent =
      mode !== 'admin'
        ? one<AgentRow>("SELECT * FROM agents WHERE username = ? AND status != 'deleted'", body.username)
        : undefined;

    const [adminPassOk, agentPassOk] = await Promise.all([
      verifyPasswordAsync(body.password, admin?.pass_hash ?? DUMMY_PASS_HASH),
      verifyPasswordAsync(body.password, agent?.pass_hash ?? DUMMY_PASS_HASH),
    ]);
    const adminOk = adminPassOk && !!admin;
    const agentOk = agentPassOk && !!agent;

    if (adminOk && agentOk) {
      return fail(reply, E.BAD_REQUEST, '检测到同名管理员与代理账号，请选择登录身份', 409, {
        ambiguous_account: true,
      });
    }

    if (adminOk && admin) {
      clearLoginFail('console', ip, body.username);
      rememberGoodIp('console', ip, body.username);
      const now = Date.now();
      run('UPDATE admins SET last_login_at = ? WHERE id = ?', now, admin.id);
      const updated = { ...admin, last_login_at: now };
      const principal = buildAdminPrincipal(updated);
      const token = signJwt({ kind: 'admin', uid: admin.id, username: admin.username, role: admin.role });
      addLog('admin_login', { ip, operator: { type: 'admin', id: admin.id, name: admin.username } });
      return ok(reply, {
        token,
        user: principalToPublic(principal),
      });
    }

    if (agentOk && agent) {
      const state = resolveEffectiveAgentState(agent);
      if (!state.ok) return fail(reply, state.code, state.message, state.httpStatus);
      clearLoginFail('console', ip, body.username);
      rememberGoodIp('console', ip, body.username);
      const now = Date.now();
      run('UPDATE agents SET last_login_at = ?, last_ip = ? WHERE id = ?', now, ip, agent.id);
      const updated = { ...agent, last_login_at: now, last_ip: ip };
      const principal = buildAgentPrincipal(updated, state.effectiveCaps);
      const token = signJwt({ kind: 'agent', uid: agent.id, username: agent.username });
      addLog('agent_login', { ip, operator: { type: 'agent', id: agent.id, name: agent.username } });
      return ok(reply, {
        token,
        user: principalToPublic(principal),
      });
    }

    recordLoginFail('console', ip, body.username);
    addLog('console_login_fail', { ip, detail: { username: body.username }, operator: { type: 'system', name: body.username } });
    return fail(reply, E.BAD_REQUEST, '用户名或密码错误', 401, {
      captcha_required: captchaRequired('console', ip, body.username),
    });
  });

  app.get('/console/api/auth/me', { preHandler: requireConsole() }, async (req, reply) => {
    return ok(reply, principalToPublic(req.principal!));
  });

  app.post(
    '/console/api/auth/password',
    { preHandler: requireConsole(), config: LOGIN_RATE_CONFIG(config.rateLoginPerMin) },
    async (req, reply) => {
      const body = parseOr400(changePasswordSchema, req.body);
      const p = req.principal!;
      const now = Date.now();
      if (p.kind === 'admin') {
        const a = p.admin!;
        if (!(await verifyPasswordAsync(body.old_password, a.pass_hash))) {
          throw new ApiError(E.BAD_REQUEST, '原密码不正确');
        }
        const nextHash = await hashPasswordAsync(body.new_password);
        run('UPDATE admins SET pass_hash = ?, pass_changed_at = ? WHERE id = ?', nextHash, now, a.id);
        addLog('admin_change_password', { ip: req.ip, operator: { type: 'admin', id: a.id, name: a.username } });
      } else {
        const ag = p.agent!;
        if (!(await verifyPasswordAsync(body.old_password, ag.pass_hash))) {
          throw new ApiError(E.BAD_REQUEST, '原密码不正确');
        }
        const nextHash = await hashPasswordAsync(body.new_password);
        run('UPDATE agents SET pass_hash = ?, pass_changed_at = ? WHERE id = ?', nextHash, now, ag.id);
        addLog('agent_change_password', { ip: req.ip, operator: { type: 'agent', id: ag.id, name: ag.username } });
      }
      return ok(reply, { changed: true });
    },
  );
}

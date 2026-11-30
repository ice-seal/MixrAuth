/**
 * 管理员与代理商鉴权中间件 + 登录 / 验证码 / 个人信息 / 修改密码路由。
 */
import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import { z } from 'zod';
import { config } from '../../config.js';
import { one, run } from '../../db/index.js';
import type { AdminRole, AdminRow, AgentCap, AgentRow } from '../../db/types.js';
import { DUMMY_PASS_HASH, hashPassword, signJwt, verifyJwt, verifyPassword } from '../../crypto/index.js';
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

declare module 'fastify' {
  interface FastifyRequest {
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

export function requireAdmin(roles?: AdminRole[]) {
  return async (req: FastifyRequest, reply: FastifyReply) => {
    const token = bearerToken(req);
    if (!token) return fail(reply, E.NOT_LOGGED_IN, '请先登录管理后台', 401);
    const claims = verifyJwt(token);
    if (!claims || claims.kind !== 'admin') return fail(reply, E.NOT_LOGGED_IN, '登录已失效，请重新登录', 401);
    const admin = one<AdminRow>('SELECT * FROM admins WHERE id = ?', claims.uid);
    if (!admin) return fail(reply, E.NOT_LOGGED_IN, '账号不存在或已被删除', 401);
    if (admin.pass_changed_at && claims.iat * 1000 < admin.pass_changed_at - 1000) {
      return fail(reply, E.NOT_LOGGED_IN, '密码已修改，请重新登录', 401);
    }
    if (roles && !roles.includes(admin.role)) {
      return fail(reply, 403, '当前角色无权限执行此操作', 403);
    }
    req.admin = admin;
  };
}

export function requireAgent(requiredCap?: AgentCap) {
  return async (req: FastifyRequest, reply: FastifyReply) => {
    const token = bearerToken(req);
    if (!token) return fail(reply, E.NOT_LOGGED_IN, '请先登录代理后台', 401);
    const claims = verifyJwt(token);
    if (!claims || claims.kind !== 'agent') return fail(reply, E.NOT_LOGGED_IN, '登录已失效，请重新登录', 401);
    const agent = one<AgentRow>('SELECT * FROM agents WHERE id = ?', claims.uid);
    if (!agent || agent.status === 'deleted') return fail(reply, E.NOT_LOGGED_IN, '代理账号不存在', 401);
    if (agent.status === 'frozen') return fail(reply, E.FROZEN, '代理账号已被冻结', 403);
    if (agent.expire_at && agent.expire_at <= Date.now()) return fail(reply, E.CARD_EXPIRED, '代理账号已到期', 403);
    if (agent.pass_changed_at && claims.iat * 1000 < agent.pass_changed_at - 1000) {
      return fail(reply, E.NOT_LOGGED_IN, '密码已修改，请重新登录', 401);
    }
    const capSet = parseAgentCaps(agent.caps);
    if (requiredCap && !capSet.has(requiredCap)) {
      return fail(reply, 403, '当前代理未开通此权限', 403);
    }
    req.agent = { ...agent, capSet };
  };
}

const loginSchema = z.object({
  username: z.string().trim().min(1, '请输入用户名').max(64),
  password: z.string().min(1, '请输入密码').max(128),
  captcha_id: z.string().optional(),
  captcha_code: z.string().optional(),
});

const changePasswordSchema = z.object({
  old_password: z.string().min(1, '请输入原密码'),
  new_password: z.string().min(8, '新密码至少 8 位').max(128),
});

export function registerAuthRoutes(app: FastifyInstance): void {
  // ---------- 管理员认证 ----------
  app.get('/admin/api/captcha', async (_req, reply) => ok(reply, captchaInfo()));

  app.post('/admin/api/login', { config: LOGIN_RATE_CONFIG(config.rateLoginPerMin) }, async (req, reply) => {
    const body = parseOr400(loginSchema, req.body);
    const ip = req.ip;
    if (loginThrottled('admin', ip, body.username)) {
      return fail(reply, E.RATE_LIMIT, '密码错误次数过多，请 15 分钟后再试', 429);
    }
    const capErr = checkLoginCaptcha('admin', ip, body.username, body.captcha_id, body.captcha_code);
    if (capErr) {
      return fail(reply, E.BAD_REQUEST, capErr, 400, { captcha_required: true });
    }
    const admin = one<AdminRow>('SELECT * FROM admins WHERE username = ?', body.username);
    const valid = verifyPassword(body.password, admin?.pass_hash ?? DUMMY_PASS_HASH) && !!admin;
    if (!valid) {
      recordLoginFail('admin', ip, body.username);
      addLog('admin_login_fail', { ip, detail: { username: body.username }, operator: { type: 'system', name: body.username } });
      return fail(reply, E.BAD_REQUEST, '用户名或密码错误', 401, {
        captcha_required: captchaRequired('admin', ip, body.username),
      });
    }
    clearLoginFail('admin', ip, body.username);
    rememberGoodIp('admin', ip, body.username);
    const now = Date.now();
    run('UPDATE admins SET last_login_at = ? WHERE id = ?', now, admin.id);
    const token = signJwt({ kind: 'admin', uid: admin.id, username: admin.username, role: admin.role });
    addLog('admin_login', { ip, operator: { type: 'admin', id: admin.id, name: admin.username } });
    return ok(reply, {
      token,
      admin: { id: admin.id, username: admin.username, role: admin.role, last_login_at: now },
    });
  });

  app.get('/admin/api/me', { preHandler: requireAdmin() }, async (req, reply) => {
    const a = req.admin!;
    return ok(reply, { id: a.id, username: a.username, role: a.role, last_login_at: a.last_login_at });
  });

  app.post('/admin/api/password', { preHandler: requireAdmin() }, async (req, reply) => {
    const body = parseOr400(changePasswordSchema, req.body);
    const a = req.admin!;
    if (!verifyPassword(body.old_password, a.pass_hash)) {
      throw new ApiError(E.BAD_REQUEST, '原密码不正确');
    }
    const now = Date.now();
    run('UPDATE admins SET pass_hash = ?, pass_changed_at = ? WHERE id = ?', hashPassword(body.new_password), now, a.id);
    addLog('admin_change_password', { ip: req.ip, operator: { type: 'admin', id: a.id, name: a.username } });
    return ok(reply, { changed: true });
  });

  // ---------- 代理认证 ----------
  app.get('/agent/api/captcha', async (_req, reply) => ok(reply, captchaInfo()));

  app.post('/agent/api/login', { config: LOGIN_RATE_CONFIG(config.rateLoginPerMin) }, async (req, reply) => {
    const body = parseOr400(loginSchema, req.body);
    const ip = req.ip;
    if (loginThrottled('agent', ip, body.username)) {
      return fail(reply, E.RATE_LIMIT, '密码错误次数过多，请 15 分钟后再试', 429);
    }
    const capErr = checkLoginCaptcha('agent', ip, body.username, body.captcha_id, body.captcha_code);
    if (capErr) {
      return fail(reply, E.BAD_REQUEST, capErr, 400, { captcha_required: true });
    }
    const agent = one<AgentRow>("SELECT * FROM agents WHERE username = ? AND status != 'deleted'", body.username);
    const valid = verifyPassword(body.password, agent?.pass_hash ?? DUMMY_PASS_HASH) && !!agent;
    if (!valid) {
      recordLoginFail('agent', ip, body.username);
      return fail(reply, E.BAD_REQUEST, '用户名或密码错误', 401, {
        captcha_required: captchaRequired('agent', ip, body.username),
      });
    }
    if (agent.status === 'frozen') return fail(reply, E.FROZEN, '代理账号已被冻结', 403);
    if (agent.expire_at && agent.expire_at <= Date.now()) return fail(reply, E.CARD_EXPIRED, '代理账号已到期', 403);

    clearLoginFail('agent', ip, body.username);
    rememberGoodIp('agent', ip, body.username);
    const now = Date.now();
    run('UPDATE agents SET last_login_at = ?, last_ip = ? WHERE id = ?', now, ip, agent.id);
    const token = signJwt({ kind: 'agent', uid: agent.id, username: agent.username });
    addLog('agent_login', { ip, operator: { type: 'agent', id: agent.id, name: agent.username } });
    return ok(reply, {
      token,
      agent: {
        id: agent.id,
        username: agent.username,
        nickname: agent.nickname,
        level: agent.level,
        balance: agent.balance,
        max_sub_agents: agent.max_sub_agents,
        expire_at: agent.expire_at,
        caps: [...parseAgentCaps(agent.caps)],
      },
    });
  });

  app.get('/agent/api/me', { preHandler: requireAgent() }, async (req, reply) => {
    const ag = req.agent!;
    return ok(reply, {
      id: ag.id,
      username: ag.username,
      nickname: ag.nickname,
      level: ag.level,
      balance: ag.balance,
      max_sub_agents: ag.max_sub_agents,
      expire_at: ag.expire_at,
      caps: [...ag.capSet],
      last_login_at: ag.last_login_at,
    });
  });

  app.post('/agent/api/password', { preHandler: requireAgent() }, async (req, reply) => {
    const body = parseOr400(changePasswordSchema, req.body);
    const ag = req.agent!;
    if (!verifyPassword(body.old_password, ag.pass_hash)) {
      throw new ApiError(E.BAD_REQUEST, '原密码不正确');
    }
    const now = Date.now();
    run('UPDATE agents SET pass_hash = ?, pass_changed_at = ? WHERE id = ?', hashPassword(body.new_password), now, ag.id);
    addLog('agent_change_password', { ip: req.ip, operator: { type: 'agent', id: ag.id, name: ag.username } });
    return ok(reply, { changed: true });
  });
}

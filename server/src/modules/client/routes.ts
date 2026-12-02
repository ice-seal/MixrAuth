/**
 * MixrAuth 客户端无状态签名协议路由（/api/v1/*）：
 * - 请求头：X-App-Id、X-Nonce（8~64 位随机串）、可选 Authorization: Bearer <token>；
 * - 响应体：{ code, msg, ts, nonce, data }；
 * - 响应头：X-Sig = Base64(ECDSA_P256_SHA256_IEEE_P1363(app.sign_priv, "MIXRAUTH-V1|<app_id>|<endpoint>|<nonce>|<raw_body>"))；
 * - 零握手、零自定义对称加密、SQLite 持久化会话、客户端零三方库即可验签。
 */
import fs from 'node:fs';
import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import { z } from 'zod';
import { config } from '../../config.js';
import {
  addLog,
  addLogSurviving,
  getActiveAnnouncements,
  getApp,
  getCard,
  getVars,
  isBlacklisted,
} from '../../core/audit.js';
import { compareVersion, denyCode } from '../../core/card-state.js';
import { count, one, run } from '../../db/index.js';
import { getSystemSettings } from '../../db/settings.js';
import type { AppRow, CardRow, SessionRow, TrialRow } from '../../db/types.js';
import { signResponse } from '../../crypto/index.js';
import { ApiError, E, EMSG } from '../../errors.js';
import { callFunction } from '../apps/functions.js';
import {
  blobPath,
  getResourceByName,
  issueDownloadToken,
  listResources,
  resolveDownloadToken,
} from '../apps/resources.js';
import {
  clientConsumePoints,
  clientHeartbeat,
  clientLogin,
  clientQueryCard,
  clientTrial,
  clientUnbindCard,
  deleteCardDataEntry,
  getCardDataMap,
  maybeAutoUnban,
  setCardDataEntry,
} from '../cards/service.js';
import { authenticateSession, deleteSession, kickCard } from '../cards/sessions.js';
import { parseOr400 } from '../shared.js';

const NONCE_RE = /^[A-Za-z0-9_-]{8,64}$/;
const NONCE_TTL_MS = 5 * 60_000;
const MAX_NONCE_CACHE = 50_000;
const usedNonces = new Map<string, number>();

function checkAndRecordNonce(key: string): void {
  const now = Date.now();
  const prev = usedNonces.get(key);
  if (prev !== undefined && prev > now) {
    throw new ApiError(E.BAD_REQUEST, '检测到重复请求，请刷新 X-Nonce 后重试');
  }
  if (usedNonces.size >= MAX_NONCE_CACHE) {
    for (const [k, exp] of usedNonces) {
      if (exp <= now) usedNonces.delete(k);
    }
    if (usedNonces.size >= MAX_NONCE_CACHE) {
      const oldest = usedNonces.keys().next().value;
      if (oldest !== undefined) usedNonces.delete(oldest);
    }
  }
  usedNonces.set(key, now + NONCE_TTL_MS);
}

interface V2Context {
  req: FastifyRequest;
  app: AppRow;
  session?: SessionRow;
  card?: CardRow;
  trial?: TrialRow;
  ip: string;
}

function sendSigned(
  reply: FastifyReply,
  app: AppRow,
  endpoint: string,
  nonce: string,
  code: number,
  msg: string,
  data?: Record<string, unknown> | null,
) {
  const payload = {
    code,
    msg,
    ts: Date.now(),
    nonce,
    data: data ?? null,
  };
  const rawBody = JSON.stringify(payload);
  const sig = signResponse(app.sign_priv, app.app_id, endpoint, nonce, rawBody);
  reply
    .code(200)
    .header('Content-Type', 'application/json; charset=utf-8')
    .header('Cache-Control', 'no-store')
    .header('X-Sig', sig)
    .send(rawBody);
}

function bearerToken(req: FastifyRequest): string | null {
  const h = req.headers.authorization;
  if (!h || !h.startsWith('Bearer ')) return null;
  const t = h.slice(7).trim();
  return t || null;
}

function verifySessionEntitlement(app: AppRow, session: SessionRow, ip: string): { card?: CardRow; trial?: TrialRow } {
  if (isBlacklisted(app.app_id, 'hwid', session.hwid)) {
    addLogSurviving('blacklist_hit', { appId: app.app_id, cardKey: session.card_key, ip, detail: { hwid: session.hwid } });
    throw new ApiError(E.BLACKLISTED);
  }
  if (app.status === 'disabled') throw new ApiError(E.APP_DISABLED);
  if (app.status === 'maintenance') {
    throw new ApiError(E.APP_MAINTENANCE, app.maintenance_msg || '应用维护中', { maintenance_msg: app.maintenance_msg });
  }
  if (app.frozen_at !== null) throw new ApiError(E.FROZEN);

  const now = Date.now();
  if (session.is_trial) {
    const trial = one<TrialRow>('SELECT * FROM trials WHERE app_id = ? AND hwid = ?', app.app_id, session.hwid);
    if (!trial || trial.expire_at <= now) throw new ApiError(E.TRIAL_ENDED);
    return { trial };
  }
  if (!session.card_key) throw new ApiError(E.SESSION_INVALID);
  const raw = getCard(session.card_key);
  if (!raw || raw.app_id !== app.app_id) throw new ApiError(E.CARD_NOT_FOUND);
  const card = maybeAutoUnban(raw, now);
  const denied = denyCode(card, false, now);
  if (denied !== null) throw new ApiError(denied);
  const bound = count('SELECT COUNT(*) AS c FROM card_devices WHERE card_id = ? AND hwid = ?', card.id, session.hwid) > 0;
  if (!bound) throw new ApiError(E.HWID_MISMATCH);
  return { card };
}

function requireActiveCardForSession(app: AppRow, session: SessionRow, ip: string, resolvedCard?: CardRow): CardRow {
  if (session.is_trial || !session.card_key) {
    throw new ApiError(E.BAD_REQUEST, '试用会话不支持此操作');
  }
  if (resolvedCard) return resolvedCard;
  return verifySessionEntitlement(app, session, ip).card!;
}

// ---------- Zod 参数校验 ----------

const initBody = z.object({
  version: z.string().trim().max(32).optional(),
  hwid: z.string().trim().max(128).optional(),
});

const loginBody = z.object({
  card_key: z.string().trim().min(1, '请输入卡密').max(128),
  hwid: z.string().trim().min(1, '缺少设备码').max(128),
  version: z.string().trim().max(32).optional(),
  binary_hash: z.string().trim().max(128).optional(),
});

const trialBody = z.object({
  hwid: z.string().trim().min(1, '缺少设备码').max(128),
  version: z.string().trim().max(32).optional(),
  binary_hash: z.string().trim().max(128).optional(),
});

const heartbeatBody = z.object({
  vars_version: z.number().int().optional(),
});

const queryBody = z.object({
  card_key: z.string().trim().min(1, '请输入卡密').max(128),
  hwid: z.string().trim().max(128).optional(),
});

const unbindBody = z.object({
  card_key: z.string().trim().min(1, '请输入卡密').max(128),
  hwid: z.string().trim().min(1, '缺少设备码').max(128),
});

const checkUpdateBody = z.object({
  version: z.string().trim().max(32).optional(),
});

const consumePointsBody = z.object({
  amount: z.number().int().positive('扣点数必须大于 0').max(100_000),
  reason: z.string().max(128).optional(),
});

const callBody = z.object({
  name: z.string().trim().min(1, '缺少云函数名').max(64),
  params: z.unknown().optional(),
});

const cardDataBody = z.object({
  op: z.enum(['get', 'set', 'del']),
  key: z.string().trim().max(64).optional(),
  value: z.string().max(16384).optional(),
});

const resourceTokenBody = z.object({
  name: z.string().trim().min(1, '缺少资源名').max(64),
});

const reportBody = z.object({
  type: z.enum(['warn', 'report']).default('warn'),
  reason: z.string().trim().min(1, '缺少上报原因').max(128),
  detail: z.string().max(1024).optional(),
  ban_card: z.boolean().optional(),
});

export function registerClientRoutes(fastify: FastifyInstance): void {
  const rateCfg = {
    rateLimit: {
      max: config.rateApiPerMin,
      timeWindow: '1 minute',
    },
  };

  function signedPost(
    endpoint: string,
    opts: {
      auth: boolean;
      skipEntitlementCheck?: boolean;
      replayGuard?: boolean;
      msg?: string | ((data: Record<string, unknown>) => string);
    },
    handler: (ctx: V2Context) => Promise<Record<string, unknown>> | Record<string, unknown>,
  ): void {
    fastify.post(endpoint, { config: rateCfg }, async (req, reply) => {
      const appId = String(req.headers['x-app-id'] ?? '').trim();
      const nonce = String(req.headers['x-nonce'] ?? '').trim();

      if (!appId) {
        return reply.code(400).send({ code: E.BAD_REQUEST, msg: '缺少请求头 X-App-Id', ts: Date.now(), nonce, data: null });
      }
      if (!NONCE_RE.test(nonce)) {
        return reply.code(400).send({
          code: E.BAD_REQUEST,
          msg: '请求头 X-Nonce 不合法（需 8-64 位字母/数字/_/-）',
          ts: Date.now(),
          nonce,
          data: null,
        });
      }

      const appRow = getApp(appId);
      if (!appRow) {
        return reply.code(404).send({ code: E.APP_DISABLED, msg: EMSG[E.APP_DISABLED], ts: Date.now(), nonce, data: null });
      }

      try {
        if (isBlacklisted(appRow.app_id, 'ip', req.ip)) {
          addLogSurviving('blacklist_hit', { appId: appRow.app_id, ip: req.ip, detail: { endpoint, type: 'ip' } });
          throw new ApiError(E.BLACKLISTED);
        }
        if (opts.replayGuard) {
          checkAndRecordNonce(`${appRow.app_id}:${endpoint}:${nonce}`);
        }
        let session: SessionRow | undefined;
        let card: CardRow | undefined;
        let trial: TrialRow | undefined;
        if (opts.auth) {
          const token = bearerToken(req);
          if (!token) throw new ApiError(E.NOT_LOGGED_IN);
          session = authenticateSession(appRow.app_id, token);
          if (!opts.skipEntitlementCheck) {
            const ent = verifySessionEntitlement(appRow, session, req.ip);
            card = ent.card;
            trial = ent.trial;
          }
        }
        const data = await handler({ req, app: appRow, session, card, trial, ip: req.ip });
        const okMsg = typeof opts.msg === 'function' ? opts.msg(data) : (opts.msg ?? 'ok');
        return sendSigned(reply, appRow, endpoint, nonce, E.OK, okMsg, data);
      } catch (err) {
        if (err instanceof ApiError) {
          return sendSigned(reply, appRow, endpoint, nonce, err.code, err.message, err.data ?? null);
        }
        req.log.error({ err, endpoint, appId }, 'v2 endpoint error');
        return sendSigned(reply, appRow, endpoint, nonce, E.BAD_REQUEST, '服务端内部错误', null);
      }
    });
  }

  // 0. 无状态应用初始化（按 X-App-Id 拉取该应用的公共策略、心跳间隔、解绑扣时、试用开关、更新与公告）
  signedPost('/api/v1/init', { auth: false, msg: '初始化成功' }, ({ req, app, ip }) => {
    const b = parseOr400(initBody, req.body ?? {});
    if (b.hwid && isBlacklisted(app.app_id, 'hwid', b.hwid)) {
      addLogSurviving('blacklist_hit', { appId: app.app_id, ip, detail: { hwid: b.hwid, endpoint: '/api/v1/init' } });
      throw new ApiError(E.BLACKLISTED);
    }
    const hasUpdate = !!b.version && !!app.latest_version && compareVersion(b.version, app.latest_version) < 0;
    return {
      brand_name: getSystemSettings().brand_name,
      app_id: app.app_id,
      app_name: app.name,
      status: app.status,
      maintenance_msg: app.maintenance_msg,
      frozen: app.frozen_at !== null,
      heartbeat_interval: app.heartbeat_interval,
      allow_multi_login: Boolean(app.allow_multi_login),
      max_unbinds: app.max_unbinds,
      unbind_deduct_hours: app.unbind_deduct_hours,
      trial_enabled: Boolean(app.trial_enabled),
      trial_seconds: app.trial_seconds,
      integrity_mode: app.integrity_mode,
      update: {
        latest_version: app.latest_version,
        min_version: app.min_version,
        force_update: Boolean(app.force_update),
        update_url: app.update_url,
        update_notes: app.update_notes,
        update_md5: app.update_md5,
        has_update: hasUpdate,
      },
      announcements: getActiveAnnouncements(app.app_id),
      server_time: Date.now(),
    };
  });

  // 1. 卡密登录/激活
  signedPost('/api/v1/login', { auth: false, replayGuard: true, msg: '登录成功' }, ({ req, app, ip }) => {
    const b = parseOr400(loginBody, req.body);
    return clientLogin({ app, ...b, ip });
  });

  // 2. 免费试用
  signedPost('/api/v1/trial', { auth: false, replayGuard: true, msg: '免费试用已开启' }, ({ req, app, ip }) => {
    const b = parseOr400(trialBody, req.body);
    return clientTrial({ app, ...b, ip });
  });

  // 3. 心跳保活（含变量热更新与心跳间隔同步，复用前置鉴权结果避免重复查库）
  signedPost('/api/v1/heartbeat', { auth: true, msg: '心跳正常' }, ({ req, app, session, card, trial, ip }) => {
    const b = parseOr400(heartbeatBody, req.body ?? {});
    const isTrial = Boolean(session!.is_trial);
    const preVerified = isTrial
      ? trial
        ? { expireAt: trial.expire_at, points: null, pointsTotal: null }
        : undefined
      : card
        ? { expireAt: card.expire_at, points: card.points, pointsTotal: card.points_total }
        : undefined;
    return clientHeartbeat({
      app,
      tokenHash: session!.token_hash,
      cardKey: session!.card_key,
      hwid: session!.hwid,
      isTrial,
      varsVersion: b.vars_version,
      ip,
      preVerified,
    });
  });

  // 4. 退出登录
  signedPost('/api/v1/logout', { auth: true, skipEntitlementCheck: true, msg: '已退出登录' }, ({ session }) => {
    deleteSession(session!.token_hash);
    return { logged_out: true };
  });

  // 5. 卡密查询（含解绑扣时与免费解绑剩余预告）
  signedPost('/api/v1/query', { auth: false, msg: '查询成功' }, ({ req, app }) => {
    const b = parseOr400(queryBody, req.body);
    return clientQueryCard(app, b.card_key, b.hwid);
  });

  // 6. 自助解绑（返回实际扣除小时数）
  signedPost(
    '/api/v1/unbind',
    {
      auth: false,
      replayGuard: true,
      msg: (d) =>
        d.free_unbind
          ? '解绑成功（使用免费次数）'
          : Number(d.deduct_hours) > 0
            ? `解绑成功（已扣除 ${d.deduct_hours} 小时）`
            : '解绑成功',
    },
    ({ req, app, ip }) => {
      const b = parseOr400(unbindBody, req.body);
      return clientUnbindCard(app, b.card_key, b.hwid, ip);
    },
  );

  // 7. 版本检查
  signedPost(
    '/api/v1/check-update',
    {
      auth: false,
      msg: (d) => (d.has_update ? `发现新版本 v${d.latest_version}` : '当前已是最新版本'),
    },
    ({ req, app }) => {
      const b = parseOr400(checkUpdateBody, req.body ?? {});
      const hasUpdate = !!b.version && !!app.latest_version && compareVersion(b.version, app.latest_version) < 0;
      return {
        latest_version: app.latest_version,
        min_version: app.min_version,
        force_update: Boolean(app.force_update),
        update_url: app.update_url,
        update_notes: app.update_notes,
        update_md5: app.update_md5,
        has_update: hasUpdate,
      };
    },
  );

  // 8. 客户端公告
  signedPost('/api/v1/announcements', { auth: false, msg: '获取公告成功' }, ({ app }) => ({
    announcements: getActiveAnnouncements(app.app_id),
  }));

  // 9. 拉取远程变量
  signedPost('/api/v1/vars', { auth: true, msg: '远程变量已刷新' }, ({ app, session }) => ({
    vars_version: app.vars_version,
    vars: getVars(app.app_id, Boolean(session!.is_trial)),
  }));

  // 10. 扣点
  signedPost('/api/v1/consume-points', { auth: true, replayGuard: true, msg: '扣点成功' }, ({ req, app, session, card, ip }) => {
    const activeCard = requireActiveCardForSession(app, session!, ip, card);
    const b = parseOr400(consumePointsBody, req.body);
    return clientConsumePoints(app.app_id, activeCard.card_key, b.amount, b.reason ?? '', ip);
  });

  // 11. 调用服务端云函数
  signedPost('/api/v1/call', { auth: true, replayGuard: true, msg: '云函数执行成功' }, async ({ req, app, session, card, trial, ip }) => {
    const b = parseOr400(callBody, req.body);
    const s = session!;
    let cardType = '免费试用';
    let expireAt: number | null = null;
    let points: number | null = null;
    if (s.is_trial) {
      if (!trial || trial.expire_at <= Date.now()) throw new ApiError(E.TRIAL_ENDED);
      expireAt = trial.expire_at;
    } else {
      const activeCard = requireActiveCardForSession(app, s, ip, card);
      cardType = activeCard.card_type;
      expireAt = activeCard.expire_at;
      points = activeCard.points;
    }
    return callFunction(
      {
        appId: app.app_id,
        cardKey: s.card_key,
        cardType,
        hwid: s.hwid,
        isTrial: Boolean(s.is_trial),
        expireAt,
        points,
        version: s.version,
        ip,
      },
      b.name,
      b.params ?? {},
    );
  });

  // 12. 卡密云端 KV 存取
  signedPost('/api/v1/card-data', { auth: true, replayGuard: true, msg: '操作成功' }, ({ req, app, session, card, ip }) => {
    const activeCard = requireActiveCardForSession(app, session!, ip, card);
    const b = parseOr400(cardDataBody, req.body);
    if (b.op === 'get') {
      const data = getCardDataMap(activeCard.id);
      if (b.key) {
        return { key: b.key, value: data[b.key] ?? null, exists: Object.prototype.hasOwnProperty.call(data, b.key), data };
      }
      return { data };
    }
    if (!b.key) throw new ApiError(E.BAD_REQUEST, '缺少数据键名 key');
    if (b.op === 'set') {
      setCardDataEntry(activeCard.id, b.key, b.value ?? '', false);
      return { saved: true };
    }
    deleteCardDataEntry(activeCard.id, b.key, false);
    return { deleted: true };
  });

  // 13. 可下载资源列表（试用会话仅可见 trial_visible = 1 的资源）
  signedPost('/api/v1/resources', { auth: true, msg: '获取资源列表成功' }, ({ app, session }) => ({
    resources: listResources(app.app_id, true, Boolean(session!.is_trial)).map((r) => ({
      name: r.name,
      filename: r.filename,
      size: r.size,
      md5: r.md5,
      sha256: r.blob_sha256,
      content_type: r.content_type,
      remark: r.remark,
      updated_at: r.updated_at,
    })),
  }));

  // 14. 申请资源流式下载令牌（单次消费 + 同时签发 SHA-256 与 MD5 摘要）
  signedPost('/api/v1/resource-token', { auth: true, msg: '资源令牌已签发' }, ({ req, app, session }) => {
    const b = parseOr400(resourceTokenBody, req.body);
    const res = getResourceByName(app.app_id, b.name);
    if (!res || !res.enabled) throw new ApiError(E.RESOURCE_NOT_FOUND);
    if (session!.is_trial && !res.trial_visible) throw new ApiError(E.RESOURCE_NOT_FOUND);
    const { token, expiresIn } = issueDownloadToken(res);
    return {
      name: res.name,
      filename: res.filename,
      size: res.size,
      md5: res.md5,
      sha256: res.blob_sha256,
      content_type: res.content_type,
      token,
      url: `/api/v1/resource/${token}`,
      expires_in: expiresIn,
    };
  });

  // 15. 客户端反调试/篡改风控上报（warn 只记录；report 可选自动封卡）
  signedPost(
    '/api/v1/report',
    { auth: true, skipEntitlementCheck: true, replayGuard: true, msg: '上报成功' },
    ({ req, app, session, ip }) => {
      const b = parseOr400(reportBody, req.body);
      const s = session!;
      let banned = false;
      if (b.type === 'report' && b.ban_card && s.card_key) {
        run(
          `UPDATE cards SET
            status = 'banned', ban_until = NULL, ban_freeze = 0, banned_by = 'client_guard', ban_reason = ?,
            frozen_by = NULL, frozen_at = NULL, frozen_remaining_ms = NULL, frozen_op = NULL
           WHERE app_id = ? AND card_key = ?`,
          b.reason,
          app.app_id,
          s.card_key,
        );
        kickCard(s.card_key, E.CARD_BANNED);
        banned = true;
      }
      addLog(b.type === 'report' ? 'client_report' : 'client_warn', {
        appId: app.app_id,
        cardKey: s.card_key,
        ip,
        detail: { hwid: s.hwid, reason: b.reason, detail: b.detail ?? '', banned },
        resolution: banned ? { status: 'resolved', action: 'auto_ban_card', by: 'system' } : undefined,
      });
      return { recorded: true, banned };
    },
  );

  // 16. 资源流式下载（单次随机令牌保护 + 应用状态与 IP 黑名单校验，支持大文件零内存缓冲）
  fastify.get('/api/v1/resource/:token', { config: rateCfg }, async (req, reply) => {
    const { token } = req.params as { token: string };
    const res = resolveDownloadToken(token);
    if (!res) {
      return reply.code(404).send({ code: E.RESOURCE_NOT_FOUND, msg: '下载链接无效或已过期' });
    }
    const appRow = getApp(res.app_id);
    if (!appRow || appRow.status !== 'enabled' || appRow.frozen_at !== null) {
      return reply.code(403).send({ code: E.APP_DISABLED, msg: '应用已停用或冻结' });
    }
    if (isBlacklisted(res.app_id, 'ip', req.ip)) {
      addLogSurviving('blacklist_hit', { appId: res.app_id, ip: req.ip, detail: { endpoint: '/api/v1/resource', type: 'ip' } });
      return reply.code(403).send({ code: E.BLACKLISTED, msg: EMSG[E.BLACKLISTED] });
    }
    const file = blobPath(res.blob_sha256);
    if (!fs.existsSync(file)) {
      return reply.code(404).send({ code: E.RESOURCE_NOT_FOUND, msg: '资源文件缺失' });
    }
    const safeAsciiName = res.filename.replace(/["\\\r\n]/g, '_');
    reply.header('Content-Type', (res.content_type || 'application/octet-stream').replace(/[\r\n]/g, ''));
    reply.header('Content-Length', String(res.size));
    reply.header('X-Content-MD5', res.md5);
    reply.header('X-Content-SHA256', res.blob_sha256);
    reply.header('Cache-Control', 'no-store');
    reply.header(
      'Content-Disposition',
      `attachment; filename="${encodeURIComponent(safeAsciiName)}"; filename*=UTF-8''${encodeURIComponent(res.filename)}`,
    );
    return reply.send(fs.createReadStream(file));
  });
}

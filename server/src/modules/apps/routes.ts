/**
 * 应用相关后台路由：应用管理、签名密钥重置、版本、指纹、远程变量、云函数、资源文件、客户端公告。
 */
import type { FastifyInstance } from 'fastify';
import { z } from 'zod';
import { config } from '../../config.js';
import { one, run } from '../../db/index.js';
import type { CloudFunctionRow } from '../../db/types.js';
import { addLog, getApp, getVars } from '../../core/audit.js';
import { verifyPasswordAsync } from '../../crypto/index.js';
import { ApiError, E } from '../../errors.js';
import { requireConsole } from '../auth/index.js';
import { idParam, isSafeHttpUrl, nullableTs, ok, opOf, parseOr400 } from '../shared.js';
import {
  addAppHash,
  createApp,
  deleteAnnouncement,
  deleteApp,
  deleteAppHash,
  deleteVariable,
  deleteVersion,
  freezeApp,
  listAnnouncements,
  listAppHashes,
  listApps,
  listVariables,
  listVersions,
  publishVersion,
  resetSignKey,
  sanitizeApp,
  saveAnnouncement,
  unfreezeApp,
  updateApp,
  upsertVariable,
} from './service.js';
import { executeCode, getFunctionById, listFunctions } from './functions.js';
import { deleteResource, listResources, putResource, updateResourceMeta } from './resources.js';

const urlString = z.string().max(1024).refine(isSafeHttpUrl, '仅支持 http:// 或 https:// 地址');

const createAppSchema = z.object({
  app_id: z.string().trim().regex(/^[a-zA-Z0-9_-]{2,40}$/, '应用标识仅允许 2-40 位字母、数字、下划线或短横线'),
  name: z.string().trim().min(1, '请输入应用名称').max(64),
  latest_version: z.string().trim().max(32).optional(),
  min_version: z.string().trim().max(32).optional(),
  heartbeat_interval: z.number().int().min(5).max(3600).optional(),
  allow_multi_login: z.boolean().optional(),
  max_unbinds: z.number().int().min(-1).max(1000).optional(),
  unbind_deduct_hours: z.number().min(0).max(8760).optional(),
  trial_enabled: z.boolean().optional(),
  trial_seconds: z.number().int().min(60).max(365 * 86400).optional(),
  integrity_mode: z.enum(['off', 'log', 'enforce']).optional(),
});

const updateAppSchema = z.object({
  name: z.string().trim().min(1).max(64).optional(),
  status: z.enum(['enabled', 'disabled', 'maintenance']).optional(),
  maintenance_msg: z.string().max(500).optional(),
  latest_version: z.string().trim().max(32).optional(),
  min_version: z.string().trim().max(32).optional(),
  force_update: z.boolean().optional(),
  update_url: urlString.optional(),
  update_notes: z.string().max(2000).optional(),
  update_md5: z.string().trim().max(64).optional(),
  heartbeat_interval: z.number().int().min(5).max(3600).optional(),
  allow_multi_login: z.boolean().optional(),
  max_unbinds: z.number().int().min(-1).max(1000).optional(),
  unbind_deduct_hours: z.number().min(0).max(8760).optional(),
  trial_enabled: z.boolean().optional(),
  trial_seconds: z.number().int().min(60).max(365 * 86400).optional(),
  integrity_mode: z.enum(['off', 'log', 'enforce']).optional(),
});

const versionSchema = z.object({
  version: z.string().trim().min(1).max(32),
  min_version: z.string().trim().max(32).optional(),
  force_update: z.boolean().optional(),
  update_url: urlString.optional(),
  update_notes: z.string().max(2000).optional(),
  update_md5: z.string().trim().max(64).optional(),
  apply_to_app: z.boolean().optional(),
});

const hashSchema = z.object({
  sha256: z.string().trim().min(64).max(64),
  version: z.string().trim().max(32).optional(),
  note: z.string().max(200).optional(),
});

const variableSchema = z.object({
  key: z.string().trim().regex(/^[a-zA-Z0-9_.-]{1,64}$/, '变量名仅允许字母、数字及 _ . -'),
  value: z.string().max(65536),
  remark: z.string().max(200).optional(),
  start_at: nullableTs.optional(),
  trial_visible: z.boolean().optional(),
});

const functionSchema = z.object({
  name: z.string().trim().regex(/^[a-zA-Z0-9_-]{1,64}$/, '函数名仅允许字母、数字、下划线或短横线'),
  code: z.string().min(1, '请输入函数代码').max(128 * 1024),
  enabled: z.boolean().optional(),
  timeout_ms: z.number().int().min(50).max(5000).optional(),
  daily_limit: z.number().int().min(0).max(1_000_000).optional(),
  cost: z.number().int().min(0).max(1_000_000).optional(),
  remark: z.string().max(200).optional(),
});

const functionTestSchema = z.object({
  code: z.string().min(1).max(128 * 1024),
  params: z.unknown().optional(),
  timeout_ms: z.number().int().min(50).max(5000).optional(),
  mock_ctx: z
    .object({
      cardKey: z.string().max(128).optional(),
      cardType: z.string().max(64).optional(),
      hwid: z.string().max(128).optional(),
      isTrial: z.boolean().optional(),
      points: z.number().int().min(0).max(1_000_000_000).nullable().optional(),
      version: z.string().max(32).optional(),
    })
    .optional(),
});

const resourceUploadSchema = z.object({
  name: z.string().trim().regex(/^[a-zA-Z0-9_.-]{1,64}$/, '资源名仅允许字母、数字及 _ . -'),
  filename: z.string().trim().min(1).max(128).optional(),
  content_type: z
    .string()
    .trim()
    .regex(/^[\x20-\x7E]{1,128}$/, '无效的 Content-Type')
    .optional(),
  data_base64: z.string().min(1, '文件内容不能为空'),
  remark: z.string().max(200).optional(),
  enabled: z.boolean().optional(),
  trial_visible: z.boolean().optional(),
});

const resourceMetaSchema = z.object({
  enabled: z.boolean().optional(),
  trial_visible: z.boolean().optional(),
  remark: z.string().max(200).optional(),
  filename: z.string().trim().min(1).max(128).optional(),
});

const announcementSchema = z.object({
  title: z.string().trim().min(1, '请输入标题').max(120),
  content: z.string().max(5000).optional(),
  type: z.enum(['info', 'warning', 'popup']).optional(),
  enabled: z.boolean().optional(),
  sort: z.number().int().min(-9999).max(9999).optional(),
  start_at: nullableTs.optional(),
  end_at: nullableTs.optional(),
});

const confirmPasswordSchema = z.object({
  password: z.string().min(1, '请输入当前密码以确认高危操作'),
});

export function registerAppRoutes(app: FastifyInstance): void {
  // ---------- 应用 CRUD ----------
  app.get('/console/api/apps', { preHandler: requireConsole('apps:read') }, async (_req, reply) => ok(reply, listApps()));

  app.get('/console/api/apps/:appId', { preHandler: requireConsole('apps:read') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const row = getApp(appId);
    if (!row) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
    return ok(reply, sanitizeApp(row, true));
  });

  app.post('/console/api/apps', { preHandler: requireConsole('apps:write') }, async (req, reply) => {
    const body = parseOr400(createAppSchema, req.body);
    return ok(reply, createApp(body, opOf(req), req.ip));
  });

  app.put('/console/api/apps/:appId', { preHandler: requireConsole('apps:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const body = parseOr400(updateAppSchema, req.body);
    return ok(reply, updateApp(appId, body, opOf(req), req.ip));
  });

  app.delete('/console/api/apps/:appId', { preHandler: requireConsole('apps:delete') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    deleteApp(appId, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  app.post('/console/api/apps/:appId/freeze', { preHandler: requireConsole('apps:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, freezeApp(appId, opOf(req), req.ip));
  });

  app.post('/console/api/apps/:appId/unfreeze', { preHandler: requireConsole('apps:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, unfreezeApp(appId, opOf(req), req.ip));
  });

  // ---------- 按应用独立 ECDSA P-256 签名密钥一键重置 ----------
  app.post('/console/api/apps/:appId/sign-key/reset', { preHandler: requireConsole('apps:delete') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const { password } = parseOr400(confirmPasswordSchema, req.body);
    if (!(await verifyPasswordAsync(password, req.principal!.admin!.pass_hash))) {
      throw new ApiError(E.BAD_REQUEST, '密码验证失败');
    }
    return ok(reply, resetSignKey(appId, opOf(req), req.ip));
  });

  // ---------- 版本管理 ----------
  app.get('/console/api/apps/:appId/versions', { preHandler: requireConsole('apps:read') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, listVersions(appId));
  });

  app.post('/console/api/apps/:appId/versions', { preHandler: requireConsole('apps:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const body = parseOr400(versionSchema, req.body);
    return ok(reply, publishVersion(appId, body, opOf(req), req.ip));
  });

  app.delete('/console/api/versions/:id', { preHandler: requireConsole('apps:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '版本 ID');
    deleteVersion(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  // ---------- 程序指纹 ----------
  app.get('/console/api/apps/:appId/hashes', { preHandler: requireConsole('apps:read') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, listAppHashes(appId));
  });

  app.post('/console/api/apps/:appId/hashes', { preHandler: requireConsole('apps:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const body = parseOr400(hashSchema, req.body);
    return ok(reply, addAppHash(appId, body, opOf(req), req.ip));
  });

  app.delete('/console/api/hashes/:id', { preHandler: requireConsole('apps:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '指纹 ID');
    deleteAppHash(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  // ---------- 远程变量 ----------
  app.get('/console/api/apps/:appId/variables', { preHandler: requireConsole('cloud:read') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, listVariables(appId));
  });

  app.post('/console/api/apps/:appId/variables', { preHandler: requireConsole('cloud:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const body = parseOr400(variableSchema, req.body);
    return ok(reply, upsertVariable(appId, body, opOf(req), req.ip));
  });

  app.delete('/console/api/apps/:appId/variables/:key', { preHandler: requireConsole('cloud:write') }, async (req, reply) => {
    const { appId, key } = req.params as { appId: string; key: string };
    deleteVariable(appId, key, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });

  // ---------- 云函数（读写与在线测试仅 super_admin） ----------
  app.get('/console/api/apps/:appId/functions', { preHandler: requireConsole('cloud:read') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, listFunctions(appId, req.principal!.permSet.has('functions:write')));
  });

  app.post('/console/api/apps/:appId/functions', { preHandler: requireConsole('functions:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    if (!getApp(appId)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
    const body = parseOr400(functionSchema, req.body);
    const now = Date.now();
    run(
      `INSERT INTO cloud_functions (app_id, name, code, enabled, timeout_ms, daily_limit, cost, remark, created_at, updated_at)
       VALUES (?,?,?,?,?,?,?,?,?,?)
       ON CONFLICT(app_id, name) DO UPDATE SET
         code = excluded.code, enabled = excluded.enabled, timeout_ms = excluded.timeout_ms,
         daily_limit = excluded.daily_limit, cost = excluded.cost, remark = excluded.remark,
         last_error = NULL, updated_at = excluded.updated_at`,
      appId,
      body.name,
      body.code,
      body.enabled === false ? 0 : 1,
      body.timeout_ms ?? 1000,
      body.daily_limit ?? 0,
      body.cost ?? 0,
      body.remark ?? '',
      now,
      now,
    );
    const row = one<CloudFunctionRow>('SELECT * FROM cloud_functions WHERE app_id = ? AND name = ?', appId, body.name)!;
    addLog('func_save', { appId, ip: req.ip, detail: { name: body.name }, operator: opOf(req) });
    return ok(reply, row);
  });

  app.put('/console/api/functions/:id', { preHandler: requireConsole('functions:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '云函数 ID');
    const cur = getFunctionById(id);
    if (!cur) throw new ApiError(E.FUNC_NOT_FOUND, '云函数不存在', undefined, 404);
    const body = parseOr400(functionSchema.partial(), req.body);
    const nextName = body.name ?? cur.name;
    if (nextName !== cur.name) {
      const dup = one<{ id: number }>('SELECT id FROM cloud_functions WHERE app_id = ? AND name = ? AND id != ?', cur.app_id, nextName, id);
      if (dup) throw new ApiError(E.BAD_REQUEST, `云函数名「${nextName}」已存在`);
    }
    run(
      `UPDATE cloud_functions SET
        name = ?, code = ?, enabled = ?, timeout_ms = ?, daily_limit = ?, cost = ?, remark = ?,
        last_error = ?, updated_at = ?
       WHERE id = ?`,
      nextName,
      body.code ?? cur.code,
      body.enabled === undefined ? cur.enabled : body.enabled ? 1 : 0,
      body.timeout_ms ?? cur.timeout_ms,
      body.daily_limit ?? cur.daily_limit,
      body.cost ?? cur.cost,
      body.remark ?? cur.remark,
      body.code !== undefined ? null : cur.last_error,
      Date.now(),
      id,
    );
    addLog('func_update', { appId: cur.app_id, ip: req.ip, detail: { id, name: nextName }, operator: opOf(req) });
    return ok(reply, getFunctionById(id));
  });

  app.delete('/console/api/functions/:id', { preHandler: requireConsole('functions:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '云函数 ID');
    const cur = getFunctionById(id);
    if (!cur) throw new ApiError(E.FUNC_NOT_FOUND, '云函数不存在', undefined, 404);
    run('DELETE FROM cloud_functions WHERE id = ?', id);
    addLog('func_delete', { appId: cur.app_id, ip: req.ip, detail: { id, name: cur.name }, operator: opOf(req) });
    return ok(reply, { deleted: true });
  });

  app.post('/console/api/apps/:appId/functions/test', { preHandler: requireConsole('functions:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const appRow = getApp(appId);
    if (!appRow) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
    const body = parseOr400(functionTestSchema, req.body);
    const mock = body.mock_ctx ?? {};
    const isTrial = Boolean(mock.isTrial);
    const testCtx = {
      appId,
      cardKey: isTrial ? '' : (mock.cardKey ?? 'TEST-CARD-0000-0000'),
      cardType: isTrial ? '免费试用' : (mock.cardType ?? '测试月卡'),
      hwid: mock.hwid ?? 'TEST-HWID-0001',
      isTrial,
      expireAt: Date.now() + 86400_000,
      points: isTrial ? null : (mock.points === undefined ? 100 : mock.points),
      version: mock.version ?? (appRow.latest_version || '1.0.0'),
      ip: req.ip,
      now: Date.now(),
      vars: getVars(appId, isTrial),
    };
    try {
      const out = await executeCode(body.code, body.params ?? {}, testCtx, body.timeout_ms ?? 1000, { collectLogs: true });
      return ok(reply, { result: out.result, ms: out.ms, logs: out.logs ?? [], ctx: testCtx });
    } catch (err) {
      if (err instanceof ApiError) {
        throw new ApiError(err.code, err.message, { ...(err.data ?? {}), ctx: testCtx }, err.httpStatus);
      }
      throw err;
    }
  });

  // ---------- 资源文件 ----------
  const uploadBodyLimit = Math.ceil(config.resourceMaxMb * 1.45) * 1024 * 1024 + 65536;

  app.get('/console/api/apps/:appId/resources', { preHandler: requireConsole('cloud:read') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, listResources(appId));
  });

  app.post(
    '/console/api/apps/:appId/resources',
    { preHandler: requireConsole('cloud:write'), bodyLimit: uploadBodyLimit },
    async (req, reply) => {
      const { appId } = req.params as { appId: string };
      if (!getApp(appId)) throw new ApiError(E.APP_DISABLED, '应用不存在', undefined, 404);
      const body = parseOr400(resourceUploadSchema, req.body);
      const cleanB64 = body.data_base64.replace(/\s+/g, '');
      if (!cleanB64 || cleanB64.length % 4 !== 0 || !/^[A-Za-z0-9+/]*={0,2}$/.test(cleanB64)) {
        throw new ApiError(E.BAD_REQUEST, '文件内容 Base64 编码格式不合法');
      }
      const buf = Buffer.from(cleanB64, 'base64');
      const row = putResource(appId, {
        name: body.name,
        filename: body.filename || body.name,
        contentType: body.content_type,
        data: buf,
        remark: body.remark,
        enabled: body.enabled,
        trialVisible: body.trial_visible,
      });
      addLog('resource_upload', { appId, ip: req.ip, detail: { name: row.name, size: row.size, md5: row.md5 }, operator: opOf(req) });
      return ok(reply, row);
    },
  );

  app.put('/console/api/resources/:id', { preHandler: requireConsole('cloud:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '资源 ID');
    const body = parseOr400(resourceMetaSchema, req.body);
    const row = updateResourceMeta(id, body);
    addLog('resource_update', { appId: row.app_id, ip: req.ip, detail: { id, ...body }, operator: opOf(req) });
    return ok(reply, row);
  });

  app.delete('/console/api/resources/:id', { preHandler: requireConsole('cloud:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '资源 ID');
    const row = deleteResource(id);
    addLog('resource_delete', { appId: row.app_id, ip: req.ip, detail: { id, name: row.name }, operator: opOf(req) });
    return ok(reply, { deleted: true });
  });

  // ---------- 客户端公告（支持按单应用或全站总览） ----------
  app.get('/console/api/announcements', { preHandler: requireConsole('cloud:read') }, async (req, reply) => {
    const q = (req.query ?? {}) as { app_id?: string };
    const appId = (q.app_id || '').trim() || undefined;
    return ok(reply, listAnnouncements(appId));
  });

  app.get('/console/api/apps/:appId/announcements', { preHandler: requireConsole('cloud:read') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    return ok(reply, listAnnouncements(appId));
  });

  app.post('/console/api/apps/:appId/announcements', { preHandler: requireConsole('cloud:write') }, async (req, reply) => {
    const { appId } = req.params as { appId: string };
    const body = parseOr400(announcementSchema, req.body);
    return ok(reply, saveAnnouncement(appId, body, opOf(req), req.ip));
  });

  app.put('/console/api/apps/:appId/announcements/:id', { preHandler: requireConsole('cloud:write') }, async (req, reply) => {
    const { appId, id } = req.params as { appId: string; id: string };
    const body = parseOr400(announcementSchema, req.body);
    return ok(reply, saveAnnouncement(appId, { ...body, id: idParam(id, '公告 ID') }, opOf(req), req.ip));
  });

  app.delete('/console/api/announcements/:id', { preHandler: requireConsole('cloud:write') }, async (req, reply) => {
    const id = idParam((req.params as { id: string }).id, '公告 ID');
    deleteAnnouncement(id, opOf(req), req.ip);
    return ok(reply, { deleted: true });
  });
}

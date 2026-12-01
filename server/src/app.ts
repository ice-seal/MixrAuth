/**
 * Fastify 应用组装（MixrAuth）。
 */
import fs from 'node:fs';
import path from 'node:path';
import Fastify, { type FastifyInstance } from 'fastify';
import cors from '@fastify/cors';
import rateLimit from '@fastify/rate-limit';
import fastifyStatic from '@fastify/static';
import { config } from './config.js';
import { isWhitelistedIp } from './core/audit.js';
import { dropProtoKeys } from './crypto/index.js';
import { isInstalled } from './db/schema.js';
import { ApiError, E } from './errors.js';
import { registerAuthRoutes } from './modules/auth/index.js';
import { registerAppRoutes } from './modules/apps/routes.js';
import { registerCardRoutes } from './modules/cards/routes.js';
import { registerAgentRoutes } from './modules/agents/routes.js';
import { registerSystemRoutes } from './modules/system/routes.js';
import { registerInstallRoutes } from './modules/install/routes.js';
import { registerClientRoutes } from './modules/client/routes.js';

export async function buildApp(opts?: { logger?: boolean }): Promise<FastifyInstance> {
  const app = Fastify({
    logger: opts?.logger ?? (config.logLevel !== 'silent' ? { level: config.logLevel } : false),
    trustProxy: config.trustProxy,
    bodyLimit: 2 * 1024 * 1024,
  });

  // 安全 JSON 解析：自动剥离 __proto__ / constructor / prototype
  app.removeContentTypeParser('application/json');
  app.addContentTypeParser('application/json', { parseAs: 'string' }, (_req, body, done) => {
    const str = typeof body === 'string' ? body.trim() : '';
    if (!str) return done(null, {});
    try {
      done(null, JSON.parse(str, dropProtoKeys));
    } catch {
      done(new ApiError(E.BAD_REQUEST, 'JSON 请求体格式不正确'));
    }
  });

  const corsOrigins = config.corsOrigin
    ? config.corsOrigin.split(',').map((s) => s.trim()).filter(Boolean)
    : [];
  const hasWildcard = corsOrigins.includes('*');
  await app.register(cors, {
    origin: corsOrigins.length === 0 ? false : hasWildcard ? '*' : corsOrigins,
    credentials: corsOrigins.length > 0 && !hasWildcard,
    exposedHeaders: ['X-Sig', 'X-Content-MD5', 'X-Content-SHA256', 'Content-Disposition'],
  });

  await app.register(rateLimit, {
    max: config.rateGlobalPerMin,
    timeWindow: '1 minute',
    allowList: (req) => isWhitelistedIp(req.ip),
    errorResponseBuilder: () => ({
      code: E.RATE_LIMIT,
      msg: '请求过于频繁，请稍后再试',
    }),
  });

  // 基础安全响应头
  app.addHook('onSend', async (_req, reply) => {
    reply.header('X-Content-Type-Options', 'nosniff');
    reply.header('X-Frame-Options', 'SAMEORIGIN');
    reply.header('Referrer-Policy', 'strict-origin-when-cross-origin');
  });

  // 健康检查（同时兼容 /health 与 /healthz）
  const healthHandler = async () => ({ ok: true, version: config.version, installed: isInstalled(), ts: Date.now() });
  app.get('/health', healthHandler);
  app.get('/healthz', healthHandler);

  // 业务路由注册
  registerInstallRoutes(app);
  registerAuthRoutes(app);
  registerAppRoutes(app);
  registerCardRoutes(app);
  registerAgentRoutes(app);
  registerSystemRoutes(app);
  registerClientRoutes(app);

  // 统一错误处理
  app.setErrorHandler((err, req, reply) => {
    if (err instanceof ApiError) {
      return reply.code(err.httpStatus).send(
        err.data ? { code: err.code, msg: err.message, data: err.data } : { code: err.code, msg: err.message },
      );
    }
    const fastifyErr = err as { statusCode?: number; message?: string };
    if (fastifyErr.statusCode === 429) {
      return reply.code(429).send({ code: E.RATE_LIMIT, msg: '请求过于频繁，请稍后再试' });
    }
    if (fastifyErr.statusCode === 413) {
      return reply.code(413).send({ code: E.BAD_REQUEST, msg: '请求体过大' });
    }
    req.log.error({ err }, 'unhandled error');
    return reply.code(500).send({ code: 500, msg: '服务端内部错误' });
  });

  // 静态托管前端 SPA（web/dist）
  const indexHtml = path.join(config.webDist, 'index.html');
  if (fs.existsSync(indexHtml)) {
    await app.register(fastifyStatic, {
      root: config.webDist,
      prefix: '/',
      setHeaders: (reply, filePath) => {
        if (filePath.includes(`${path.sep}assets${path.sep}`)) {
          reply.header('Cache-Control', 'public, max-age=31536000, immutable');
        } else {
          reply.header('Cache-Control', 'no-cache');
        }
      },
    });
    app.setNotFoundHandler((req, reply) => {
      if (
        (req.method !== 'GET' && req.method !== 'HEAD') ||
        req.url.startsWith('/api/') ||
        req.url.startsWith('/console/api/') ||
        req.url.startsWith('/install/api/') ||
        req.url.startsWith('/assets/')
      ) {
        return reply.code(404).send({ code: 404, msg: '资源不存在' });
      }
      return reply.sendFile('index.html');
    });
  } else {
    app.setNotFoundHandler((_req, reply) => {
      return reply.code(404).send({ code: 404, msg: '接口不存在（前端尚未构建）' });
    });
  }

  return app;
}

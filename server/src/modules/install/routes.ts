/**
 * 极简 2 步安装向导（MixrAuth）：
 * 1. 创建超级管理员账号，并可选择站点域名与预置演示应用 `demo`；
 * 2. 安装完成后接口立即永久锁定，并返回演示应用的公钥、卡密与 4 行可复制 C++ SDK 常量。
 */
import type { FastifyInstance } from 'fastify';
import { z } from 'zod';
import { config } from '../../config.js';
import { run, transaction } from '../../db/index.js';
import { isInstalled } from '../../db/schema.js';
import { getSystemSettings, updateSystemSettings } from '../../db/settings.js';
import { addLog } from '../../core/audit.js';
import { hashPassword, signJwt } from '../../crypto/index.js';
import { ApiError, E } from '../../errors.js';
import { buildAdminPrincipal, principalToPublic } from '../auth/index.js';
import { LOGIN_RATE_CONFIG, ok, parseOr400 } from '../shared.js';
import { seedDemoApp, type DemoSeedSummary } from './demo-seed.js';

export function ensureDefaultAdmin(): void {
  if (isInstalled()) return;
  if (!config.adminPass) return;
  if (config.adminPass.length < 8) {
    throw new Error('环境变量 ADMIN_PASS 长度至少 8 位');
  }
  const now = Date.now();
  const r = run(
    "INSERT INTO admins (username, pass_hash, role, created_at) VALUES (?, ?, 'super_admin', ?)",
    config.adminUser || 'admin',
    hashPassword(config.adminPass),
    now,
  );
  const op = { type: 'admin' as const, id: Number(r.lastInsertRowid), name: config.adminUser || 'admin' };
  if (config.seedDemo) {
    seedDemoApp(op);
  }
}

const finishSchema = z.object({
  username: z.string().trim().regex(/^[a-zA-Z0-9_.-]{3,32}$/, '管理员用户名仅允许 3-32 位字母、数字或 _ . -'),
  password: z.string().min(8, '管理员密码至少 8 位').max(128),
  site_url: z.string().max(256).optional(),
  seed_demo: z.boolean().default(true),
});

export function registerInstallRoutes(app: FastifyInstance): void {
  app.get('/install/api/status', async (_req, reply) => {
    return ok(reply, {
      installed: isInstalled(),
      version: config.version,
      brand_name: getSystemSettings().brand_name,
    });
  });

  app.post('/install/api/finish', { config: LOGIN_RATE_CONFIG(10) }, async (req, reply) => {
    const body = parseOr400(finishSchema, req.body);

    const out = transaction(() => {
      if (isInstalled()) throw new ApiError(E.BAD_REQUEST, '系统已完成安装');

      const now = Date.now();
      const r = run(
        "INSERT INTO admins (username, pass_hash, role, last_login_at, created_at) VALUES (?, ?, 'super_admin', ?, ?)",
        body.username,
        hashPassword(body.password),
        now,
        now,
      );
      const adminId = Number(r.lastInsertRowid);
      const op = { type: 'admin' as const, id: adminId, name: body.username };

      if (body.site_url) {
        updateSystemSettings({ site_url: body.site_url });
      }

      let demo: DemoSeedSummary | null = null;
      if (body.seed_demo) {
        demo = seedDemoApp(op, req.ip);
      }

      addLog('system_install', {
        ip: req.ip,
        detail: { seed_demo: body.seed_demo },
        operator: op,
      });

      const token = signJwt({ kind: 'admin', uid: adminId, username: body.username, role: 'super_admin' });
      const user = principalToPublic(
        buildAdminPrincipal({
          id: adminId,
          username: body.username,
          pass_hash: '',
          role: 'super_admin',
          pass_changed_at: 0,
          last_login_at: now,
          created_at: now,
        }),
      );
      return {
        token,
        user,
        admin: { id: adminId, username: body.username, role: 'super_admin' as const },
        demo,
      };
    });

    return ok(reply, out);
  });
}

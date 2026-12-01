/**
 * MixrAuth 服务端入口。
 */
import fs from 'node:fs';
import path from 'node:path';
import { config } from './config.js';
import { migrate, isInstalled } from './db/schema.js';
import { db, tightenDataPermissions } from './db/index.js';
import { pruneExpiredBlacklist, pruneLogs, sweepScheduledVars } from './core/audit.js';
import { sweepSessions } from './modules/cards/sessions.js';
import { pruneFunctionCalls } from './modules/apps/functions.js';
import { sweepResourceBlobs } from './modules/apps/resources.js';
import { ensureDefaultAdmin } from './modules/install/routes.js';
import { closeFunctionPool } from './worker/function-pool.js';
import { buildApp } from './app.js';

function sweepStaleTmpBackups(): void {
  const tmpDir = path.join(config.dataDir, '.tmp');
  if (!fs.existsSync(tmpDir)) return;
  try {
    for (const f of fs.readdirSync(tmpDir)) {
      if (f.startsWith('backup-') && f.endsWith('.db')) {
        try {
          fs.unlinkSync(path.join(tmpDir, f));
        } catch {
          /* ignore */
        }
      }
    }
  } catch {
    /* ignore */
  }
}

async function main() {
  migrate();
  tightenDataPermissions();
  ensureDefaultAdmin();
  sweepStaleTmpBackups();

  // 启动时执行一次轻量维护，避免高频重启站点永远跳过小时级清理
  try {
    sweepSessions();
    sweepScheduledVars();
    pruneExpiredBlacklist();
    pruneLogs();
    pruneFunctionCalls();
    sweepResourceBlobs();
  } catch (err) {
    console.warn('[MixrAuth] startup maintenance warning:', err);
  }

  const app = await buildApp();

  // 定时清理任务（unref 不阻碍优雅退出）
  const fastTimer = setInterval(() => {
    try {
      sweepSessions();
      sweepScheduledVars();
    } catch (err) {
      app.log.error({ err }, 'periodic sweep error');
    }
  }, 60_000);
  fastTimer.unref();

  const slowTimer = setInterval(() => {
    try {
      pruneLogs();
      pruneExpiredBlacklist();
      pruneFunctionCalls();
      sweepResourceBlobs();
    } catch (err) {
      app.log.error({ err }, 'daily prune error');
    }
  }, 3600_000);
  slowTimer.unref();

  let shuttingDown = false;
  const shutdown = async (signal: string) => {
    if (shuttingDown) return;
    shuttingDown = true;
    app.log.info({ signal }, 'shutting down MixrAuth...');
    clearInterval(fastTimer);
    clearInterval(slowTimer);
    const forceTimer = setTimeout(() => {
      app.log.error('graceful shutdown timed out, forcing exit');
      process.exit(1);
    }, 10_000);
    forceTimer.unref();
    try {
      await app.close();
      await closeFunctionPool();
      try {
        db.close();
      } catch {
        /* already closed */
      }
    } finally {
      clearTimeout(forceTimer);
      process.exit(0);
    }
  };
  process.on('SIGINT', () => void shutdown('SIGINT'));
  process.on('SIGTERM', () => void shutdown('SIGTERM'));
  // 兼容 Windows 守护进程（deploy/windows/service.mjs）通过 IPC 发送的优雅停机信号
  process.on('message', (msg) => {
    if (msg === 'shutdown') void shutdown('IPC:shutdown');
  });

  await app.listen({ host: config.host, port: config.port });

  const displayHost = config.host === '0.0.0.0' ? '127.0.0.1' : config.host;
  console.log(`\n  MixrAuth v${config.version} (by MixrNet) 已启动 -> http://${displayHost}:${config.port}`);
  if (!isInstalled()) {
    console.log(`  首次安装向导：http://${displayHost}:${config.port}/install\n`);
  }
}

main().catch((err) => {
  console.error('[MixrAuth] 启动失败:', err);
  process.exit(1);
});

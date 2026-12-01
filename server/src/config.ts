/**
 * 极简启动配置：
 * 进程启动只依赖 HOST / PORT / DATA_DIR 等极少数引导参数；
 * 站点地址、验证码策略、日志留存、JWT 密钥、各应用签名密钥与会话全部统一存在 SQLite 数据库中，
 * 做到单一真相源、修改实时生效、零重启。
 */
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const serverRoot = path.resolve(__dirname, '..');

function readVersion(): string {
  try {
    const pkg = JSON.parse(fs.readFileSync(path.join(serverRoot, 'package.json'), 'utf8')) as { version?: string };
    return pkg.version || '1.0.0';
  } catch {
    return '1.0.0';
  }
}

function parseBool(raw: string | undefined, def: boolean): boolean {
  const v = (raw ?? '').trim().toLowerCase();
  if (!v) return def;
  if (v === '0' || v === 'false' || v === 'off' || v === 'no') return false;
  if (v === '1' || v === 'true' || v === 'on' || v === 'yes') return true;
  return def;
}

/** Cloudflare 官方回源网段：默认与本机回环一起信任，直连 / 本机反代 / Cloudflare 均开箱即用且防 IP 伪造 */
export const CLOUDFLARE_CIDRS: readonly string[] = [
  '173.245.48.0/20', '103.21.244.0/22', '103.22.200.0/22', '103.31.4.0/22',
  '141.101.64.0/18', '108.162.192.0/18', '190.93.240.0/20', '188.114.96.0/20',
  '197.234.240.0/22', '198.41.128.0/17', '162.158.0.0/15', '104.16.0.0/13',
  '104.24.0.0/14', '172.64.0.0/13', '131.0.72.0/22',
  '2400:cb00::/32', '2606:4700::/32', '2803:f800::/32', '2405:b500::/32',
  '2405:8100::/32', '2a06:98c0::/29', '2c0f:f248::/32',
];

function parseTrustProxy(raw: string | undefined): boolean | string[] | ((address: string, hop: number) => boolean) {
  const v = (raw ?? '').trim();
  const lower = v.toLowerCase();
  if (lower === 'false' || lower === '0') return false;
  if (lower === 'true') return true;
  if (/^\d+$/.test(v)) {
    const hops = Number(v);
    return (_address: string, hop: number) => hop < hops;
  }
  // 默认仅信任本机回环（Caddy/Nginx 同机反代），如需经 Cloudflare 回源请在源站防火墙锁定后显式配置 TRUST_PROXY=loopback,cloudflare
  if (!v) return ['127.0.0.1', '::1'];
  const out: string[] = [];
  for (const part of v.split(',').map((s) => s.trim()).filter(Boolean)) {
    if (part.toLowerCase() === 'cloudflare') out.push(...CLOUDFLARE_CIDRS);
    else if (part.toLowerCase() === 'loopback') out.push('127.0.0.1', '::1');
    else out.push(part);
  }
  return out;
}

const dataDir = path.resolve(serverRoot, process.env.DATA_DIR || './data');
fs.mkdirSync(dataDir, { recursive: true });

export const config = {
  serverRoot,
  version: readVersion(),
  host: process.env.HOST || '0.0.0.0',
  port: Number(process.env.PORT || 8080),
  dataDir,
  dbPath: path.join(dataDir, 'mixrauth.db'),
  blobsDir: path.join(dataDir, 'blobs'),
  webDist: path.resolve(serverRoot, process.env.WEB_DIST || '../web/dist'),
  logLevel: process.env.LOG_LEVEL || 'info',
  corsOrigin: (process.env.CORS_ORIGIN || '').trim(),
  trustProxy: parseTrustProxy(process.env.TRUST_PROXY),
  /** 仅用于无人值守初始化 / 自动化测试；默认留空，走网页安装向导 */
  adminUser: (process.env.ADMIN_USER || 'admin').trim(),
  adminPass: process.env.ADMIN_PASS || '',
  seedDemo: parseBool(process.env.SEED_DEMO, true),
  /** 业务安全与资源限制常量 */
  resourceMaxMb: Math.max(1, Math.min(200, Number(process.env.RESOURCE_MAX_MB || 20))),
  maxAgentLevel: Math.max(1, Math.min(20, Number(process.env.MAX_AGENT_LEVEL || 3))),
  trialPerIpPerDay: Math.max(1, Number(process.env.TRIAL_PER_IP_PER_DAY || 50)),
  rateGlobalPerMin: Math.max(60, Number(process.env.RATE_GLOBAL_PER_MIN || 600)),
  rateApiPerMin: Math.max(30, Number(process.env.RATE_API_PER_MIN || 180)),
  rateLoginPerMin: Math.max(5, Number(process.env.RATE_LOGIN_PER_MIN || 15)),
} as const;

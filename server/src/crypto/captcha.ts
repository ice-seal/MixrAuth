/**
 * 登录图形验证码（SVG 折线防正则读取）与防爆破失败计数。
 * 模式直接读取 SQLite 系统设置（getSystemSettings().login_captcha），修改实时生效。
 */
import crypto from 'node:crypto';
import { getSystemSettings } from '../db/settings.js';

const CHARS = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';
const TTL_MS = 5 * 60_000;
const MAX_ENTRIES = 10_000;
const store = new Map<string, { code: string; expires: number }>();

const rnd = (n: number): number => crypto.randomInt(n);
const color = (): string => `rgb(${25 + rnd(120)},${25 + rnd(120)},${25 + rnd(120)})`;
const frac = (): number => rnd(1000) / 1000;

const GLYPHS: Record<string, string> = {
  A: '0,6 2,0 4,6;1,4 3,4',
  B: '0,0 0,6;0,0 3,0 4,1 4,2 3,3 0,3;3,3 4,4 4,5 3,6 0,6',
  C: '4,1 3,0 1,0 0,1 0,5 1,6 3,6 4,5',
  D: '0,0 0,6;0,0 2,0 4,2 4,4 2,6 0,6',
  E: '4,0 0,0 0,6 4,6;0,3 3,3',
  F: '4,0 0,0 0,6;0,3 3,3',
  G: '4,1 3,0 1,0 0,1 0,5 1,6 3,6 4,5 4,3 2,3',
  H: '0,0 0,6;4,0 4,6;0,3 4,3',
  J: '1,0 4,0;3,0 3,5 2,6 1,6 0,5',
  K: '0,0 0,6;4,0 0,3 4,6',
  L: '0,0 0,6 4,6',
  M: '0,6 0,0 2,3 4,0 4,6',
  N: '0,6 0,0 4,6 4,0',
  P: '0,6 0,0 3,0 4,1 4,2 3,3 0,3',
  Q: '1,0 3,0 4,1 4,5 3,6 1,6 0,5 0,1 1,0;2,4 4,6',
  R: '0,6 0,0 3,0 4,1 4,2 3,3 0,3;2,3 4,6',
  S: '4,1 3,0 1,0 0,1 0,2 1,3 3,3 4,4 4,5 3,6 1,6 0,5',
  T: '0,0 4,0;2,0 2,6',
  U: '0,0 0,5 1,6 3,6 4,5 4,0',
  V: '0,0 2,6 4,0',
  W: '0,0 1,6 2,3 3,6 4,0',
  X: '0,0 4,6;4,0 0,6',
  Y: '0,0 2,3 4,0;2,3 2,6',
  Z: '0,0 4,0 0,6 4,6',
  '2': '0,1 1,0 3,0 4,1 4,2 0,6 4,6',
  '3': '0,1 1,0 3,0 4,1 4,2 3,3 2,3;3,3 4,4 4,5 3,6 1,6 0,5',
  '4': '3,6 3,0 0,4 4,4',
  '5': '4,0 0,0 0,3 3,3 4,4 4,5 3,6 1,6 0,5',
  '6': '4,1 3,0 1,0 0,1 0,5 1,6 3,6 4,5 4,4 3,3 0,3',
  '7': '0,0 4,0 1,6',
  '8': '1,3 0,2 0,1 1,0 3,0 4,1 4,2 3,3 1,3 0,4 0,5 1,6 3,6 4,5 4,4 3,3',
  '9': '4,3 1,3 0,2 0,1 1,0 3,0 4,1 4,5 3,6 1,6 0,5',
};

function sweep<T extends { expires: number }>(m: Map<string, T>, now: number): void {
  for (const [k, v] of m) if (v.expires <= now) m.delete(k);
}

function renderSvg(code: string): string {
  const W = 120;
  const H = 40;
  const els: string[] = [];
  for (let i = 0; i < 3; i++) {
    els.push(
      `<path d="M${rnd(20)} ${rnd(H)} C ${rnd(W)} ${rnd(H)}, ${rnd(W)} ${rnd(H)}, ${W - rnd(20)} ${rnd(H)}" stroke="${color()}" stroke-width="1.2" fill="none" opacity="0.55"/>`,
    );
  }
  for (let i = 0; i < 6; i++) {
    const x1 = rnd(W - 14);
    const y1 = rnd(H - 10);
    const x2 = x1 + 3 + rnd(10);
    const y2 = y1 + (rnd(13) - 6);
    const x3 = x2 + 2 + rnd(8);
    const y3 = y2 + (rnd(11) - 5);
    const sw = (1.6 + frac() * 1.1).toFixed(1);
    els.push(
      `<path d="M${x1.toFixed(1)} ${y1.toFixed(1)} L${x2.toFixed(1)} ${y2.toFixed(1)} L${x3.toFixed(1)} ${y3.toFixed(1)}" stroke="${color()}" stroke-width="${sw}" stroke-linecap="round" stroke-linejoin="round" fill="none" opacity="${(0.45 + frac() * 0.25).toFixed(2)}"/>`,
    );
  }
  for (let i = 0; i < 20; i++) {
    els.push(`<circle cx="${rnd(W)}" cy="${rnd(H)}" r="1" fill="${color()}" opacity="0.45"/>`);
  }
  const baseX = 8 + rnd(6);
  for (let i = 0; i < code.length; i++) {
    const glyph = GLYPHS[code[i]!];
    if (!glyph) continue;
    const sx = 3.2 + frac() * 1.0;
    const sy = 3.4 + frac() * 1.0;
    const ox = baseX + i * (24 + rnd(4)) + rnd(5);
    const oy = 5 + rnd(8);
    const ang = ((rnd(45) - 22) * Math.PI) / 180;
    const cos = Math.cos(ang);
    const sin = Math.sin(ang);
    const cx = 2 * sx;
    const cy = 3 * sy;
    const stroke = color();
    const width = (1.9 + frac() * 0.9).toFixed(1);
    const opacity = (0.85 + frac() * 0.15).toFixed(2);
    for (const line of glyph.split(';')) {
      const pts = line.split(' ').map((pt) => {
        const [gx, gy] = pt.split(',').map(Number) as [number, number];
        const px = gx * sx - cx + (frac() - 0.5) * 1.4;
        const py = gy * sy - cy + (frac() - 0.5) * 1.4;
        return `${(ox + cx + px * cos - py * sin).toFixed(1)} ${(oy + cy + px * sin + py * cos).toFixed(1)}`;
      });
      els.push(
        `<path d="M${pts.join(' L')}" stroke="${stroke}" stroke-width="${width}" stroke-linecap="round" stroke-linejoin="round" fill="none" opacity="${opacity}"/>`,
      );
    }
  }
  for (let i = els.length - 1; i > 0; i--) {
    const j = rnd(i + 1);
    [els[i], els[j]] = [els[j]!, els[i]!];
  }
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${W}" height="${H}" viewBox="0 0 ${W} ${H}"><rect width="100%" height="100%" fill="#f4f4f5"/>${els.join('')}</svg>`;
}

function createCaptcha(): { id: string; svg: string } {
  const now = Date.now();
  if (store.size >= MAX_ENTRIES) sweep(store, now);
  if (store.size >= MAX_ENTRIES) store.delete(store.keys().next().value as string);
  let code = '';
  for (let i = 0; i < 4; i++) code += CHARS[rnd(CHARS.length)];
  const id = crypto.randomBytes(16).toString('hex');
  store.set(id, { code, expires: now + TTL_MS });
  return { id, svg: renderSvg(code) };
}

function verifyCaptcha(id: string | undefined, code: string | undefined): boolean {
  if (!id || !code) return false;
  const v = store.get(id);
  if (!v) return false;
  store.delete(id);
  return v.expires > Date.now() && v.code === code.trim().toUpperCase();
}

export function captchaInfo(): { mode: string; required: boolean; id?: string; svg?: string } {
  const mode = getSystemSettings().login_captcha;
  if (mode === 'off') return { mode: 'off', required: false };
  return { mode, required: mode === 'always', ...createCaptcha() };
}

export type LoginRealm = 'admin' | 'agent' | 'console';
const FAIL_WINDOW_MS = 15 * 60_000;
const FAIL_THRESHOLD = 3;
const USER_FAIL_THRESHOLD = 10;
const USER_LOCK_THRESHOLD = 30;
const GOOD_IPS_PER_USER = 10;

const fails = new Map<string, { count: number; expires: number }>();
const userFails = new Map<string, { count: number; expires: number }>();
const goodIps = new Map<string, string[]>();

const userKey = (realm: LoginRealm, username: string): string => `${realm}:${username.trim().toLowerCase()}`;
const failKey = (realm: LoginRealm, ip: string, username: string): string => `${ip}|${userKey(realm, username)}`;

function countOf(m: Map<string, { count: number; expires: number }>, k: string): number {
  const f = m.get(k);
  if (!f) return 0;
  if (f.expires <= Date.now()) {
    m.delete(k);
    return 0;
  }
  return f.count;
}

function bump(m: Map<string, { count: number; expires: number }>, k: string, now: number): void {
  if (m.size >= MAX_ENTRIES) sweep(m, now);
  if (!m.has(k) && m.size >= MAX_ENTRIES) {
    const oldest = m.keys().next().value;
    if (oldest !== undefined) m.delete(oldest);
  }
  const f = m.get(k);
  if (!f || f.expires <= now) m.set(k, { count: 1, expires: now + FAIL_WINDOW_MS });
  else {
    f.count++;
    f.expires = now + FAIL_WINDOW_MS;
  }
}

export function captchaRequired(realm: LoginRealm, ip: string, username: string): boolean {
  const mode = getSystemSettings().login_captcha;
  if (mode === 'off') return false;
  if (mode === 'always') return true;
  return (
    countOf(fails, failKey(realm, ip, username)) >= FAIL_THRESHOLD ||
    countOf(userFails, userKey(realm, username)) >= USER_FAIL_THRESHOLD
  );
}

export function recordLoginFail(realm: LoginRealm, ip: string, username: string): void {
  const now = Date.now();
  bump(fails, failKey(realm, ip, username), now);
  bump(userFails, userKey(realm, username), now);
}

export function clearLoginFail(realm: LoginRealm, ip: string, username: string): void {
  fails.delete(failKey(realm, ip, username));
  userFails.delete(userKey(realm, username));
}

export function loginThrottled(realm: LoginRealm, ip: string, username: string): boolean {
  if (countOf(userFails, userKey(realm, username)) < USER_LOCK_THRESHOLD) return false;
  return !goodIps.get(userKey(realm, username))?.includes(ip);
}

export function rememberGoodIp(realm: LoginRealm, ip: string, username: string): void {
  const k = userKey(realm, username);
  if (!goodIps.has(k) && goodIps.size >= MAX_ENTRIES) goodIps.delete(goodIps.keys().next().value as string);
  const list = (goodIps.get(k) ?? []).filter((x) => x !== ip);
  list.push(ip);
  goodIps.set(k, list.slice(-GOOD_IPS_PER_USER));
}

export function checkLoginCaptcha(
  realm: LoginRealm,
  ip: string,
  username: string,
  id?: string,
  code?: string,
): string | null {
  if (!captchaRequired(realm, ip, username)) return null;
  if (!id || !code) return '请输入验证码';
  if (!verifyCaptcha(id, code)) return '验证码错误或已过期';
  return null;
}

/**
 * 路由公共辅助：统一 JSON 响应、Zod 校验、分页、CSV 防注入转义、操作者提取。
 */
import type { FastifyReply, FastifyRequest } from 'fastify';
import { z } from 'zod';
import { ApiError, E } from '../errors.js';
import type { Operator } from '../db/types.js';

export function ok<T>(reply: FastifyReply, data?: T) {
  return reply.send(data === undefined ? { code: 0, msg: 'ok' } : { code: 0, msg: 'ok', data });
}

export function fail(reply: FastifyReply, code: number, msg?: string, httpStatus = 400, data?: Record<string, unknown>) {
  return reply.code(httpStatus).send(data ? { code, msg: msg ?? '请求失败', data } : { code, msg: msg ?? '请求失败' });
}

export function parseOr400<T>(schema: z.ZodType<T>, input: unknown): T {
  const res = schema.safeParse(input);
  if (res.success) return res.data;
  const first = res.error.issues[0];
  const path = first?.path?.length ? `${first.path.join('.')}: ` : '';
  throw new ApiError(E.BAD_REQUEST, `${path}${first?.message ?? '参数不合法'}`);
}

export function paging(q: Record<string, unknown>, maxPageSize = 200): { page: number; pageSize: number; offset: number } {
  const page = Math.max(1, Math.floor(Number(q.page) || 1));
  const pageSize = Math.max(1, Math.min(maxPageSize, Math.floor(Number(q.pageSize ?? q.page_size) || 20)));
  return { page, pageSize, offset: (page - 1) * pageSize };
}

export function idParam(raw: string | undefined, label = 'ID'): number {
  const n = Number(raw);
  if (!Number.isInteger(n) || n <= 0) throw new ApiError(E.BAD_REQUEST, `无效的 ${label}`);
  return n;
}

export function opOf(req: FastifyRequest): Operator {
  if (req.principal) {
    return { type: req.principal.kind, id: req.principal.id, name: req.principal.username };
  }
  if (req.admin) return { type: 'admin', id: req.admin.id, name: req.admin.username };
  if (req.agent) return { type: 'agent', id: req.agent.id, name: req.agent.username };
  return { type: 'system', name: 'system' };
}

export function csvCell(v: unknown): string {
  const s = v === null || v === undefined ? '' : String(v);
  const safe = /^[\s\t\r\n]*[=+\-@|]/.test(s) ? `'${s}` : s;
  return /[",\r\n]/.test(safe) ? `"${safe.replace(/"/g, '""')}"` : safe;
}

export function isSafeHttpUrl(raw: string): boolean {
  const v = raw.trim();
  if (!v) return true;
  try {
    const u = new URL(v);
    return u.protocol === 'http:' || u.protocol === 'https:';
  } catch {
    return false;
  }
}

export const nullableTs = z
  .union([z.number().int().nonnegative(), z.string(), z.null(), z.undefined()])
  .transform((v): number | null => {
    if (v === null || v === undefined || v === '') return null;
    if (typeof v === 'number') return v;
    const n = Number(v);
    if (Number.isFinite(n) && n > 0) return Math.floor(n);
    const parsed = Date.parse(v);
    if (!Number.isFinite(parsed)) throw new ApiError(E.BAD_REQUEST, `时间格式不正确：${v}`);
    return parsed;
  });

export const LOGIN_RATE_CONFIG = (max: number) => ({
  rateLimit: {
    max,
    timeWindow: '1 minute',
    allowList: [] as string[],
  },
});

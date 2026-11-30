/**
 * 轻量统一 HTTP 客户端（管理员端 / 代理端 / 安装向导共用）。
 */

export class HttpError extends Error {
  constructor(
    public readonly code: number,
    message: string,
    public readonly status: number,
    public readonly data?: Record<string, unknown>,
  ) {
    super(message);
  }
}

type Realm = 'admin' | 'agent' | 'public';

const TOKEN_KEYS: Record<'admin' | 'agent', string> = {
  admin: 'mixrauth_admin_token',
  agent: 'mixrauth_agent_token',
};

export function getToken(realm: 'admin' | 'agent'): string {
  return localStorage.getItem(TOKEN_KEYS[realm]) || '';
}

export function setToken(realm: 'admin' | 'agent', token: string): void {
  if (token) localStorage.setItem(TOKEN_KEYS[realm], token);
  else localStorage.removeItem(TOKEN_KEYS[realm]);
}

async function request<T>(realm: Realm, method: string, url: string, body?: unknown): Promise<T> {
  const headers: Record<string, string> = {};
  if (realm !== 'public') {
    const tok = getToken(realm);
    if (tok) headers.Authorization = `Bearer ${tok}`;
  }
  const init: RequestInit = { method, headers };
  if (body !== undefined) {
    headers['Content-Type'] = 'application/json';
    init.body = JSON.stringify(body);
  }
  const res = await fetch(url, init);
  const text = await res.text();
  let json: { code?: number; msg?: string; data?: T } = {};
  try {
    json = text ? JSON.parse(text) : {};
  } catch {
    throw new HttpError(res.status, `服务端响应异常 (HTTP ${res.status})`, res.status);
  }
  if (!res.ok || (typeof json.code === 'number' && json.code !== 0)) {
    if (res.status === 401 && realm !== 'public') {
      setToken(realm, '');
      const target = realm === 'admin' ? '/login' : '/agent/login';
      if (window.location.pathname !== target) window.location.assign(target);
    }
    throw new HttpError(
      json.code ?? res.status,
      json.msg || `请求失败 (HTTP ${res.status})`,
      res.status,
      json.data as Record<string, unknown> | undefined,
    );
  }
  return json.data as T;
}

export async function downloadWithAuth(realm: 'admin' | 'agent', method: 'GET' | 'POST', url: string, fallbackName: string): Promise<void> {
  const tok = getToken(realm);
  const res = await fetch(url, {
    method,
    headers: tok ? { Authorization: `Bearer ${tok}` } : {},
  });
  if (!res.ok) {
    const text = await res.text().catch(() => '');
    throw new Error(text || `下载失败 (HTTP ${res.status})`);
  }
  const disp = res.headers.get('Content-Disposition') || '';
  const match = disp.match(/filename\*?=(?:UTF-8''|"?)([^";]+)/i);
  const filename = match ? decodeURIComponent(match[1].replace(/"/g, '')) : fallbackName;
  const blob = await res.blob();
  const a = document.createElement('a');
  const href = URL.createObjectURL(blob);
  a.href = href;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(href), 2000);
}

export const adminApi = {
  get: <T>(path: string) => request<T>('admin', 'GET', `/admin/api${path}`),
  post: <T>(path: string, body?: unknown) => request<T>('admin', 'POST', `/admin/api${path}`, body),
  put: <T>(path: string, body?: unknown) => request<T>('admin', 'PUT', `/admin/api${path}`, body),
  del: <T>(path: string) => request<T>('admin', 'DELETE', `/admin/api${path}`),
  download: (method: 'GET' | 'POST', path: string, fallbackName: string) =>
    downloadWithAuth('admin', method, `/admin/api${path}`, fallbackName),
};

export const agentApi = {
  get: <T>(path: string) => request<T>('agent', 'GET', `/agent/api${path}`),
  post: <T>(path: string, body?: unknown) => request<T>('agent', 'POST', `/agent/api${path}`, body),
  put: <T>(path: string, body?: unknown) => request<T>('agent', 'PUT', `/agent/api${path}`, body),
  del: <T>(path: string) => request<T>('agent', 'DELETE', `/agent/api${path}`),
  download: (method: 'GET' | 'POST', path: string, fallbackName: string) =>
    downloadWithAuth('agent', method, `/agent/api${path}`, fallbackName),
};

export const installApi = {
  get: <T>(path: string) => request<T>('public', 'GET', `/install/api${path}`),
  post: <T>(path: string, body?: unknown) => request<T>('public', 'POST', `/install/api${path}`, body),
};

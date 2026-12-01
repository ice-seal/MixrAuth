/**
 * 统一控制台 HTTP 客户端（/console/api/* 与 /install/api/*）。
 * 使用 Nova-admin 的 local('accessToken') 单一令牌，统一错误处理、401 清理与文件下载。
 */
import { local } from '@/utils'

export class HttpError extends Error {
  constructor(
    public readonly code: number,
    message: string,
    public readonly status: number,
    public readonly data?: Record<string, unknown>,
  ) {
    super(message)
  }
}

export function getConsoleToken(): string {
  return local.get('accessToken') || ''
}

export function setConsoleToken(token: string): void {
  if (token)
    local.set('accessToken', token)
  else
    local.remove('accessToken')
}

async function request<T>(auth: boolean, method: string, url: string, body?: unknown): Promise<T> {
  const headers: Record<string, string> = {}
  if (auth) {
    const tok = getConsoleToken()
    if (tok)
      headers.Authorization = `Bearer ${tok}`
  }
  const init: RequestInit = { method, headers }
  if (body !== undefined) {
    headers['Content-Type'] = 'application/json'
    init.body = JSON.stringify(body)
  }

  const res = await fetch(url, init)
  const text = await res.text()
  let json: { code?: number, msg?: string, data?: T } = {}
  try {
    json = text ? JSON.parse(text) : {}
  }
  catch {
    throw new HttpError(res.status, `服务端响应异常 (HTTP ${res.status})`, res.status)
  }

  if (!res.ok || (typeof json.code === 'number' && json.code !== 0)) {
    if (res.status === 401 && auth) {
      setConsoleToken('')
      local.remove('userInfo')
      if (!url.endsWith('/auth/me') && window.location.pathname !== '/login') {
        window.location.assign(`/login?redirect=${encodeURIComponent(window.location.pathname + window.location.search)}`)
      }
    }
    throw new HttpError(
      json.code ?? res.status,
      json.msg || `请求失败 (HTTP ${res.status})`,
      res.status,
      json.data as Record<string, unknown> | undefined,
    )
  }
  return json.data as T
}

export async function downloadConsoleFile(method: 'GET' | 'POST', url: string, fallbackName: string): Promise<void> {
  const tok = getConsoleToken()
  const res = await fetch(url, {
    method,
    headers: tok ? { Authorization: `Bearer ${tok}` } : {},
  })
  if (!res.ok) {
    if (res.status === 401) {
      setConsoleToken('')
      local.remove('userInfo')
      if (window.location.pathname !== '/login') {
        window.location.assign(`/login?redirect=${encodeURIComponent(window.location.pathname + window.location.search)}`)
      }
    }
    const text = await res.text().catch(() => '')
    let msg = ''
    try {
      const parsed = text ? JSON.parse(text) as { msg?: string } : null
      msg = parsed?.msg || ''
    }
    catch {
      msg = text
    }
    throw new Error(msg || `下载失败 (HTTP ${res.status})`)
  }
  const disp = res.headers.get('Content-Disposition') || ''
  const match = disp.match(/filename\*?=(?:UTF-8''|"?)([^";]+)/i)
  const filename = match ? decodeURIComponent(match[1].replace(/"/g, '')) : fallbackName
  const blob = await res.blob()
  const a = document.createElement('a')
  const href = URL.createObjectURL(blob)
  a.href = href
  a.download = filename
  document.body.appendChild(a)
  a.click()
  a.remove()
  setTimeout(() => URL.revokeObjectURL(href), 2000)
}

export const consoleApi = {
  get: <T>(path: string) => request<T>(true, 'GET', `/console/api${path}`),
  post: <T>(path: string, body?: unknown) => request<T>(true, 'POST', `/console/api${path}`, body),
  put: <T>(path: string, body?: unknown) => request<T>(true, 'PUT', `/console/api${path}`, body),
  del: <T>(path: string) => request<T>(true, 'DELETE', `/console/api${path}`),
  publicGet: <T>(path: string) => request<T>(false, 'GET', `/console/api${path}`),
  publicPost: <T>(path: string, body?: unknown) => request<T>(false, 'POST', `/console/api${path}`, body),
  download: (method: 'GET' | 'POST', path: string, fallbackName: string) =>
    downloadConsoleFile(method, `/console/api${path}`, fallbackName),
}

export const installApi = {
  get: <T>(path: string) => request<T>(false, 'GET', `/install/api${path}`),
  post: <T>(path: string, body?: unknown) => request<T>(false, 'POST', `/install/api${path}`, body),
}

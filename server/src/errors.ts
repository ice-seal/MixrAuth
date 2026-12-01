/** 统一业务错误码与错误类型（服务端与客户端 SDK 共享同一套语义） */
export const E = {
  OK: 0,
  CARD_NOT_FOUND: 1001,
  CARD_BANNED: 1002,
  CARD_EXPIRED: 1003,
  HWID_MISMATCH: 1004,
  APP_DISABLED: 1006,
  APP_MAINTENANCE: 1007,
  VERSION_TOO_LOW: 1008,
  SESSION_INVALID: 1009,
  KICKED: 1010,
  UNBIND_LIMIT: 1011,
  BAD_REQUEST: 1012,
  NOT_LOGGED_IN: 1014,
  RATE_LIMIT: 1016,
  CARD_NOT_ACTIVATED: 1017,
  BLACKLISTED: 1018,
  TRIAL_DISABLED: 1019,
  TRIAL_ENDED: 1020,
  DEVICE_LIMIT: 1022,
  FROZEN: 1023,
  FUNC_NOT_FOUND: 1024,
  FUNC_ERROR: 1025,
  RESOURCE_NOT_FOUND: 1026,
  INTEGRITY_FAILED: 1027,
  FUNC_LIMIT: 1028,
  POINTS_EXHAUSTED: 1029,
  CARD_TYPE_LIMIT: 1030,
} as const;

export type ErrorCode = (typeof E)[keyof typeof E];

export const EMSG: Record<number, string> = {
  [E.OK]: 'ok',
  [E.CARD_NOT_FOUND]: '卡密不存在',
  [E.CARD_BANNED]: '卡密已被封禁',
  [E.CARD_EXPIRED]: '卡密已到期',
  [E.HWID_MISMATCH]: '设备绑定不匹配',
  [E.APP_DISABLED]: '应用不存在或已停用',
  [E.APP_MAINTENANCE]: '应用维护中',
  [E.VERSION_TOO_LOW]: '客户端版本过低，请更新',
  [E.SESSION_INVALID]: '会话已失效，请重新登录',
  [E.KICKED]: '账号已在其他位置登录或被管理员下线',
  [E.UNBIND_LIMIT]: '已达到解绑次数上限',
  [E.BAD_REQUEST]: '请求参数不合法',
  [E.NOT_LOGGED_IN]: '请先登录',
  [E.RATE_LIMIT]: '请求过于频繁，请稍后再试',
  [E.CARD_NOT_ACTIVATED]: '卡密尚未激活',
  [E.BLACKLISTED]: '当前设备或网络已被限制访问',
  [E.TRIAL_DISABLED]: '该应用未开启免费试用',
  [E.TRIAL_ENDED]: '本机免费试用已结束',
  [E.DEVICE_LIMIT]: '已达到该卡允许绑定的设备上限',
  [E.FROZEN]: '卡密或应用已冻结',
  [E.FUNC_NOT_FOUND]: '云函数不存在或已停用',
  [E.FUNC_ERROR]: '云函数执行出错',
  [E.RESOURCE_NOT_FOUND]: '资源文件不存在或已停用',
  [E.INTEGRITY_FAILED]: '程序完整性校验未通过',
  [E.FUNC_LIMIT]: '云函数今日调用次数已达上限',
  [E.POINTS_EXHAUSTED]: '点数不足',
  [E.CARD_TYPE_LIMIT]: '当前设备已达到该卡种的周期使用次数上限',
};

export class ApiError extends Error {
  constructor(
    public readonly code: number,
    message?: string,
    public readonly data?: Record<string, unknown>,
    public readonly httpStatus = 400,
  ) {
    super(message ?? EMSG[code] ?? '请求失败');
  }
}

export function normalizeSiteUrl(raw: string | undefined): string {
  const v = (raw ?? '').trim();
  if (!v) return '';
  const withScheme = /^https?:\/\//i.test(v) ? v : `https://${v}`;
  let u: URL;
  try {
    u = new URL(withScheme);
  } catch {
    throw new ApiError(E.BAD_REQUEST, `站点访问地址格式不正确：${v}`);
  }
  if (u.protocol !== 'http:' && u.protocol !== 'https:') {
    throw new ApiError(E.BAD_REQUEST, '站点访问地址仅支持 http 或 https');
  }
  const p = u.pathname.replace(/\/+$/, '');
  return p ? `${u.origin}${p}` : u.origin;
}

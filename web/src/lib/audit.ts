/**
 * 审计事件中文化字典、错误码释义、可读摘要与结构化明细提取。
 * 统一用于概览页「最近操作记录」、安全风控「近期风控拦截事件」与「审计日志」及详情抽屉。
 */
import type { NaiveTagType } from '@/theme/yingqing';
import { fmtTime } from '@/lib/format';

const ACTION_LABELS: Record<string, string> = {
  // 客户端登录与会话
  card_login: '卡密登录',
  card_activate: '卡密激活',
  login_fail: '登录失败',
  card_unbind: '自助解绑',
  card_admin_unbind: '强制解绑',
  card_rebind: '更换设备',
  card_auto_unban: '自动解封',
  points_consume: '点数扣减',
  trial_start: '开启试用',
  trial_reset: '重置试用',

  // 风控与安全拦截
  client_warn: '客户端告警',
  client_report: '异常上报',
  integrity_fail: '完整性拦截',
  blacklist_hit: '黑名单拦截',
  card_type_limit: '卡种限用拦截',
  func_limit: '云函数限流',
  func_error: '云函数异常',

  // 卡密与卡种管理
  cards_generate: '批量制卡',
  cards_import: '导入卡密',
  cards_batch_ban: '批量封禁',
  cards_batch_unban: '批量解封',
  cards_batch_freeze: '批量冻结',
  cards_batch_unfreeze: '批量解冻',
  cards_batch_add_time: '批量加减时长',
  cards_batch_add_points: '批量改点',
  cards_batch_set_note: '批量备注',
  cards_batch_extra_unbinds: '调整解绑上限',
  cards_batch_unbind_all: '批量解绑',
  cards_batch_extend: '批量续期',
  cards_batch_unbind: '批量解绑',
  cards_batch_kick: '批量踢下线',
  cards_batch_delete: '批量删除',
  cards_batch_points: '批量改点',
  cards_batch_note: '批量备注',
  card_type_create: '创建卡种',
  card_type_update: '更新卡种',
  card_type_delete: '删除卡种',
  card_type_hwid_reset: '重置卡种限用',

  // 应用与云端配置
  app_create: '创建应用',
  app_update: '修改应用',
  app_delete: '删除应用',
  app_freeze: '冻结应用',
  app_unfreeze: '解冻应用',
  app_sign_key_reset: '重置签名密钥',
  app_sign_key_standby: '生成备用密钥',
  app_sign_key_promote: '切换主密钥',
  app_sign_key_clear: '清理旧密钥',
  app_version_publish: '发布版本',
  app_version_delete: '删除版本',
  app_hash_add: '登记白名单',
  app_hash_delete: '移除白名单',
  var_upsert: '更新云变量',
  var_delete: '删除云变量',
  announcement_create: '发布公告',
  announcement_update: '编辑公告',
  announcement_delete: '删除公告',
  func_save: '保存云函数',
  func_update: '更新云函数',
  func_delete: '删除云函数',
  resource_upload: '上传云资源',
  resource_update: '更新云资源',
  resource_delete: '删除云资源',

  // 代理分销
  agent_login: '代理登录',
  agent_change_password: '代理改密',
  agent_create: '新增代理',
  agent_update: '更新代理',
  agent_delete: '删除代理',
  agent_balance: '余额调整',
  agent_transfer: '余额划转',
  agent_notice_create: '发布代理公告',
  agent_notice_update: '编辑代理公告',
  agent_notice_delete: '删除代理公告',

  // 黑白名单、管理员与系统
  blacklist_add: '新增名单',
  blacklist_delete: '删除名单',
  admin_login: '管理员登录',
  admin_login_fail: '后台登录失败',
  console_login_fail: '控制台登录失败',
  admin_change_password: '修改密码',
  admin_create: '新增管理员',
  admin_update: '修改管理员',
  admin_delete: '删除管理员',
  settings_update: '更新设置',
  db_backup_download: '导出备份',
  logs_cleanup: '清理审计日志',
  system_install: '系统初始化',
};

export const ERROR_CODE_LABELS: Record<number, string> = {
  1001: '卡密不存在',
  1002: '卡密已被封禁',
  1003: '卡密已到期',
  1004: '设备绑定不匹配',
  1006: '应用已停用',
  1007: '应用维护中',
  1008: '客户端版本过低',
  1009: '会话已失效',
  1010: '账号被踢下线',
  1011: '已达解绑次数上限',
  1012: '请求参数不合法',
  1014: '未登录',
  1016: '请求过于频繁',
  1017: '卡密尚未激活',
  1018: '命中黑名单拦截',
  1019: '未开启免费试用',
  1020: '免费试用已结束',
  1022: '超出最大绑定设备数',
  1023: '卡密或应用已冻结',
  1024: '云函数不存在或已禁用',
  1025: '云函数执行出错',
  1026: '资源文件不存在',
  1027: '程序指纹未命中白名单',
  1028: '云函数达今日上限',
  1029: '点卡点数不足',
  1030: '设备达卡种周期使用上限',
};

const INTEGRITY_MODE_LABELS: Record<string, string> = {
  off: '关闭',
  log: '仅记录',
  enforce: '强制拦截',
};

const APP_STATUS_LABELS: Record<string, string> = {
  enabled: '正常运行',
  maintenance: '维护中',
  disabled: '已停用',
};

const DETAIL_FIELD_LABELS: Record<string, string> = {
  binary_hash: '上报程序指纹 (SHA-256)',
  sha256: '白名单指纹 (SHA-256)',
  whitelisted: '白名单状态',
  whitelisted_at: '加白时间',
  whitelisted_by: '加白操作人',
  resolved_events: '同步更新事件数',
  mode: '校验模式',
  integrity_mode: '程序指纹校验模式',
  code: '拦截状态码',
  reason: '原因',
  detail: '附加明细',
  error: '错误信息',
  banned: '是否触发封卡',
  hwid: '设备码 (HWID)',
  oldHwid: '原设备码',
  newHwid: '新设备码',
  version: '客户端版本',
  latest_version: '最新版本',
  min_version: '最低允许版本',
  status: '状态',
  heartbeat_interval: '心跳间隔 (秒)',
  allow_multi_login: '允许同设备多开',
  max_unbinds: '最大解绑次数',
  unbind_deduct_hours: '解绑扣时 (小时)',
  trial_enabled: '开启免费试用',
  trial_seconds: '试用时长 (秒)',
  name: '名称',
  title: '标题',
  key: '变量键名',
  value: '目标值',
  list: '名单类型',
  type: '匹配维度',
  username: '账号名',
  role: '角色',
  count: '数量',
  generated: '生成数量',
  imported: '导入数量',
  affected: '影响条数',
  bound: '已绑设备数',
  card_type_id: '卡种 ID',
  card_type: '卡种名称',
  used: '周期内已用次数',
  limit: '周期限用上限',
  period_days: '限用统计周期',
  amount: '扣减点数',
  remaining: '剩余点数',
  delta: '金额变动',
  balance_after: '变动后余额',
  frozen_cards: '连带冻结卡数',
  unfrozen_cards: '连带解冻卡数',
  bytes: '文件大小',
  size: '文件大小',
  note: '备注',
  batch_id: '批次号',
  cleanup_mode: '清理方式',
  category: '日志分类',
  scope: '作用范围',
  action: '筛选事件',
  older_than_days: '保留天数',
  deleted: '清理条数',
};

export function auditActionLabel(action: string): string {
  if (ACTION_LABELS[action]) return ACTION_LABELS[action];
  if (action.startsWith('cards_batch_')) return '批量改卡';
  return action;
}

export function auditActionTagType(action: string): NaiveTagType {
  // 先判断 unban / unfreeze，避免被下方的 ban / freeze 子串遮蔽
  if (action.includes('unban') || action.includes('unfreeze')) {
    return 'success';
  }
  if (
    action.includes('fail') ||
    action.includes('deny') ||
    action.includes('err') ||
    action.includes('ban') ||
    action.includes('risk') ||
    action.includes('report') ||
    action.includes('warn') ||
    action.includes('blacklist_hit') ||
    action.includes('limit') ||
    action.includes('delete') ||
    action.includes('kick')
  ) {
    return 'error';
  }
  if (action.includes('freeze') || action.includes('unbind') || action.includes('reset') || action.includes('cleanup')) {
    return 'warning';
  }
  if (
    action.includes('login') ||
    action.includes('activate') ||
    action.includes('publish') ||
    action.includes('promote')
  ) {
    return 'success';
  }
  if (
    action.includes('create') ||
    action.includes('generate') ||
    action.includes('import') ||
    action.includes('upload') ||
    action.includes('add') ||
    action.includes('save')
  ) {
    return 'info';
  }
  return 'default';
}

export function parseAuditDetail(raw: unknown): Record<string, any> | null {
  if (!raw) return null;
  if (typeof raw === 'object') return raw as Record<string, any>;
  if (typeof raw !== 'string') return null;
  try {
    const parsed = JSON.parse(raw);
    return parsed && typeof parsed === 'object' ? parsed : null;
  } catch {
    return null;
  }
}

export function formatErrorCode(code: unknown): string {
  const n = Number(code);
  if (!Number.isFinite(n)) return String(code);
  return ERROR_CODE_LABELS[n] ? `${ERROR_CODE_LABELS[n]} (${n})` : `错误码 ${n}`;
}

function formatModeLabel(mode: unknown): string {
  const s = String(mode ?? '');
  return INTEGRITY_MODE_LABELS[s] || s;
}

/**
 * 为日志行提取可读的业务对象 / 摘要（优先展示卡密，其次提取 detail 中的实体名称或数量）。
 */
export function auditTargetSummary(row: {
  action?: string;
  card_key?: string | null;
  app_id?: string | null;
  ip?: string | null;
  detail?: unknown;
}): string {
  if (row.card_key) return row.card_key;
  const d = parseAuditDetail(row.detail);
  const action = row.action || '';

  if (d) {
    if (action === 'cards_generate') {
      const n = d.count ?? d.generated;
      const typeName = d.card_type_name || d.card_type;
      if (n && typeName) return `${typeName} × ${n} 张`;
      if (n) return `生成 ${n} 张卡密`;
    }
    if (action === 'cards_import' && d.imported !== undefined) {
      return `导入 ${d.imported} 张卡密`;
    }
    if (action.startsWith('cards_batch_') && d.affected !== undefined) {
      return `影响 ${d.affected} 张卡密`;
    }
    if (d.title) return String(d.title);
    if (d.name) return String(d.name);
    if (d.version) return `v${d.version}`;
    if (d.key) return `变量 ${d.key}`;
    if (d.username) return String(d.username);
    if (d.value) return String(d.value);
    if (d.hwid) return `设备 ${String(d.hwid).slice(0, 18)}`;
    if (d.sha256) return `指纹 ${String(d.sha256).slice(0, 12)}…`;
    if (d.reason) return String(d.reason);
  }

  return row.ip || row.app_id || '系统';
}

export const RISK_ACTIONS = new Set([
  'client_warn',
  'client_report',
  'integrity_fail',
  'blacklist_hit',
  'func_limit',
  'card_type_limit',
]);

export const RISK_ACTION_OPTIONS: Array<{ label: string; value: string }> = [
  { label: '全部风控类型', value: 'all' },
  { label: '完整性拦截', value: 'integrity_fail' },
  { label: '异常上报', value: 'client_report' },
  { label: '客户端告警', value: 'client_warn' },
  { label: '黑名单拦截', value: 'blacklist_hit' },
  { label: '卡种限用拦截', value: 'card_type_limit' },
  { label: '云函数限流', value: 'func_limit' },
];

export const CLIENT_ACTION_OPTIONS: Array<{ label: string; value: string }> = [
  { label: '全部客户端事件', value: 'all' },
  { label: '卡密登录', value: 'card_login' },
  { label: '卡密激活', value: 'card_activate' },
  { label: '登录失败', value: 'login_fail' },
  { label: '自助解绑', value: 'card_unbind' },
  { label: '更换设备', value: 'card_rebind' },
  { label: '开启试用', value: 'trial_start' },
  { label: '点数扣减', value: 'points_consume' },
  { label: '云函数异常', value: 'func_error' },
];

export const AUDIT_ACTION_OPTIONS: Array<{ label: string; value: string }> = [
  { label: '全部管理事件', value: 'all' },
  { label: '管理员登录', value: 'admin_login' },
  { label: '代理登录', value: 'agent_login' },
  { label: '控制台登录失败', value: 'console_login_fail' },
  { label: '批量制卡', value: 'cards_generate' },
  { label: '导入卡密', value: 'cards_import' },
  { label: '批量封禁', value: 'cards_batch_ban' },
  { label: '批量解封', value: 'cards_batch_unban' },
  { label: '批量冻结', value: 'cards_batch_freeze' },
  { label: '批量解冻', value: 'cards_batch_unfreeze' },
  { label: '批量加时', value: 'cards_batch_add_time' },
  { label: '批量删卡', value: 'cards_batch_delete' },
  { label: '强制解绑', value: 'card_admin_unbind' },
  { label: '登记白名单', value: 'app_hash_add' },
  { label: '移除白名单', value: 'app_hash_delete' },
  { label: '新增黑白名单', value: 'blacklist_add' },
  { label: '删除黑白名单', value: 'blacklist_delete' },
  { label: '重置卡种限用', value: 'card_type_hwid_reset' },
  { label: '重置试用', value: 'trial_reset' },
  { label: '新增应用', value: 'app_create' },
  { label: '修改应用', value: 'app_update' },
  { label: '重置验签密钥', value: 'app_rotate_key' },
  { label: '发布云函数', value: 'func_save' },
  { label: '更新远程变量', value: 'var_set' },
  { label: '上传云资源', value: 'resource_upload' },
  { label: '新增代理', value: 'agent_create' },
  { label: '余额调整', value: 'agent_balance' },
  { label: '余额划转', value: 'agent_transfer' },
  { label: '新增管理员', value: 'admin_create' },
  { label: '更新设置', value: 'settings_update' },
  { label: '清理审计日志', value: 'logs_cleanup' },
  { label: '导出备份', value: 'db_backup_download' },
];

export function extractDetailHwid(raw: unknown): string {
  const d = parseAuditDetail(raw);
  if (!d) return '';
  return String(d.hwid ?? d.newHwid ?? d.oldHwid ?? '').trim();
}

export function isRiskAction(action: string | null | undefined): boolean {
  return Boolean(action && RISK_ACTIONS.has(action));
}

export interface RiskResolutionLike {
  action?: string;
  resolution?: string | null;
  resolution_action?: string | null;
  resolution_by?: string | null;
  resolution_at?: number | null;
}

const RESOLUTION_ACTION_LABELS: Record<string, string> = {
  whitelist_hash: '已加白',
  auto_ban_card: '已自动封卡',
  ban_card: '已封卡',
  blacklist_hwid: '已拉黑设备',
  blacklist_ip: '已拉黑 IP',
  reset_limit: '已重置限用',
  manual: '已处理',
  ignore: '已忽略',
};

const RESOLUTION_ACTION_FULL_LABELS: Record<string, string> = {
  whitelist_hash: '已加入白名单（后续放行）',
  auto_ban_card: '客户端风控已自动封禁该卡密',
  ban_card: '已封禁关联卡密并踢下线',
  blacklist_hwid: '已拉黑该设备 (HWID) 并踢下线',
  blacklist_ip: '已拉黑来源 IP 并踢下线',
  reset_limit: '已重置该设备的卡种限用计数',
  manual: '已人工确认处理',
  ignore: '已忽略此事件',
};

export function isRiskDisposed(row: RiskResolutionLike | null | undefined): boolean {
  return Boolean(row && isRiskAction(row.action) && row.resolution);
}

export function resolutionMeta(row: RiskResolutionLike | null | undefined): {
  kind: 'none' | 'open' | 'resolved' | 'ignored';
  label: string;
  fullLabel: string;
  dotColor: string;
  textClass: string;
} {
  if (!row || !isRiskAction(row.action)) {
    return { kind: 'none', label: '—', fullLabel: '', dotColor: '', textClass: 'muted' };
  }
  if (row.resolution === 'ignored') {
    return {
      kind: 'ignored',
      label: '已忽略',
      fullLabel: RESOLUTION_ACTION_FULL_LABELS.ignore,
      dotColor: '#8E8E93',
      textClass: 'muted',
    };
  }
  if (row.resolution === 'resolved') {
    const act = row.resolution_action || 'manual';
    return {
      kind: 'resolved',
      label: RESOLUTION_ACTION_LABELS[act] || '已处理',
      fullLabel: RESOLUTION_ACTION_FULL_LABELS[act] || '已处理',
      dotColor: '#28CD41',
      textClass: 'text-success',
    };
  }
  return {
    kind: 'open',
    label: '待处理',
    fullLabel: '尚未处置',
    dotColor: '#FF3B30',
    textClass: 'text-danger',
  };
}

/**
 * 为安全风控 / 审计日志的「详情」列生成具体、直白的可读摘要（不丢关键字段）。
 */
export function auditDetailSummary(raw: unknown, action = ''): string {
  if (!raw) return '—';
  const d = parseAuditDetail(raw);
  if (!d) return String(raw);

  // 1. 完整性拦截：清晰展示上报指纹与当时的校验模式（处置状态由独立列呈现）
  if (action === 'integrity_fail' || 'binary_hash' in d) {
    const parts: string[] = [];
    const hash = String(d.binary_hash ?? '').trim();
    const modeText = d.mode ? formatModeLabel(d.mode) : '';
    if (!hash || hash === '(empty)') {
      parts.push(modeText ? `未上报指纹（${modeText}）` : '未上报程序指纹');
    } else {
      parts.push(modeText ? `指纹 ${hash.slice(0, 12)}…（${modeText}）` : `指纹 ${hash.slice(0, 12)}…`);
    }
    if (d.hwid) parts.push(`设备: ${d.hwid}`);
    return parts.join(' · ');
  }

  // 2. 卡种单机周期限用拦截 / 重置
  if (action === 'card_type_limit') {
    const parts: string[] = [];
    const ctName = d.card_type ? `「${d.card_type}」` : '该卡种';
    const periodText = Number(d.period_days) > 0 ? `每 ${d.period_days} 天` : '终身累计';
    if (d.used !== undefined && d.limit !== undefined) {
      parts.push(`${ctName}已用 ${d.used}/${d.limit} 次（${periodText}）`);
    } else {
      parts.push(`${ctName}已达单机限用上限（${periodText}）`);
    }
    if (d.hwid) parts.push(`设备: ${d.hwid}`);
    return parts.join(' · ');
  }

  if (action === 'card_type_hwid_reset') {
    const parts: string[] = [];
    if (d.card_type) parts.push(`卡种「${d.card_type}」`);
    if (d.hwid === 'ALL') parts.push('清空全部设备');
    else if (d.hwid) parts.push(`设备: ${d.hwid}`);
    if (d.affected !== undefined) parts.push(`清除 ${d.affected} 条`);
    return parts.join(' · ') || '重置卡种限用';
  }

  // 3. 登录失败：把数字错误码直接翻成中文原因
  if (action === 'login_fail') {
    const parts: string[] = [];
    if (d.code !== undefined) parts.push(formatErrorCode(d.code));
    else if (d.reason === 'not_found') parts.push('卡密不存在');
    else if (d.reason) parts.push(String(d.reason));
    if (d.hwid) parts.push(`设备: ${d.hwid}`);
    if (d.bound !== undefined) parts.push(`已绑 ${d.bound} 台`);
    return parts.join(' · ') || '登录失败';
  }

  // 3. 客户端风控告警 / 异常上报
  if (action === 'client_warn' || action === 'client_report') {
    const parts: string[] = [];
    if (d.reason) parts.push(String(d.reason));
    if (d.detail) parts.push(String(d.detail));
    if (d.banned) parts.push('已自动封卡');
    if (d.hwid) parts.push(`设备: ${d.hwid}`);
    return parts.join(' · ') || '客户端风险上报';
  }

  // 4. 白名单指纹登记 / 移除
  if (action === 'app_hash_add' || action === 'app_hash_delete' || d.sha256) {
    const parts: string[] = [];
    if (d.sha256) parts.push(`指纹: ${String(d.sha256).slice(0, 12)}…`);
    if (d.version) parts.push(`v${d.version}`);
    if (d.note) parts.push(String(d.note));
    return parts.join(' · ');
  }

  // 5. 云函数报错
  if (action === 'func_error' || d.error) {
    const parts: string[] = [];
    if (d.name) parts.push(`函数 ${d.name}`);
    if (d.error) parts.push(String(d.error));
    return parts.join('：');
  }

  // 6. 清理审计日志
  if (action === 'logs_cleanup') {
    const modeMap: Record<string, string> = {
      selected: '按勾选删除',
      resolved_risk: '已处置风控事件',
      resolved_integrity: '已加白完整性事件',
      by_age: Number(d.older_than_days) > 0 ? `${d.older_than_days} 天前日志` : '历史日志',
      purge: '清空所选范围',
    };
    const parts: string[] = [];
    if (d.cleanup_mode) parts.push(modeMap[String(d.cleanup_mode)] || String(d.cleanup_mode));
    if (d.deleted !== undefined) parts.push(`清理 ${d.deleted} 条`);
    if (d.scope && d.scope !== 'all') parts.push(d.scope === '__platform__' ? '仅平台级' : `应用 ${d.scope}`);
    return parts.join(' · ') || '清理审计日志';
  }

  // 7. 修改应用配置：挑出最有意义的配置变更项
  if (action === 'app_update') {
    const parts: string[] = [];
    if (d.integrity_mode) parts.push(`指纹校验: ${formatModeLabel(d.integrity_mode)}`);
    if (d.status) parts.push(`状态: ${APP_STATUS_LABELS[String(d.status)] || d.status}`);
    if (d.heartbeat_interval !== undefined) parts.push(`心跳: ${d.heartbeat_interval}s`);
    if (d.latest_version) parts.push(`版本: v${d.latest_version}`);
    if (d.trial_enabled !== undefined) parts.push(`试用: ${d.trial_enabled ? '开启' : '关闭'}`);
    if (parts.length > 0) return parts.join(' · ');
  }

  // 7. 通用兜底摘要
  const parts: string[] = [];
  if (d.code !== undefined) parts.push(formatErrorCode(d.code));
  if (d.reason) parts.push(`原因: ${d.reason}`);
  if (d.count !== undefined) parts.push(`数量: ${d.count}`);
  if (d.imported !== undefined) parts.push(`导入: ${d.imported}`);
  if (d.affected !== undefined) parts.push(`影响: ${d.affected} 条`);
  if (d.title) parts.push(`标题: ${d.title}`);
  if (d.name) parts.push(`名称: ${d.name}`);
  if (d.version) parts.push(`版本: v${d.version}`);
  if (d.hwid) parts.push(`设备: ${String(d.hwid).slice(0, 18)}`);
  if (d.username) parts.push(`账号: ${d.username}`);
  if (d.value) parts.push(`目标: ${d.value}`);
  if (d.key) parts.push(`键: ${d.key}`);
  if (d.delta !== undefined) parts.push(`变动: ${(Number(d.delta) / 100).toFixed(2)} 元`);
  if (parts.length > 0) return parts.join(' · ');
  return typeof raw === 'string' ? raw : JSON.stringify(raw);
}

export interface AuditDetailEntry {
  key: string;
  label: string;
  value: string;
  rawValue: string;
  mono?: boolean;
  copyable?: boolean;
  tone?: 'danger' | 'warning' | 'success' | 'default';
}

/**
 * 将 logs.detail JSON 拆解为面向详情抽屉的结构化中文字段列表（保留 100% 完整信息不截断）。
 */
export function auditDetailEntries(raw: unknown): AuditDetailEntry[] {
  const d = parseAuditDetail(raw);
  if (!d) {
    if (!raw) return [];
    const s = String(raw);
    return [{ key: 'raw', label: '详情内容', value: s, rawValue: s, mono: true, copyable: true }];
  }

  const out: AuditDetailEntry[] = [];
  for (const [k, v] of Object.entries(d)) {
    if (v === undefined || v === null || v === '') continue;
    const label = DETAIL_FIELD_LABELS[k] || k;
    let value = '';
    let rawValue = typeof v === 'string' ? v : JSON.stringify(v);
    let mono = false;
    let copyable = false;
    let tone: AuditDetailEntry['tone'] = 'default';

    if (k === 'binary_hash') {
      mono = true;
      if (v === '(empty)') {
        value = '未上报（客户端未携带 binary_hash）';
        rawValue = '';
        tone = 'danger';
      } else {
        value = String(v);
        rawValue = String(v);
        copyable = true;
        tone = d.whitelisted ? 'success' : 'warning';
      }
    } else if (k === 'whitelisted') {
      value = v ? '已加入白名单（后续放行）' : '未加入白名单';
      tone = v ? 'success' : 'warning';
    } else if (k === 'whitelisted_at') {
      mono = true;
      value = fmtTime(Number(v));
    } else if (k === 'resolved_events') {
      value = `${Number(v)} 条历史拦截事件`;
      tone = Number(v) > 0 ? 'success' : 'default';
    } else if (k === 'cleanup_mode') {
      const m: Record<string, string> = {
        selected: '按勾选批量删除',
        resolved_risk: '仅清理已处置/已忽略的风控事件',
        resolved_integrity: '仅清理已加白的完整性拦截事件',
        by_age: '按保留天数清理历史日志',
        purge: '清空所选范围全部日志',
      };
      value = m[String(v)] || String(v);
    } else if (k === 'category') {
      const cm: Record<string, string> = { all: '全部分类', audit: '操作审计', client: '客户端流水', risk: '风控记录' };
      value = cm[String(v)] || String(v);
    } else if (k === 'scope') {
      value = v === 'all' ? '全部日志（含平台级）' : v === '__platform__' ? '仅平台级' : `应用 ${v}`;
    } else if (k === 'older_than_days') {
      value = Number(v) > 0 ? `保留最近 ${Number(v)} 天（清理更早记录）` : '不按天数保留（清理全部命中项）';
    } else if (k === 'deleted') {
      value = `${Number(v)} 条`;
      tone = 'warning';
    } else if (k === 'action') {
      value = v === 'all' ? '全部事件' : auditActionLabel(String(v));
    } else if (k === 'sha256') {
      mono = true;
      value = String(v);
      rawValue = String(v);
      copyable = true;
    } else if (k === 'mode' || k === 'integrity_mode') {
      value = formatModeLabel(v);
      tone = v === 'enforce' ? 'danger' : v === 'log' ? 'warning' : 'default';
    } else if (k === 'status' && APP_STATUS_LABELS[String(v)]) {
      value = APP_STATUS_LABELS[String(v)]!;
    } else if (k === 'code') {
      value = formatErrorCode(v);
      tone = 'danger';
    } else if (k === 'banned') {
      value = v ? '是（已自动封禁该卡密）' : '否（仅记录告警）';
      tone = v ? 'danger' : 'default';
    } else if (k === 'hwid' || k === 'oldHwid' || k === 'newHwid' || k === 'batch_id') {
      mono = true;
      value = String(v);
      rawValue = String(v);
      copyable = true;
    } else if (k === 'delta' || k === 'balance_after') {
      mono = true;
      value = `${(Number(v) / 100).toFixed(2)} 元`;
    } else if (k === 'period_days') {
      value = Number(v) > 0 ? `每 ${v} 天（滚动周期）` : '终身累计（不重置）';
    } else if (k === 'list') {
      value = v === 'white' ? '白名单' : v === 'black' ? '黑名单' : String(v);
    } else if (typeof v === 'boolean') {
      value = v ? '是' : '否';
    } else if (typeof v === 'object') {
      mono = true;
      value = JSON.stringify(v, null, 2);
      rawValue = value;
      copyable = true;
    } else {
      value = String(v);
    }

    out.push({ key: k, label, value, rawValue, mono, copyable, tone });
  }
  return out;
}

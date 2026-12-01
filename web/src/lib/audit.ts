/**
 * 审计事件中文化字典、语义色与可读目标摘要格式化。
 * 统一用于概览页「最近操作记录」、安全风控「近期风控拦截事件」与「审计日志」。
 */
import type { NaiveTagType } from '@/theme/yingqing';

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
  func_limit: '云函数限流',
  func_error: '云函数异常',

  // 卡密与卡种管理
  cards_generate: '批量制卡',
  cards_import: '导入卡密',
  cards_batch_ban: '批量封禁',
  cards_batch_unban: '批量解封',
  cards_batch_freeze: '批量冻结',
  cards_batch_unfreeze: '批量解冻',
  cards_batch_extend: '批量续期',
  cards_batch_unbind: '批量解绑',
  cards_batch_kick: '批量踢下线',
  cards_batch_delete: '批量删除',
  cards_batch_points: '批量改点',
  cards_batch_note: '批量备注',
  card_type_create: '创建卡种',
  card_type_update: '更新卡种',
  card_type_delete: '删除卡种',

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
  admin_change_password: '修改密码',
  admin_create: '新增管理员',
  admin_update: '修改管理员',
  admin_delete: '删除管理员',
  settings_update: '更新设置',
  db_backup_download: '导出备份',
  system_install: '系统初始化',
};

export function auditActionLabel(action: string): string {
  if (ACTION_LABELS[action]) return ACTION_LABELS[action];
  if (action.startsWith('cards_batch_')) return '批量改卡';
  return action;
}

export function auditActionTagType(action: string): NaiveTagType {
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
  if (action.includes('freeze') || action.includes('unbind') || action.includes('reset')) {
    return 'warning';
  }
  if (
    action.includes('login') ||
    action.includes('activate') ||
    action.includes('publish') ||
    action.includes('promote') ||
    action.includes('unban') ||
    action.includes('unfreeze')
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

function parseDetail(raw: unknown): Record<string, any> | null {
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
  const d = parseDetail(row.detail);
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

/**
 * 为安全风控 / 审计日志的「详情」列生成简洁可读摘要（避免直接裸露大段 JSON）。
 */
export function auditDetailSummary(raw: unknown): string {
  if (!raw) return '—';
  const d = parseDetail(raw);
  if (!d) return String(raw);
  const parts: string[] = [];
  if (d.reason) parts.push(`原因: ${d.reason}`);
  if (d.code !== undefined) parts.push(`状态码: ${d.code}`);
  if (d.count !== undefined) parts.push(`数量: ${d.count}`);
  if (d.imported !== undefined) parts.push(`导入: ${d.imported}`);
  if (d.title) parts.push(`标题: ${d.title}`);
  if (d.name) parts.push(`名称: ${d.name}`);
  if (d.version) parts.push(`版本: v${d.version}`);
  if (d.hwid) parts.push(`设备: ${String(d.hwid).slice(0, 16)}`);
  if (d.username) parts.push(`账号: ${d.username}`);
  if (d.value) parts.push(`目标: ${d.value}`);
  if (d.key) parts.push(`键: ${d.key}`);
  if (d.delta !== undefined) parts.push(`变动: ${(Number(d.delta) / 100).toFixed(2)} 元`);
  if (parts.length > 0) return parts.join(' · ');
  return typeof raw === 'string' ? raw : JSON.stringify(raw);
}

/** 数据库表行类型（MixrAuth） */

export type AdminRole = 'super_admin' | 'admin' | 'viewer';
export type AppStatus = 'enabled' | 'disabled' | 'maintenance';
export type IntegrityMode = 'off' | 'log' | 'enforce';
export type CardDbStatus = 'unused' | 'active' | 'banned';
export type AgentStatus = 'enabled' | 'frozen' | 'deleted';
export type NoticeType = 'info' | 'warning' | 'popup';

export interface AdminRow {
  id: number;
  username: string;
  pass_hash: string;
  role: AdminRole;
  last_login_at: number | null;
  pass_changed_at: number | null;
  created_at: number;
}

export interface AppRow {
  id: number;
  app_id: string;
  name: string;
  status: AppStatus;
  maintenance_msg: string;
  /** 按应用独立的 ECDSA P-256 密钥对（Base64 65 字节非压缩公钥 + PKCS8 PEM 私钥） */
  sign_pub: string;
  sign_priv: string;
  sign_pub_next: string | null;
  sign_priv_next: string | null;
  latest_version: string;
  min_version: string;
  force_update: number;
  update_url: string;
  update_notes: string;
  update_md5: string;
  heartbeat_interval: number;
  allow_multi_login: number;
  max_unbinds: number;
  unbind_deduct_hours: number;
  trial_enabled: number;
  trial_seconds: number;
  frozen_at: number | null;
  vars_version: number;
  integrity_mode: IntegrityMode;
  created_at: number;
}

export interface AppVersionRow {
  id: number;
  app_id: string;
  version: string;
  min_version: string;
  force_update: number;
  update_url: string;
  update_notes: string;
  update_md5: string;
  created_by: string;
  created_at: number;
}

export interface AppHashRow {
  id: number;
  app_id: string;
  sha256: string;
  version: string;
  note: string;
  created_at: number;
}

export interface CardTypeRow {
  id: number;
  app_id: string;
  name: string;
  duration_seconds: number | null;
  price: number;
  agent_allowed: number;
  enabled: number;
  sort: number;
  max_devices: number;
  prefix: string;
  free_unbinds: number;
  free_unbind_period_days: number;
  hwid_use_limit: number;
  hwid_use_period_days: number;
  points: number;
  created_at: number;
}

export interface CardRow {
  id: number;
  app_id: string;
  card_key: string;
  card_type: string;
  card_type_id: number | null;
  duration_seconds: number | null;
  status: CardDbStatus;
  activated_at: number | null;
  expire_at: number | null;
  unbind_count: number;
  extra_unbinds: number;
  period_idx: number | null;
  period_free_used: number;
  note: string;
  batch_id: string;
  last_login_at: number | null;
  last_ip: string | null;
  login_count: number;
  owner_agent_id: number | null;
  cost: number;
  max_devices: number;
  frozen_by: string | null;
  frozen_at: number | null;
  frozen_remaining_ms: number | null;
  frozen_op: string | null;
  ban_until: number | null;
  banned_by: string | null;
  ban_reason: string | null;
  ban_freeze: number;
  points: number | null;
  points_total: number | null;
  created_at: number;
}

export interface CardDeviceRow {
  id: number;
  card_id: number;
  hwid: string;
  bound_at: number;
  last_login_at: number | null;
  last_ip: string | null;
  login_count: number;
}

export interface CardDataRow {
  card_id: number;
  key: string;
  value: string;
  locked: number;
  updated_at: number;
}

export interface TrialRow {
  id: number;
  app_id: string;
  hwid: string;
  created_at: number;
  expire_at: number;
  last_login_at: number | null;
  last_ip: string | null;
  login_count: number;
}

export interface SessionRow {
  token_hash: string;
  app_id: string;
  card_key: string | null;
  hwid: string;
  version: string;
  is_trial: number;
  ip: string;
  kicked_code: number | null;
  created_at: number;
  last_seen_at: number;
  expires_at: number;
}

export interface VariableRow {
  id: number;
  app_id: string;
  key: string;
  value: string;
  start_at: number | null;
  trial_visible: number;
  remark: string;
}

export interface CloudFunctionRow {
  id: number;
  app_id: string;
  name: string;
  code: string;
  enabled: number;
  timeout_ms: number;
  daily_limit: number;
  cost: number;
  remark: string;
  call_count: number;
  last_called_at: number | null;
  last_error: string | null;
  created_at: number;
  updated_at: number;
}

export interface ResourceRow {
  id: number;
  app_id: string;
  name: string;
  filename: string;
  size: number;
  md5: string;
  content_type: string;
  enabled: number;
  trial_visible: number;
  remark: string;
  blob_sha256: string;
  created_at: number;
  updated_at: number;
}

export interface AnnouncementRow {
  id: number;
  app_id: string;
  title: string;
  content: string;
  type: NoticeType;
  enabled: number;
  sort: number;
  start_at: number | null;
  end_at: number | null;
  created_at: number;
}

export interface BlacklistRow {
  id: number;
  app_id: string | null;
  list: 'black' | 'white';
  type: 'ip' | 'hwid';
  value: string;
  note: string;
  expire_at: number | null;
  created_at: number;
}

export interface AgentRow {
  id: number;
  username: string;
  pass_hash: string;
  nickname: string;
  status: AgentStatus;
  parent_id: number | null;
  path: string;
  level: number;
  balance: number;
  max_sub_agents: number;
  expire_at: number | null;
  note: string;
  caps: string;
  frozen_op: string | null;
  last_login_at: number | null;
  last_ip: string | null;
  pass_changed_at: number | null;
  created_at: number;
}

export interface AgentBalanceLogRow {
  id: number;
  agent_id: number;
  delta: number;
  balance_after: number;
  reason: string;
  note: string;
  operator_type: string;
  operator_id: number | null;
  operator_name: string;
  created_at: number;
}

export interface AgentNoticeRow {
  id: number;
  title: string;
  content: string;
  type: NoticeType;
  enabled: number;
  sort: number;
  start_at: number | null;
  end_at: number | null;
  created_at: number;
}

export interface LogRow {
  id: number;
  app_id: string | null;
  card_key: string | null;
  action: string;
  ip: string | null;
  detail: string | null;
  operator_type: string;
  operator_id: number | null;
  operator_name: string;
  target_agent_id: number | null;
  resolution: string;
  resolution_action: string;
  resolution_by: string;
  resolution_at: number | null;
  created_at: number;
}

export interface Operator {
  type: 'admin' | 'agent' | 'client' | 'system';
  id?: number | null;
  name?: string;
}

export const ALL_AGENT_CAPS = ['ban', 'unbind', 'freeze', 'sub_agent', 'delete_unused', 'online'] as const;
export type AgentCap = (typeof ALL_AGENT_CAPS)[number];

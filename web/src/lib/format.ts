/**
 * 常用格式化与剪贴板工具。
 */
import { notify } from '@/ui/toast';

export function fmtTime(ts: number | null | undefined): string {
  if (!ts) return '—';
  const d = new Date(ts);
  const p = (n: number) => String(n).padStart(2, '0');
  return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())} ${p(d.getHours())}:${p(d.getMinutes())}`;
}

export function fmtDuration(sec: number | null | undefined): string {
  if (sec === null || sec === undefined) return '永久';
  if (sec <= 0) return '已到期';
  const d = Math.floor(sec / 86400);
  const h = Math.floor((sec % 86400) / 3600);
  const m = Math.floor((sec % 3600) / 60);
  if (d > 0) return h > 0 ? `${d}天 ${h}小时` : `${d}天`;
  if (h > 0) return m > 0 ? `${h}小时 ${m}分` : `${h}小时`;
  if (m > 0) return `${m}分钟`;
  return `${sec}秒`;
}

export function fmtYuan(fen: number | null | undefined): string {
  const val = fen ?? 0;
  return `${val < 0 ? '-' : ''}¥${(Math.abs(val) / 100).toFixed(2)}`;
}

export function fmtBytes(bytes: number): string {
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
  return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
}

export async function copyText(text: string, label = '已复制到剪贴板'): Promise<void> {
  try {
    await navigator.clipboard.writeText(text);
    notify.success(label);
  } catch {
    const ta = document.createElement('textarea');
    ta.value = text;
    ta.style.position = 'fixed';
    ta.style.opacity = '0';
    document.body.appendChild(ta);
    ta.select();
    document.execCommand('copy');
    ta.remove();
    notify.success(label);
  }
}

export function buildCppSnippet(serverUrl: string, appId: string, signPub: string, cardKey = 'DEMO-XXXX-XXXX-XXXX-XXXX'): string {
  const url = serverUrl || window.location.origin;
  return [
    `static const char* kServerUrl = "${url}";`,
    `static const char* kAppId     = "${appId}";`,
    `static const char* kSignPub   = "${signPub}";`,
    `static const char* kCardKey   = "${cardKey}";`,
    `static const char* kMyHwid    = "DEV-PC-0001"; /* 请替换为你自己采集的机器码 */`,
  ].join('\n');
}

export const CARD_STATUS_META: Record<string, { label: string; tone: 'emerald' | 'zinc' | 'amber' | 'rose' | 'blue' }> = {
  unused: { label: '未使用', tone: 'zinc' },
  active: { label: '使用中', tone: 'emerald' },
  expired: { label: '已到期', tone: 'amber' },
  frozen: { label: '已冻结', tone: 'blue' },
  banned: { label: '已封禁', tone: 'rose' },
};

export const AGENT_CAP_LABELS: Record<string, string> = {
  ban: '封禁/解封卡密',
  unbind: '解绑设备',
  freeze: '冻结/解冻卡密',
  sub_agent: '发展下级代理',
  delete_unused: '删除未用卡密',
  online: '查看在线与踢下线',
};

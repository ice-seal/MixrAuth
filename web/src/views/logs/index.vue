<script setup lang="ts">
import type { DataTableColumns } from 'naive-ui';
import { NButton, NTag } from 'naive-ui';
import { Download, RotateCcw, Search, Trash2 } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtTime } from '@/lib/format';
import {
  AUDIT_ACTION_OPTIONS,
  CLIENT_ACTION_OPTIONS,
  RISK_ACTION_OPTIONS,
  auditActionLabel,
  auditActionTagType,
  auditDetailSummary,
  auditTargetSummary,
  extractDetailHwid,
  isRiskDisposed,
  resolutionMeta,
} from '@/lib/audit';
import { useAppStore, useAuthStore } from '@/store';
import { notify } from '@/ui/toast';
import AuditDetailDrawer, { type AuditLogItem } from '@/components/AuditDetailDrawer.vue';

type LogTab = 'audit' | 'client' | 'risk';
type TimePreset = 'all' | '24h' | '7d' | '30d' | 'custom';
type CleanupPreset = '30d' | '7d' | '90d' | 'resolved_risk' | 'all';

const route = useRoute();
const router = useRouter();
const appStore = useAppStore();
const authStore = useAuthStore();
const canWriteSecurity = computed(() => authStore.hasPerm('security:write'));

function normalizeTab(raw: unknown): LogTab {
  if (raw === 'client' || raw === 'risk' || raw === 'audit') return raw;
  return 'audit';
}

const activeTab = ref<LogTab>(normalizeTab(route.query.tab));
const loading = ref(false);
const rows = ref<AuditLogItem[]>([]);

function toggleMobileCheck(id: number, checked: boolean) {
  const next = new Set(checkedIds.value);
  if (checked) next.add(id);
  else next.delete(id);
  checkedIds.value = Array.from(next);
}
const total = ref(0);
const page = ref(1);
const pageSize = 25;
const counts = reactive({
  audit: 0,
  client: 0,
  risk: 0,
  risk_open: 0,
});

// 筛选条件
const appFilter = ref<string>('all');
const actorFilter = ref<string>('all');
const actionFilter = ref<string>('all');
const statusFilter = ref<string>('all');
const timePreset = ref<TimePreset>('all');
const customRange = ref<[number, number] | null>(null);
const keyword = ref('');
const checkedIds = ref<number[]>([]);
const deletingSelected = ref(false);

// 详情抽屉
const detailRow = ref<AuditLogItem | null>(null);
const detailOpen = computed({
  get: () => Boolean(detailRow.value),
  set: (v: boolean) => {
    if (!v) detailRow.value = null;
  },
});

// 清理日志弹窗
const cleanupModalOpen = ref(false);
const cleanupLoading = ref(false);
const cleanupPreviewLoading = ref(false);
const cleanupPreviewCount = ref<number | null>(null);
const cleanupForm = reactive({
  category: 'audit' as 'all' | LogTab,
  preset: '30d' as CleanupPreset,
  appId: 'all',
  action: 'all',
  useCurrentQuery: false,
});

const appNameMap = computed(() => {
  const m = new Map<string, string>();
  for (const a of appStore.apps) m.set(a.app_id, a.name || a.app_id);
  return m;
});

function appDisplayName(appId: string | null | undefined): string {
  if (!appId) return '平台级';
  return appNameMap.value.get(appId) || appId;
}

const appFilterOptions = computed(() => {
  const base: Array<{ label: string; value: string }> = [
    { label: activeTab.value === 'audit' ? '全部范围（含平台级）' : '全部应用', value: 'all' },
  ];
  if (activeTab.value === 'audit') {
    base.push({ label: '仅平台级（设置/管理员/代理）', value: '__platform__' });
  }
  for (const a of appStore.apps) {
    base.push({ label: `${a.name} (${a.app_id})`, value: a.app_id });
  }
  return base;
});

const cleanupAppOptions = computed(() => [
  { label: '全部范围（含平台级）', value: 'all' },
  { label: '仅平台级（设置/管理员/代理）', value: '__platform__' },
  ...appStore.apps.map((a) => ({ label: `${a.name} (${a.app_id})`, value: a.app_id })),
]);

const currentActionOptions = computed(() => {
  if (activeTab.value === 'client') return CLIENT_ACTION_OPTIONS;
  if (activeTab.value === 'risk') return RISK_ACTION_OPTIONS;
  return AUDIT_ACTION_OPTIONS;
});

const cleanupActionOptions = computed(() => {
  if (cleanupForm.category === 'client') return CLIENT_ACTION_OPTIONS;
  if (cleanupForm.category === 'risk') return RISK_ACTION_OPTIONS;
  if (cleanupForm.category === 'audit') return AUDIT_ACTION_OPTIONS;
  return [
    { label: '全部事件', value: 'all' },
    ...RISK_ACTION_OPTIONS.slice(1),
    ...CLIENT_ACTION_OPTIONS.slice(1),
    ...AUDIT_ACTION_OPTIONS.slice(1),
  ];
});

const searchPlaceholder = computed(() => {
  if (activeTab.value === 'client') return '搜卡密 / 设备码 / IP / 详情';
  if (activeTab.value === 'risk') return '搜卡密 / 设备码 / 指纹 / IP';
  return '搜操作人 / 卡密 / IP / 变更明细';
});

const hasFilters = computed(
  () =>
    appFilter.value !== 'all' ||
    actorFilter.value !== 'all' ||
    actionFilter.value !== 'all' ||
    statusFilter.value !== 'all' ||
    timePreset.value !== 'all' ||
    Boolean(keyword.value.trim()),
);

function resolveTimeRange(): { startAt?: number; endAt?: number } {
  const now = Date.now();
  if (timePreset.value === '24h') return { startAt: now - 86400_000 };
  if (timePreset.value === '7d') return { startAt: now - 7 * 86400_000 };
  if (timePreset.value === '30d') return { startAt: now - 30 * 86400_000 };
  if (timePreset.value === 'custom' && customRange.value) {
    return { startAt: customRange.value[0], endAt: customRange.value[1] + 86400_000 - 1 };
  }
  return {};
}

function buildQueryParams(includePaging: boolean): URLSearchParams {
  const qs = new URLSearchParams();
  qs.set('category', activeTab.value);
  if (includePaging) {
    qs.set('page', String(page.value));
    qs.set('pageSize', String(pageSize));
  }
  if (appFilter.value !== 'all') qs.set('app_id', appFilter.value);
  if (activeTab.value === 'audit' && actorFilter.value !== 'all') qs.set('operator_type', actorFilter.value);
  if (actionFilter.value !== 'all') qs.set('action', actionFilter.value);
  if (activeTab.value === 'risk' && statusFilter.value !== 'all') qs.set('status', statusFilter.value);
  const { startAt, endAt } = resolveTimeRange();
  if (startAt) qs.set('start_at', String(startAt));
  if (endAt) qs.set('end_at', String(endAt));
  if (keyword.value.trim()) qs.set('q', keyword.value.trim());
  return qs;
}

async function loadLogs() {
  loading.value = true;
  try {
    const qs = buildQueryParams(true);
    const res = await consoleApi.get<{
      total: number;
      items: AuditLogItem[];
      counts?: { audit: number; client: number; risk: number; risk_open: number };
    }>(`/logs?${qs}`);
    rows.value = res.items;
    total.value = res.total;
    checkedIds.value = [];
    if (res.counts) {
      counts.audit = res.counts.audit;
      counts.client = res.counts.client;
      counts.risk = res.counts.risk;
      counts.risk_open = res.counts.risk_open;
    }
    if (detailRow.value) {
      const refreshed = res.items.find((it) => it.id === detailRow.value?.id);
      if (refreshed) detailRow.value = refreshed;
    }
  } catch (e: any) {
    notify.error(e.message || '加载日志失败');
  } finally {
    loading.value = false;
  }
}

function resetFilters() {
  appFilter.value = 'all';
  actorFilter.value = 'all';
  actionFilter.value = 'all';
  statusFilter.value = 'all';
  timePreset.value = 'all';
  customRange.value = null;
  keyword.value = '';
  page.value = 1;
  checkedIds.value = [];
  void loadLogs();
}

function handleTabChange(next: LogTab) {
  activeTab.value = next;
  if (next !== 'audit' && appFilter.value === '__platform__') appFilter.value = 'all';
  actorFilter.value = 'all';
  actionFilter.value = 'all';
  statusFilter.value = 'all';
  page.value = 1;
  checkedIds.value = [];
  void router.replace({ query: { ...route.query, tab: next } });
  void loadLogs();
}

watch(
  () => route.query.tab,
  (val) => {
    const next = normalizeTab(val);
    if (next !== activeTab.value) {
      activeTab.value = next;
      actionFilter.value = 'all';
      statusFilter.value = 'all';
      actorFilter.value = 'all';
      page.value = 1;
      void loadLogs();
    }
  },
);

async function exportCsv() {
  const qs = buildQueryParams(false).toString();
  const fileMap: Record<LogTab, string> = {
    audit: 'audit-logs.csv',
    client: 'client-logs.csv',
    risk: 'risk-logs.csv',
  };
  try {
    await consoleApi.download('GET', `/logs/export${qs ? `?${qs}` : ''}`, fileMap[activeTab.value]);
  } catch (e: any) {
    notify.error(e.message || '导出日志失败');
  }
}

async function deleteSelected() {
  if (checkedIds.value.length === 0) return;
  deletingSelected.value = true;
  try {
    const res = await consoleApi.post<{ deleted: number }>('/logs/cleanup', { ids: checkedIds.value });
    notify.success(`已删除 ${res.deleted} 条选中日志`);
    checkedIds.value = [];
    if (rows.value.length <= res.deleted && page.value > 1) {
      page.value = Math.max(1, page.value - 1);
    }
    await loadLogs();
  } catch (e: any) {
    notify.error(e.message || '删除选中日志失败');
  } finally {
    deletingSelected.value = false;
  }
}

// 清理日志弹窗逻辑
const cleanupPresetOptions = computed<Array<{ label: string; value: CleanupPreset }>>(() => {
  const opts: Array<{ label: string; value: CleanupPreset }> = [
    { label: '清理 30 天前的历史记录（推荐）', value: '30d' },
    { label: '清理 7 天前的历史记录', value: '7d' },
    { label: '清理 90 天前的历史记录', value: '90d' },
  ];
  if (cleanupForm.category === 'risk' || cleanupForm.category === 'all') {
    opts.push({ label: '仅清理「已处置 / 已忽略」的风控记录', value: 'resolved_risk' });
  }
  opts.push({ label: '清空所选分类的全部记录', value: 'all' });
  return opts;
});

function buildCleanupPayload(dryRun: boolean) {
  const payload: Record<string, unknown> = { dry_run: dryRun };
  if (cleanupForm.preset === 'resolved_risk') {
    payload.category = 'risk';
    payload.resolved_only = true;
    payload.older_than_days = 0;
  } else {
    if (cleanupForm.category !== 'all') payload.category = cleanupForm.category;
    if (cleanupForm.action !== 'all') payload.action = cleanupForm.action;
    if (cleanupForm.preset === '7d') payload.older_than_days = 7;
    else if (cleanupForm.preset === '30d') payload.older_than_days = 30;
    else if (cleanupForm.preset === '90d') payload.older_than_days = 90;
    else payload.older_than_days = 0;
  }
  if (cleanupForm.appId !== 'all') payload.app_id = cleanupForm.appId;
  if (cleanupForm.useCurrentQuery && keyword.value.trim()) payload.q = keyword.value.trim();
  return payload;
}

let previewSeq = 0;
async function refreshCleanupPreview() {
  if (!cleanupModalOpen.value) return;
  const seq = ++previewSeq;
  cleanupPreviewLoading.value = true;
  try {
    const res = await consoleApi.post<{ matched: number }>('/logs/cleanup', buildCleanupPayload(true));
    if (seq === previewSeq) cleanupPreviewCount.value = Number(res.matched ?? 0);
  } catch {
    if (seq === previewSeq) cleanupPreviewCount.value = null;
  } finally {
    if (seq === previewSeq) cleanupPreviewLoading.value = false;
  }
}

function openCleanupModal() {
  cleanupForm.category = activeTab.value;
  cleanupForm.preset = activeTab.value === 'risk' ? 'resolved_risk' : '30d';
  cleanupForm.appId = appFilter.value;
  cleanupForm.action = actionFilter.value;
  cleanupForm.useCurrentQuery = Boolean(keyword.value.trim());
  cleanupPreviewCount.value = null;
  cleanupModalOpen.value = true;
  void refreshCleanupPreview();
}

watch(
  () => cleanupForm.category,
  (cat) => {
    cleanupForm.action = 'all';
    if (cat !== 'risk' && cat !== 'all' && cleanupForm.preset === 'resolved_risk') {
      cleanupForm.preset = '30d';
    }
  },
);

watch(
  () => [cleanupForm.category, cleanupForm.preset, cleanupForm.appId, cleanupForm.action, cleanupForm.useCurrentQuery],
  () => {
    if (cleanupModalOpen.value) void refreshCleanupPreview();
  },
);

async function executeCleanup() {
  cleanupLoading.value = true;
  try {
    const res = await consoleApi.post<{ deleted: number }>('/logs/cleanup', buildCleanupPayload(false));
    const n = Number(res.deleted ?? 0);
    notify.success(n > 0 ? `已清理 ${n} 条日志记录` : '没有符合条件的日志需要清理');
    cleanupModalOpen.value = false;
    page.value = 1;
    await loadLogs();
  } catch (e: any) {
    notify.error(e.message || '清理日志失败');
  } finally {
    cleanupLoading.value = false;
  }
}

// 公共列渲染辅助
function openDetail(row: AuditLogItem) {
  detailRow.value = row;
}

const clickableRowProps = (row: AuditLogItem) => ({
  style: 'cursor: pointer;',
  onClick: (e: MouseEvent) => {
    const target = e.target as HTMLElement | null;
    if (target?.closest('.n-checkbox, .n-data-table-td--selection, button, a')) return;
    openDetail(row);
  },
});

function renderActorCell(row: AuditLogItem) {
  const roleMap: Record<string, { label: string; type: 'info' | 'warning' | 'default' }> = {
    admin: { label: '管理', type: 'info' },
    agent: { label: '代理', type: 'warning' },
    system: { label: '系统', type: 'default' },
    client: { label: '终端', type: 'default' },
  };
  const meta = roleMap[row.operator_type || 'system'] ?? { label: '系统', type: 'default' as const };
  const name = row.operator_name || (row.operator_type === 'system' ? '系统自动' : '未登录访客');
  return h('div', { class: 'flex-row', style: 'gap: 6px; min-width: 0;' }, [
    h(NTag, { size: 'tiny', bordered: false, type: meta.type }, () => meta.label),
    h('span', { class: 'truncate', style: 'font-weight: 500; font-size: 12.5px;' }, name),
  ]);
}

function renderResolutionCell(row: AuditLogItem) {
  const info = resolutionMeta(row);
  if (info.kind === 'none') return h('span', { class: 'muted' }, '—');
  return h(
    'span',
    {
      class: 'flex-row',
      style: 'gap: 6px; white-space: nowrap; font-size: 12px;',
      title: info.fullLabel,
    },
    [
      h('span', {
        style: `width: 6px; height: 6px; border-radius: 50%; flex-shrink: 0; background: ${info.dotColor};`,
      }),
      h('span', { class: info.textClass, style: 'font-weight: 500;' }, info.label),
    ],
  );
}

const selectionCol = computed(() =>
  canWriteSecurity.value ? [{ type: 'selection' as const, width: 42 }] : [],
);

// Tab 1: 操作审计专属列（无多余处置状态列，操作人与操作对象清晰分离）
const auditColumns = computed<DataTableColumns<AuditLogItem>>(() => [
  ...selectionCol.value,
  {
    title: '时间',
    key: 'created_at',
    width: 152,
    render: (r) => h('span', { class: 'mono muted', style: 'font-size:12px;white-space:nowrap;' }, fmtTime(r.created_at)),
  },
  {
    title: '操作人',
    key: 'operator_name',
    width: 146,
    render: (r) => renderActorCell(r),
  },
  {
    title: '操作事件',
    key: 'action',
    width: 118,
    render: (r) =>
      h(
        NTag,
        { size: 'small', bordered: false, type: auditActionTagType(r.action), title: r.action },
        () => auditActionLabel(r.action),
      ),
  },
  {
    title: '作用域',
    key: 'app_id',
    width: 118,
    ellipsis: { tooltip: true },
    render: (r) =>
      h(
        'span',
        { class: r.app_id ? 'text-secondary' : 'muted', style: 'font-size:12px;' },
        appDisplayName(r.app_id),
      ),
  },
  {
    title: '操作对象',
    key: 'target',
    minWidth: 144,
    ellipsis: { tooltip: true },
    render: (r) =>
      h('span', { class: r.card_key ? 'mono' : '', style: 'font-size:12.5px;' }, auditTargetSummary(r)),
  },
  {
    title: '来源 IP',
    key: 'ip',
    width: 132,
    render: (r) => h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, r.ip || '—'),
  },
  {
    title: '变更明细',
    key: 'detail',
    minWidth: 200,
    ellipsis: { tooltip: true },
    render: (r) =>
      h('span', { class: 'text-secondary', style: 'font-size:12px;' }, auditDetailSummary(r.detail, r.action)),
  },
  {
    title: '操作',
    key: 'inspect',
    width: 64,
    align: 'right',
    fixed: 'right',
    render: (r) =>
      h(
        NButton,
        {
          text: true,
          size: 'small',
          type: 'primary',
          onClick: (e: MouseEvent) => {
            e.stopPropagation();
            openDetail(r);
          },
        },
        () => '详情',
      ),
  },
]);

// Tab 2: 客户端流水专属列（拆出独立卡密与设备码列）
const clientColumns = computed<DataTableColumns<AuditLogItem>>(() => [
  ...selectionCol.value,
  {
    title: '时间',
    key: 'created_at',
    width: 152,
    render: (r) => h('span', { class: 'mono muted', style: 'font-size:12px;white-space:nowrap;' }, fmtTime(r.created_at)),
  },
  {
    title: '所属应用',
    key: 'app_id',
    width: 120,
    ellipsis: { tooltip: true },
    render: (r) => h('span', { class: 'text-secondary', style: 'font-size:12px;' }, appDisplayName(r.app_id)),
  },
  {
    title: '业务事件',
    key: 'action',
    width: 108,
    render: (r) =>
      h(
        NTag,
        { size: 'small', bordered: false, type: auditActionTagType(r.action), title: r.action },
        () => auditActionLabel(r.action),
      ),
  },
  {
    title: '关联卡密',
    key: 'card_key',
    width: 168,
    ellipsis: { tooltip: true },
    render: (r) => h('span', { class: 'mono', style: 'font-size:12px;' }, r.card_key || '—'),
  },
  {
    title: '设备码 (HWID)',
    key: 'hwid',
    width: 184,
    ellipsis: { tooltip: true },
    render: (r) => {
      const hwid = extractDetailHwid(r.detail);
      return h('span', { class: hwid ? 'mono text-secondary' : 'muted', style: 'font-size:12px;' }, hwid || '—');
    },
  },
  {
    title: '来源 IP',
    key: 'ip',
    width: 132,
    render: (r) => h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, r.ip || '—'),
  },
  {
    title: '详情',
    key: 'detail',
    minWidth: 190,
    ellipsis: { tooltip: true },
    render: (r) =>
      h('span', { class: 'text-secondary', style: 'font-size:12px;' }, auditDetailSummary(r.detail, r.action)),
  },
  {
    title: '操作',
    key: 'inspect',
    width: 64,
    align: 'right',
    fixed: 'right',
    render: (r) =>
      h(
        NButton,
        {
          text: true,
          size: 'small',
          type: 'primary',
          onClick: (e: MouseEvent) => {
            e.stopPropagation();
            openDetail(r);
          },
        },
        () => '详情',
      ),
  },
]);

// Tab 3: 全站风控记录专属列（每一行都有明确的处置状态与快捷处置入口）
const riskColumns = computed<DataTableColumns<AuditLogItem>>(() => [
  ...selectionCol.value,
  {
    title: '时间',
    key: 'created_at',
    width: 152,
    render: (r) => h('span', { class: 'mono muted', style: 'font-size:12px;white-space:nowrap;' }, fmtTime(r.created_at)),
  },
  {
    title: '所属应用',
    key: 'app_id',
    width: 118,
    ellipsis: { tooltip: true },
    render: (r) => h('span', { class: 'text-secondary', style: 'font-size:12px;' }, appDisplayName(r.app_id)),
  },
  {
    title: '风控类型',
    key: 'action',
    width: 114,
    render: (r) =>
      h(
        NTag,
        { size: 'small', bordered: false, type: isRiskDisposed(r) ? 'default' : 'error', title: r.action },
        () => auditActionLabel(r.action),
      ),
  },
  {
    title: '处置状态',
    key: 'resolution',
    width: 98,
    render: (r) => renderResolutionCell(r),
  },
  {
    title: '关联卡密',
    key: 'card_key',
    width: 162,
    ellipsis: { tooltip: true },
    render: (r) => h('span', { class: 'mono', style: 'font-size:12px;' }, r.card_key || '—'),
  },
  {
    title: '来源 IP',
    key: 'ip',
    width: 132,
    render: (r) => h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, r.ip || '—'),
  },
  {
    title: '触发详情',
    key: 'detail',
    minWidth: 210,
    ellipsis: { tooltip: true },
    render: (r) =>
      h('span', { class: 'text-secondary', style: 'font-size:12px;' }, auditDetailSummary(r.detail, r.action)),
  },
  {
    title: '操作',
    key: 'inspect',
    width: 68,
    align: 'right',
    fixed: 'right',
    render: (r) =>
      h(
        NButton,
        {
          text: true,
          size: 'small',
          type: isRiskDisposed(r) ? 'default' : 'primary',
          onClick: (e: MouseEvent) => {
            e.stopPropagation();
            openDetail(r);
          },
        },
        () => (isRiskDisposed(r) ? '详情' : '处置'),
      ),
  },
]);

const activeColumns = computed(() => {
  if (activeTab.value === 'client') return clientColumns.value;
  if (activeTab.value === 'risk') return riskColumns.value;
  return auditColumns.value;
});

onMounted(async () => {
  if (appStore.apps.length === 0) {
    try {
      await appStore.loadApps();
    } catch {
      /* ignore */
    }
  }
  await loadLogs();
});
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">日志中心</h1>
        <p class="page-head-sub">分栏查看后台操作审计、终端卡密业务流水与全站风控事件，支持精准检索、导出与周期清理</p>
      </div>
      <div class="toolbar-group">
        <n-button v-if="canWriteSecurity" secondary type="error" @click="openCleanupModal">
          <template #icon><n-icon :size="14"><Trash2 /></n-icon></template>
          清理日志
        </n-button>
        <n-button secondary @click="exportCsv">
          <template #icon><n-icon :size="14"><Download /></n-icon></template>
          导出 CSV
        </n-button>
      </div>
    </div>

    <n-tabs :value="activeTab" type="line" style="flex-shrink: 0;" @update:value="(v: LogTab) => handleTabChange(v)">
      <n-tab name="audit">操作审计 ({{ counts.audit }})</n-tab>
      <n-tab name="client">客户端流水 ({{ counts.client }})</n-tab>
      <n-tab name="risk">
        风控记录 ({{ counts.risk_open > 0 ? `${counts.risk_open} 待处理 / ${counts.risk}` : counts.risk }})
      </n-tab>
    </n-tabs>

    <n-card bordered class="table-card-fill">
      <div class="table-toolbar" style="flex-wrap: wrap;">
        <n-select
          v-model:value="appFilter"
          size="small"
          :options="appFilterOptions"
          style="width: 196px;"
          @update:value="page = 1; loadLogs()"
        />

        <n-select
          v-if="activeTab === 'audit'"
          v-model:value="actorFilter"
          size="small"
          :options="[
            { label: '全部操作来源', value: 'all' },
            { label: '管理员', value: 'admin' },
            { label: '代理商', value: 'agent' },
            { label: '系统自动', value: 'system' },
          ]"
          style="width: 126px;"
          @update:value="page = 1; loadLogs()"
        />

        <n-select
          v-if="activeTab === 'risk'"
          v-model:value="statusFilter"
          size="small"
          :options="[
            { label: '全部处置状态', value: 'all' },
            { label: '待处理', value: 'open' },
            { label: '已处置', value: 'resolved' },
            { label: '已忽略', value: 'ignored' },
          ]"
          style="width: 126px;"
          @update:value="page = 1; loadLogs()"
        />

        <n-select
          v-model:value="actionFilter"
          size="small"
          filterable
          :options="currentActionOptions"
          style="width: 152px;"
          @update:value="page = 1; loadLogs()"
        />

        <n-select
          v-model:value="timePreset"
          size="small"
          :options="[
            { label: '全部时间', value: 'all' },
            { label: '近 24 小时', value: '24h' },
            { label: '近 7 天', value: '7d' },
            { label: '近 30 天', value: '30d' },
            { label: '自定义日期', value: 'custom' },
          ]"
          style="width: 118px;"
          @update:value="page = 1; if (timePreset !== 'custom') loadLogs()"
        />

        <n-date-picker
          v-if="timePreset === 'custom'"
          v-model:value="customRange"
          type="daterange"
          size="small"
          clearable
          style="width: 244px;"
          @update:value="page = 1; loadLogs()"
        />

        <n-input
          v-model:value="keyword"
          size="small"
          clearable
          :placeholder="searchPlaceholder"
          style="width: 214px;"
          @keyup.enter="page = 1; loadLogs()"
          @clear="page = 1; loadLogs()"
        >
          <template #prefix>
            <n-icon :size="13" class="muted"><Search /></n-icon>
          </template>
        </n-input>

        <n-button size="small" secondary @click="page = 1; loadLogs()">查询</n-button>
        <n-button v-if="hasFilters" size="small" quaternary @click="resetFilters">
          <template #icon><n-icon :size="13"><RotateCcw /></n-icon></template>
          重置
        </n-button>

        <n-popconfirm v-if="canWriteSecurity && checkedIds.length > 0" @positive-click="deleteSelected">
          <template #trigger>
            <n-button size="small" type="error" secondary :loading="deletingSelected" style="margin-left: auto;">
              <template #icon><n-icon :size="13"><Trash2 /></n-icon></template>
              删除已选 ({{ checkedIds.length }})
            </n-button>
          </template>
          确认永久删除已勾选的 {{ checkedIds.length }} 条日志记录？删除后无法恢复。
        </n-popconfirm>
      </div>

      <div v-if="appStore.isMobile" class="sf-mobile-list">
        <div v-if="loading && rows.length === 0" class="sf-mobile-empty">加载中...</div>
        <div v-else-if="rows.length === 0" class="sf-mobile-empty">暂无匹配的日志记录</div>
        <div
          v-for="r in rows"
          :key="r.id"
          class="sf-mobile-item is-tap"
          @click="openDetail(r)"
        >
          <div class="sf-mobile-top">
            <div class="flex-row" style="gap: 8px; min-width: 0;">
              <n-checkbox
                v-if="canWriteSecurity"
                :checked="checkedIds.includes(r.id)"
                @click.stop
                @update:checked="(v: boolean) => toggleMobileCheck(r.id, v)"
              />
              <n-tag
                size="small"
                :bordered="false"
                :type="isRiskDisposed(r) ? 'default' : auditActionTagType(r.action)"
              >
                {{ auditActionLabel(r.action) }}
              </n-tag>
              <span v-if="activeTab === 'risk'" class="flex-row" style="gap: 4px; font-size: 11.5px;">
                <span :style="{ width: '6px', height: '6px', borderRadius: '50%', background: resolutionMeta(r).dotColor }" />
                <span :class="resolutionMeta(r).textClass">{{ resolutionMeta(r).label }}</span>
              </span>
            </div>
            <span class="mono muted" style="font-size: 11.5px; flex-shrink: 0;">{{ fmtTime(r.created_at) }}</span>
          </div>
          <div class="sf-mobile-meta">
            <span style="font-weight: 500; color: var(--yq-ink);">{{ r.operator_name || '客户端' }}</span>
            <span class="mono truncate" style="max-width: 220px;">{{ auditTargetSummary(r) }}</span>
            <span v-if="r.ip" class="mono muted">{{ r.ip }}</span>
          </div>
          <div v-if="r.detail" class="muted truncate" style="font-size: 11.5px;">
            {{ auditDetailSummary(r.detail, r.action) }}
          </div>
        </div>
      </div>

      <n-data-table
        v-else
        :columns="activeColumns"
        :data="rows"
        :loading="loading"
        :row-key="(r: AuditLogItem) => r.id"
        :row-props="clickableRowProps"
        :checked-row-keys="checkedIds"
        :bordered="false"
        :scroll-x="1080"
        flex-height
        remote
        @update:checked-row-keys="(keys: Array<string | number>) => { checkedIds = keys.map(Number); }"
      />

      <div class="table-card-footer">
        <span class="muted" style="font-size: 12.5px;">
          共 {{ total }} 条记录（点击任意行查看完整明细{{ activeTab === 'risk' ? '或执行处置' : '' }}）
        </span>
        <n-pagination
          :page="page"
          :page-size="pageSize"
          :item-count="total"
          size="small"
          @update:page="(p: number) => { page = p; loadLogs(); }"
        />
      </div>
    </n-card>

    <!-- 清理日志弹窗 -->
    <n-modal v-model:show="cleanupModalOpen" preset="card" title="清理日志" style="width: 500px; max-width: 94vw;">
      <n-form label-placement="top" size="small">
        <div class="form-grid-2">
          <n-form-item label="日志分类">
            <n-select
              v-model:value="cleanupForm.category"
              :options="[
                { label: '操作审计（管理/代理/系统）', value: 'audit' },
                { label: '客户端流水（登录/解绑/扣点）', value: 'client' },
                { label: '风控记录（拦截/告警/上报）', value: 'risk' },
                { label: '全部分类', value: 'all' },
              ]"
            />
          </n-form-item>
          <n-form-item label="清理方式">
            <n-select v-model:value="cleanupForm.preset" :options="cleanupPresetOptions" />
          </n-form-item>
        </div>

        <div class="form-grid-2">
          <n-form-item label="作用范围">
            <n-select v-model:value="cleanupForm.appId" :options="cleanupAppOptions" />
          </n-form-item>
          <n-form-item label="事件类型">
            <n-select
              v-model:value="cleanupForm.action"
              filterable
              :disabled="cleanupForm.preset === 'resolved_risk'"
              :options="cleanupActionOptions"
            />
          </n-form-item>
        </div>

        <div v-if="keyword.trim()" class="soft-panel flex-between" style="margin-bottom: 12px;">
          <div>
            <div style="font-size: 13px; font-weight: 500;">同时套用当前搜索词</div>
            <div class="muted mono" style="font-size: 12px;">“{{ keyword.trim() }}”</div>
          </div>
          <n-switch v-model:value="cleanupForm.useCurrentQuery" />
        </div>

        <n-alert
          :type="cleanupForm.preset === 'all' ? 'error' : (cleanupPreviewCount ?? 0) > 0 ? 'warning' : 'info'"
          :show-icon="false"
        >
          <div v-if="cleanupPreviewLoading" style="font-size: 12.5px;">正在统计符合条件的日志条数…</div>
          <div v-else-if="cleanupPreviewCount === null" style="font-size: 12.5px;">清理后数据不可恢复，建议先导出 CSV 备份。</div>
          <div v-else-if="cleanupPreviewCount === 0" style="font-size: 12.5px;">当前条件下没有可清理的日志记录。</div>
          <div v-else style="font-size: 12.5px; line-height: 1.55;">
            预计永久清理 <strong class="mono">{{ cleanupPreviewCount }}</strong> 条日志记录（不可恢复，建议先导出 CSV 备份）。
          </div>
        </n-alert>
      </n-form>

      <template #footer>
        <div class="flex-between">
          <n-button size="small" secondary @click="exportCsv">
            <template #icon><n-icon :size="13"><Download /></n-icon></template>
            先导出 CSV
          </n-button>
          <div class="flex-row" style="gap: 8px;">
            <n-button secondary @click="cleanupModalOpen = false">取消</n-button>
            <n-button
              type="error"
              :loading="cleanupLoading"
              :disabled="cleanupPreviewLoading || cleanupPreviewCount === 0"
              @click="executeCleanup"
            >
              确认清理{{ cleanupPreviewCount && cleanupPreviewCount > 0 ? ` (${cleanupPreviewCount} 条)` : '' }}
            </n-button>
          </div>
        </div>
      </template>
    </n-modal>

    <!-- 统一事件详情与处置抽屉 -->
    <AuditDetailDrawer v-model:show="detailOpen" :row="detailRow" @updated="loadLogs" />
  </div>
</template>

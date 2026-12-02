<script setup lang="ts">
import type { DataTableColumns, FormInst, FormRules } from 'naive-ui'
import { NButton, NTag, NPopconfirm } from 'naive-ui'
import type { EChartsCoreOption } from 'echarts/core';
import { Plus, Download, Search, RotateCcw, ShieldAlert, Hash, Ban, Sparkles, Trash2, BookOpen } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtTime } from '@/lib/format';
import { auditActionLabel, auditActionTagType, auditDetailSummary, isRiskDisposed, resolutionMeta } from '@/lib/audit';
import { useAppStore, useAuthStore } from '@/store';
import { notify } from '@/ui/toast';
import EChartBox from '@/components/EChartBox.vue';
import CopyBtn from '@/components/CopyBtn.vue';
import AuditDetailDrawer, { type AuditLogItem } from '@/components/AuditDetailDrawer.vue';

const router = useRouter();
const store = useAppStore();
const authStore = useAuthStore();
const canWriteHashes = computed(() => authStore.hasPerm('apps:write'));
const canResetTrials = computed(() => authStore.hasPerm('cards:manage_advanced'));
const canWriteSecurity = computed(() => authStore.hasPerm('security:write'));
const tab = ref<'risk' | 'trials' | 'blacklist' | 'logs'>('risk');
const detailRow = ref<AuditLogItem | null>(null);
const detailOpen = computed({
  get: () => Boolean(detailRow.value),
  set: (v: boolean) => {
    if (!v) detailRow.value = null;
  },
});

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

// 程序指纹 + 风控事件
const hashes = ref<any[]>([]);
const hashGuideOpen = ref(false);
const hashForm = reactive({ sha256: '', version: '', note: '' });
const hashPsCmd = '(Get-FileHash .\\YourApp.exe -Algorithm SHA256).Hash.ToLower()';
const hashCppSnippet = [
  '/* SDK 调用 mixrauth_init(...) 时会自动计算并上报当前 EXE 的 SHA-256，无需额外参数 */',
  'MixrAppInfo info;',
  'MixrSession sess;',
  'if (mixrauth_init(kServerUrl, kAppId, kSignPub, "1.0.0", kMyHwid, &info) != MIXRAUTH_OK) return 1;',
  'int rc = mixrauth_login(kCardKey, &sess);',
  'if (rc == MIXRAUTH_INTEGRITY_FAILED) { /* 错误码 1027：未命中白名单 */',
  '  printf("程序指纹校验未通过: %s\\n", mixrauth_last_msg());',
  '  return 1;',
  '}',
].join('\n');
const risks = ref<any[]>([]);
const riskTotal = ref(0);
const riskOpenCount = ref(0);
const riskResolvedCount = ref(0);
const riskStatusFilter = ref<'all' | 'open' | 'resolved'>('all');
const riskDaily = ref<Array<{ date: string; count: number }>>([]);

// 试用
const trials = ref<any[]>([]);
const trialTotal = ref(0);
const trialPage = ref(1);
const trialQuery = ref('');

// 黑白名单
const bl = ref<any[]>([]);
const blTotal = ref(0);
const blPage = ref(1);
const blScope = ref<'app' | 'global' | 'all'>('app');
const blListFilter = ref<'all' | 'black' | 'white'>('all');
const blTypeFilter = ref<'all' | 'ip' | 'hwid'>('all');
const blQuery = ref('');
const blModalOpen = ref(false);
const blSaving = ref(false);
const blFormRef = ref<FormInst | null>(null);
const blForm = reactive({
  list: 'black' as 'black' | 'white',
  type: 'ip' as 'ip' | 'hwid',
  value: '',
  note: '',
  global: true,
  expire_at: null as number | null,
});
const blFormRules: FormRules = {
  value: [{ required: true, message: '请输入目标 IP 或设备码', trigger: ['blur', 'input'] }],
  expire_at: [
    {
      validator: (_rule, val: number | null) =>
        val === null || val > Date.now() ? true : new Error('过期时间必须晚于当前时间'),
      trigger: ['blur', 'change'],
    },
  ],
};

const hasBlFilters = computed(
  () => blScope.value !== 'app' || blListFilter.value !== 'all' || blTypeFilter.value !== 'all' || Boolean(blQuery.value.trim()),
);

function resetBlFilters() {
  blScope.value = 'app';
  blListFilter.value = 'all';
  blTypeFilter.value = 'all';
  blQuery.value = '';
  blPage.value = 1;
  loadBl();
}

function openBlModal() {
  blForm.list = 'black';
  blForm.type = 'ip';
  blForm.value = '';
  blForm.note = '';
  blForm.global = true;
  blForm.expire_at = null;
  blModalOpen.value = true;
  nextTick(() => blFormRef.value?.restoreValidation());
}

// 审计日志（默认「全站含平台事件」，解决平台级操作日志不可见问题）
const logs = ref<any[]>([]);
const logTotal = ref(0);
const logPage = ref(1);
const logScope = ref<'all' | 'platform' | 'app'>('all');
const logAction = ref<string>('all');
const logQuery = ref('');
const checkedLogIds = ref<number[]>([]);
const deletingSelectedLogs = ref(false);

// 清理审计日志弹窗状态
type CleanupPreset = '30d' | '7d' | '90d' | 'resolved_risk' | 'all';
const cleanupModalOpen = ref(false);
const cleanupLoading = ref(false);
const cleanupPreviewLoading = ref(false);
const cleanupPreviewCount = ref<number | null>(null);
const cleanupForm = reactive({
  preset: '30d' as CleanupPreset,
  scope: 'all' as 'all' | 'platform' | 'app',
  action: 'all',
  useCurrentQuery: false,
});

const cleanupPresetOptions: Array<{ label: string; value: CleanupPreset }> = [
  { label: '清理 30 天前的历史日志（推荐）', value: '30d' },
  { label: '清理 7 天前的历史日志', value: '7d' },
  { label: '清理 90 天前的历史日志', value: '90d' },
  { label: '仅清理「已处置 / 已忽略」的风控事件', value: 'resolved_risk' },
  { label: '清空所选范围的全部日志', value: 'all' },
];

const hasLogFilters = computed(
  () => logScope.value !== 'all' || logAction.value !== 'all' || Boolean(logQuery.value.trim()),
);

function resetLogFilters() {
  logScope.value = 'all';
  logAction.value = 'all';
  logQuery.value = '';
  logPage.value = 1;
  checkedLogIds.value = [];
  loadLogs();
}

const logActionOptions = [
  { label: '全部事件', value: 'all' },
  { label: '卡密登录', value: 'card_login' },
  { label: '登录失败', value: 'login_fail' },
  { label: '指纹校验失败', value: 'integrity_fail' },
  { label: '客户端告警', value: 'client_warn' },
  { label: '异常上报', value: 'client_report' },
  { label: '黑名单命中', value: 'blacklist_hit' },
  { label: '云函数限流', value: 'func_limit' },
  { label: '控制台登录', value: 'admin_login' },
  { label: '代理登录', value: 'agent_login' },
  { label: '控制台登录失败', value: 'console_login_fail' },
  { label: '批量改卡/封禁', value: 'cards_batch_ban' },
  { label: '系统设置修改', value: 'settings_update' },
  { label: '清理审计日志', value: 'logs_cleanup' },
  { label: '数据库热备', value: 'db_backup_download' },
];

async function loadRisk() {
  if (!store.activeAppId) {
    hashes.value = [];
    risks.value = [];
    riskTotal.value = 0;
    riskOpenCount.value = 0;
    riskResolvedCount.value = 0;
    riskDaily.value = [];
    return;
  }
  try {
    const statusParam = riskStatusFilter.value !== 'all' ? `&status=${riskStatusFilter.value}` : '';
    const [hList, r] = await Promise.all([
      consoleApi.get<any[]>(`/apps/${encodeURIComponent(store.activeAppId)}/hashes`),
      consoleApi.get<{
        total: number;
        open_count?: number;
        resolved_count?: number;
        items: any[];
        daily?: Array<{ date: string; count: number }>;
      }>(`/risk-events?app_id=${encodeURIComponent(store.activeAppId)}&pageSize=30${statusParam}`),
    ]);
    hashes.value = hList;
    risks.value = r.items;
    riskTotal.value = r.total;
    riskOpenCount.value = Number(r.open_count ?? r.total);
    riskResolvedCount.value = Number(r.resolved_count ?? 0);
    riskDaily.value = r.daily ?? [];
  } catch (e: any) {
    notify.error(e.message || '加载风控数据失败');
  }
}

async function refreshAfterSecurityChange() {
  await Promise.all([loadRisk(), loadLogs(), loadBl()]);
  if (detailRow.value) {
    const updated =
      risks.value.find((item) => item.id === detailRow.value?.id) ??
      logs.value.find((item) => item.id === detailRow.value?.id);
    if (updated) detailRow.value = updated;
  }
}

async function addHash() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  if (!hashForm.sha256.trim()) return notify.error('请粘贴 64 位 SHA-256 指纹');
  try {
    const res = await consoleApi.post<{ resolved_events?: number }>(
      `/apps/${encodeURIComponent(store.activeAppId)}/hashes`,
      hashForm,
    );
    const resolved = Number(res?.resolved_events ?? 0);
    notify.success(resolved > 0 ? `SHA-256 指纹已登记，并同步处置 ${resolved} 条历史拦截事件` : 'SHA-256 指纹已登记');
    Object.assign(hashForm, { sha256: '', version: '', note: '' });
    await refreshAfterSecurityChange();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delHash(id: number) {
  try {
    await consoleApi.del(`/hashes/${id}`);
    notify.success('指纹已移除');
    await refreshAfterSecurityChange();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function loadTrials() {
  if (!store.activeAppId) {
    trials.value = [];
    trialTotal.value = 0;
    return;
  }
  try {
    const qs = new URLSearchParams({ page: String(trialPage.value), pageSize: '20' });
    if (trialQuery.value.trim()) qs.set('q', trialQuery.value.trim());
    const r = await consoleApi.get<{ total: number; items: any[] }>(
      `/apps/${encodeURIComponent(store.activeAppId)}/trials?${qs}`,
    );
    trials.value = r.items;
    trialTotal.value = r.total;
  } catch (e: any) {
    notify.error(e.message || '加载试用记录失败');
  }
}

async function resetTrial(id: number) {
  try {
    await consoleApi.del(`/trials/${id}`);
    notify.success('已重置该设备试用资格');
    await loadTrials();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function loadBl() {
  try {
    const qs = new URLSearchParams({ page: String(blPage.value), pageSize: '20' });
    if (blScope.value === 'global') qs.set('app_id', '__global__');
    else if (blScope.value === 'app' && store.activeAppId) qs.set('app_id', store.activeAppId);
    if (blListFilter.value !== 'all') qs.set('list', blListFilter.value);
    if (blTypeFilter.value !== 'all') qs.set('type', blTypeFilter.value);
    if (blQuery.value.trim()) qs.set('q', blQuery.value.trim());
    const r = await consoleApi.get<{ total: number; items: any[] }>(`/blacklist?${qs}`);
    bl.value = r.items;
    blTotal.value = r.total;
  } catch (e: any) {
    notify.error(e.message || '加载黑白名单失败');
  }
}

async function addBl() {
  try {
    await blFormRef.value?.validate();
  } catch {
    return;
  }
  if (!blForm.global && !store.activeAppId) return notify.error('请先选择应用，或开启全局生效');
  blSaving.value = true;
  try {
    const res = await consoleApi.post<{ resolved_events?: number }>('/blacklist', {
      app_id: blForm.global ? null : store.activeAppId,
      list: blForm.list,
      type: blForm.type,
      value: blForm.value.trim(),
      note: blForm.note.trim(),
      expire_at: blForm.expire_at,
    });
    const n = Number(res?.resolved_events ?? 0);
    notify.success(n > 0 ? `名单规则已添加，并同步处置 ${n} 条关联风控事件` : '名单规则已添加');
    blModalOpen.value = false;
    blForm.value = '';
    blForm.note = '';
    blForm.expire_at = null;
    await Promise.all([loadBl(), loadRisk(), loadLogs()]);
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    blSaving.value = false;
  }
}

async function delBl(id: number) {
  try {
    await consoleApi.del(`/blacklist/${id}`);
    notify.success('规则已删除');
    await loadBl();
  } catch (e: any) {
    notify.error(e.message);
  }
}

function buildLogQueryParams(includePaging: boolean): URLSearchParams {
  const qs = new URLSearchParams();
  if (includePaging) {
    qs.set('page', String(logPage.value));
    qs.set('pageSize', '25');
  }
  if (logScope.value === 'platform') qs.set('app_id', '__platform__');
  else if (logScope.value === 'app' && store.activeAppId) qs.set('app_id', store.activeAppId);
  if (logAction.value !== 'all') qs.set('action', logAction.value);
  if (logQuery.value.trim()) qs.set('q', logQuery.value.trim());
  return qs;
}

async function loadLogs() {
  try {
    const qs = buildLogQueryParams(true);
    const r = await consoleApi.get<{ total: number; items: any[] }>(`/logs?${qs}`);
    logs.value = r.items;
    logTotal.value = r.total;
    checkedLogIds.value = [];
  } catch (e: any) {
    notify.error(e.message || '加载审计日志失败');
  }
}

function buildCleanupPayload(dryRun: boolean) {
  const payload: Record<string, unknown> = { dry_run: dryRun };
  if (cleanupForm.scope === 'platform') payload.app_id = '__platform__';
  else if (cleanupForm.scope === 'app' && store.activeAppId) payload.app_id = store.activeAppId;

  if (cleanupForm.preset === 'resolved_risk') {
    payload.resolved_only = true;
    payload.older_than_days = 0;
  } else {
    if (cleanupForm.action !== 'all') payload.action = cleanupForm.action;
    if (cleanupForm.preset === '7d') payload.older_than_days = 7;
    else if (cleanupForm.preset === '30d') payload.older_than_days = 30;
    else if (cleanupForm.preset === '90d') payload.older_than_days = 90;
    else payload.older_than_days = 0;
  }

  if (cleanupForm.useCurrentQuery && logQuery.value.trim()) {
    payload.q = logQuery.value.trim();
  }
  return payload;
}

let previewSeq = 0;
async function refreshCleanupPreview() {
  if (!cleanupModalOpen.value) return;
  if (cleanupForm.scope === 'app' && !store.activeAppId) {
    cleanupPreviewCount.value = 0;
    return;
  }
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
  cleanupForm.preset = '30d';
  cleanupForm.scope = logScope.value;
  cleanupForm.action = logAction.value;
  cleanupForm.useCurrentQuery = Boolean(logQuery.value.trim());
  cleanupPreviewCount.value = null;
  cleanupModalOpen.value = true;
  void refreshCleanupPreview();
}

watch(
  () => [cleanupForm.preset, cleanupForm.scope, cleanupForm.action, cleanupForm.useCurrentQuery],
  () => {
    if (cleanupModalOpen.value) void refreshCleanupPreview();
  },
);

async function executeCleanup() {
  if (cleanupForm.scope === 'app' && !store.activeAppId) {
    return notify.error('请先选择应用，或切换为全部日志');
  }
  cleanupLoading.value = true;
  try {
    const res = await consoleApi.post<{ deleted: number }>('/logs/cleanup', buildCleanupPayload(false));
    const n = Number(res.deleted ?? 0);
    notify.success(n > 0 ? `已清理 ${n} 条审计日志` : '没有符合条件的日志需要清理');
    cleanupModalOpen.value = false;
    logPage.value = 1;
    await Promise.all([loadLogs(), loadRisk()]);
  } catch (e: any) {
    notify.error(e.message || '清理日志失败');
  } finally {
    cleanupLoading.value = false;
  }
}

async function deleteSelectedLogs() {
  if (checkedLogIds.value.length === 0) return;
  deletingSelectedLogs.value = true;
  try {
    const res = await consoleApi.post<{ deleted: number }>('/logs/cleanup', { ids: checkedLogIds.value });
    notify.success(`已删除 ${res.deleted} 条选中日志`);
    checkedLogIds.value = [];
    if (logs.value.length <= res.deleted && logPage.value > 1) {
      logPage.value = Math.max(1, logPage.value - 1);
    }
    await Promise.all([loadLogs(), loadRisk()]);
  } catch (e: any) {
    notify.error(e.message || '删除选中日志失败');
  } finally {
    deletingSelectedLogs.value = false;
  }
}

async function exportLogs() {
  const qs = buildLogQueryParams(false).toString();
  try {
    await consoleApi.download('GET', `/logs/export${qs ? `?${qs}` : ''}`, 'logs.csv');
  } catch (e: any) {
    notify.error(e.message || '导出日志失败');
  }
}

async function loadAll() {
  await Promise.all([loadRisk(), loadTrials(), loadBl(), loadLogs()]);
}

watch(() => store.activeAppId, () => {
  trialPage.value = 1;
  blPage.value = 1;
  logPage.value = 1;
  void loadAll();
});
watch(tab, (next) => {
  if (next === 'risk') void loadRisk();
  else if (next === 'trials') void loadTrials();
  else if (next === 'blacklist') void loadBl();
  else if (next === 'logs') void loadLogs();
});
onMounted(loadAll);

// 7 日风控拦截柱状图（直读服务端全量日聚合，不受 30 条列表分页截断影响）
const riskBarOption = computed<EChartsCoreOption>(() => {
  const isDark = store.dark;
  const days = riskDaily.value.map((d) => d.date);
  const counts = riskDaily.value.map((d) => d.count);
  const maxVal = counts.length ? Math.max(...counts) : 0;
  const axisColor = isDark ? 'rgba(255,255,255,0.4)' : '#8795A1';
  const splitColor = isDark ? 'rgba(255,255,255,0.06)' : '#EDF2F4';
  return {
    tooltip: {
      trigger: 'axis',
      backgroundColor: isDark ? '#1E1E24' : '#FFFFFF',
      borderColor: isDark ? 'rgba(255,255,255,0.12)' : '#E5ECEF',
      borderWidth: 1,
      textStyle: { color: isDark ? 'rgba(255,255,255,0.9)' : '#1F2933', fontSize: 12 },
    },
    grid: { top: 14, left: 6, right: 8, bottom: 2, containLabel: true },
    xAxis: {
      type: 'category',
      data: days,
      axisLine: { lineStyle: { color: splitColor } },
      axisTick: { show: false },
      axisLabel: { color: axisColor, fontSize: 11, fontFamily: 'JetBrains Mono Variable, monospace' },
    },
    yAxis: {
      type: 'value',
      minInterval: 1,
      splitLine: { lineStyle: { color: splitColor, type: 'dashed' } },
      axisLabel: { color: axisColor, fontSize: 11, fontFamily: 'JetBrains Mono Variable, monospace' },
    },
    series: [
      {
        name: '拦截次数',
        type: 'bar',
        barWidth: 20,
        data: counts.map((v) => ({
          value: v,
          itemStyle: {
            borderRadius: [3, 3, 0, 0],
            color:
              v > 0 && v === maxVal
                ? isDark
                  ? '#E88080'
                  : '#D03050'
                : isDark
                  ? 'rgba(91,184,201,0.5)'
                  : 'rgba(43,122,140,0.45)',
          },
        })),
      },
    ],
  };
});

function renderResolutionCell(row: any) {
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

const riskColumns: DataTableColumns<any> = [
  {
    title: '事件类型',
    key: 'action',
    width: 108,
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
    width: 96,
    render: (r) => renderResolutionCell(r),
  },
  { title: '卡密', key: 'card_key', width: 140, ellipsis: { tooltip: true }, render: (r) => h('span', { class: 'mono', style: 'font-size:12px;' }, r.card_key || '—') },
  {
    title: '详情',
    key: 'detail',
    minWidth: 150,
    ellipsis: { tooltip: true },
    render: (r) => h('span', { class: 'text-secondary', style: 'font-size:12px;' }, auditDetailSummary(r.detail, r.action)),
  },
  { title: '时间', key: 'created_at', width: 140, render: (r) => h('span', { class: 'mono muted', style: 'font-size:11.5px;white-space:nowrap;' }, fmtTime(r.created_at)) },
  {
    title: '操作',
    key: 'inspect',
    width: 62,
    align: 'right',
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
];

const trialColumns = computed<DataTableColumns<any>>(() => [
  { title: '设备码 (HWID)', key: 'hwid', minWidth: 260, ellipsis: { tooltip: true }, render: (t) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, t.hwid) },
  { title: '到期时间', key: 'expire_at', minWidth: 164, render: (t) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, fmtTime(t.expire_at)) },
  { title: '最近 IP', key: 'last_ip', minWidth: 150, render: (t) => h('span', { class: 'mono text-secondary' }, t.last_ip || '—') },
  { title: '登录次数', key: 'login_count', minWidth: 100, render: (t) => h('span', { class: 'mono' }, String(t.login_count)) },
  {
    title: '操作',
    key: 'actions',
    width: 104,
    align: 'right',
    fixed: 'right',
    render: (t) =>
      canResetTrials.value
        ? h(
            NPopconfirm,
            { onPositiveClick: () => resetTrial(t.id) },
            {
              trigger: () => h(NButton, { text: true, size: 'small', type: 'primary' }, () => '重置资格'),
              default: () => '确认重置该设备的免费试用资格？',
            },
          )
        : h('span', { class: 'muted' }, '只读'),
  },
]);

const blColumns = computed<DataTableColumns<any>>(() => [
  {
    title: '名单',
    key: 'list',
    width: 90,
    render: (item) =>
      h(NTag, { size: 'small', bordered: false, type: item.list === 'white' ? 'success' : 'error' }, () => (item.list === 'white' ? '白名单' : '黑名单')),
  },
  {
    title: '维度',
    key: 'type',
    width: 84,
    render: (item) => h(NTag, { size: 'small', bordered: false, class: 'mono' }, () => item.type.toUpperCase()),
  },
  { title: '目标值', key: 'value', minWidth: 210, ellipsis: { tooltip: true }, render: (item) => h('span', { class: 'mono', style: 'font-weight:500;' }, item.value) },
  { title: '作用域', key: 'app_id', width: 120, render: (item) => h('span', { class: 'mono text-secondary' }, item.app_id || '全局') },
  {
    title: '有效期',
    key: 'expire_at',
    width: 156,
    render: (item) => h('span', { class: item.expire_at ? 'mono text-secondary' : 'muted', style: 'font-size:12px;' }, item.expire_at ? fmtTime(item.expire_at) : '永久生效'),
  },
  { title: '备注', key: 'note', minWidth: 160, ellipsis: { tooltip: true }, render: (item) => item.note || '—' },
  {
    title: '操作',
    key: 'actions',
    width: 80,
    align: 'right',
    fixed: 'right',
    render: (item) =>
      canWriteSecurity.value
        ? h(
            NPopconfirm,
            { onPositiveClick: () => delBl(item.id) },
            {
              trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '删除'),
              default: () => '确认删除此黑白名单规则？',
            },
          )
        : h('span', { class: 'muted' }, '只读'),
  },
]);

const logColumns = computed<DataTableColumns<any>>(() => [
  ...(canWriteSecurity.value ? [{ type: 'selection' as const, width: 42 }] : []),
  { title: '时间', key: 'created_at', width: 154, render: (l) => h('span', { class: 'mono muted', style: 'font-size:12px;white-space:nowrap;' }, fmtTime(l.created_at)) },
  {
    title: '事件',
    key: 'action',
    width: 116,
    render: (l) =>
      h(
        NTag,
        {
          size: 'small',
          bordered: false,
          type: isRiskDisposed(l) ? 'default' : auditActionTagType(l.action),
          title: l.action,
        },
        () => auditActionLabel(l.action),
      ),
  },
  {
    title: '处置状态',
    key: 'resolution',
    width: 96,
    render: (l) => renderResolutionCell(l),
  },
  { title: '关联主体', key: 'card_key', minWidth: 154, ellipsis: { tooltip: true }, render: (l) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, l.card_key || l.operator_name || (l.operator_type === 'client' ? '客户端' : l.operator_type)) },
  { title: '来源 IP', key: 'ip', width: 136, render: (l) => h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, l.ip || '—') },
  {
    title: '详情',
    key: 'detail',
    minWidth: 220,
    ellipsis: { tooltip: true },
    render: (l) => h('span', { class: 'text-secondary', style: 'font-size:12px;' }, auditDetailSummary(l.detail, l.action)),
  },
  {
    title: '操作',
    key: 'inspect',
    width: 68,
    align: 'right',
    fixed: 'right',
    render: (l) =>
      h(
        NButton,
        {
          text: true,
          size: 'small',
          type: 'primary',
          onClick: (e: MouseEvent) => {
            e.stopPropagation();
            openDetail(l);
          },
        },
        () => '详情',
      ),
  },
]);

const integrityLabel = computed(() => {
  const m = store.activeApp?.integrity_mode;
  if (m === 'enforce') return { text: '强制拦截', type: 'info' as const };
  if (m === 'log') return { text: '仅记录', type: 'warning' as const };
  return { text: '未开启', type: 'default' as const };
});
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">安全风控</h1>
        <p class="page-head-sub">程序 SHA-256 指纹白名单、反调试/篡改风控上报、免费试用、黑白名单与操作审计</p>
      </div>
      <div class="toolbar-group">
        <n-button v-if="tab === 'blacklist' && canWriteSecurity" type="primary" @click="openBlModal">
          <template #icon><n-icon :size="14"><Plus /></n-icon></template>
          添加规则
        </n-button>
        <template v-else-if="tab === 'logs'">
          <n-button v-if="canWriteSecurity" secondary type="error" @click="openCleanupModal">
            <template #icon><n-icon :size="14"><Trash2 /></n-icon></template>
            清理日志
          </n-button>
          <n-button secondary @click="exportLogs">
            <template #icon><n-icon :size="14"><Download /></n-icon></template>
            导出日志 CSV
          </n-button>
        </template>
      </div>
    </div>

    <n-tabs v-model:value="tab" type="line" style="flex-shrink: 0;">
      <n-tab name="risk">指纹与风控{{ riskOpenCount > 0 ? ` (${riskOpenCount} 待处理)` : '' }}</n-tab>
      <n-tab name="trials">免费试用 ({{ trialTotal }})</n-tab>
      <n-tab name="blacklist">黑白名单 ({{ blTotal }})</n-tab>
      <n-tab name="logs">审计日志 ({{ logTotal }})</n-tab>
    </n-tabs>

    <!-- 1. 指纹与风控：4 列 KPI + 2:2（50% 严格中轴对齐）等高双栏 -->
    <template v-if="tab === 'risk'">
      <div class="grid-4-col">
        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>待处理风控</span>
            <span class="kpi-icon-badge" :class="riskOpenCount > 0 ? 'is-danger' : ''">
              <n-icon :size="14"><ShieldAlert /></n-icon>
            </span>
          </div>
          <div class="kpi-value" :class="riskOpenCount > 0 ? 'text-danger' : 'text-success'">{{ riskOpenCount }}</div>
          <div class="kpi-sub">累计 {{ riskOpenCount + riskResolvedCount }} 条 · 已处置 {{ riskResolvedCount }} 条</div>
        </n-card>

        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>白名单指纹</span>
            <span class="kpi-icon-badge is-primary">
              <n-icon :size="14"><Hash /></n-icon>
            </span>
          </div>
          <div class="kpi-value">{{ hashes.length }}</div>
          <div class="kpi-sub">当前校验模式：{{ integrityLabel.text }}</div>
        </n-card>

        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>黑白名单规则</span>
            <span class="kpi-icon-badge">
              <n-icon :size="14"><Ban /></n-icon>
            </span>
          </div>
          <div class="kpi-value">{{ blTotal }}</div>
          <div class="kpi-sub">支持全局或按应用拦截 IP / HWID</div>
        </n-card>

        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>免费试用设备</span>
            <span class="kpi-icon-badge">
              <n-icon :size="14"><Sparkles /></n-icon>
            </span>
          </div>
          <div class="kpi-value">{{ trialTotal }}</div>
          <div class="kpi-sub">按硬件码防刷，支持单机重置</div>
        </n-card>
      </div>

      <div class="grid-2-col sec-split">
        <!-- 左 50%：7 日拦截柱图 + 内部滚动表格 -->
        <n-card title="近期风控拦截事件" bordered class="eq-card sec-left">
          <template #header-extra>
            <n-radio-group v-model:value="riskStatusFilter" size="small" @update:value="loadRisk">
              <n-radio-button value="all">全部</n-radio-button>
              <n-radio-button value="open">待处理 ({{ riskOpenCount }})</n-radio-button>
              <n-radio-button value="resolved">已处置 ({{ riskResolvedCount }})</n-radio-button>
            </n-radio-group>
          </template>

          <div style="height: 118px; flex-shrink: 0; margin-bottom: 10px;">
            <EChartBox :option="riskBarOption" height="118px" />
          </div>

          <div style="flex: 1; min-height: 0; margin: 0 -18px -14px; display: flex; flex-direction: column;">
            <n-data-table
              :columns="riskColumns"
              :data="risks"
              :row-key="(r: any) => r.id"
              :row-props="clickableRowProps"
              :bordered="false"
              size="small"
              flex-height
              style="flex: 1; min-height: 0;"
            />
          </div>

          <template #footer>
            <div class="flex-between" style="font-size: 12px;">
              <span class="muted">风控上报由服务端签名保护</span>
              <n-button text size="small" type="primary" @click="tab = 'logs'">查看完整审计流 →</n-button>
            </div>
          </template>
        </n-card>

        <!-- 右 50%：程序 SHA-256 白名单（列表内部滚动 + 底部登记） -->
        <n-card title="程序 EXE SHA-256 白名单" bordered class="eq-card sec-right">
          <template #header-extra>
            <div class="flex-row" style="gap: 8px;">
              <n-button text size="small" type="primary" @click="hashGuideOpen = true">
                <template #icon><n-icon :size="13"><BookOpen /></n-icon></template>
                接入说明
              </n-button>
              <n-tag size="small" :bordered="false" :type="integrityLabel.type">{{ integrityLabel.text }}</n-tag>
            </div>
          </template>

          <div class="card-scroll-body">
            <n-scrollbar style="flex: 1; min-height: 0;">
              <div v-if="hashes.length > 0" class="flex-col" style="gap: 8px; padding-right: 4px;">
                <div v-for="item in hashes" :key="item.id" class="soft-panel" style="padding: 10px 12px;">
                  <div class="flex-between">
                    <div class="flex-row" style="min-width: 0;">
                      <n-tag v-if="item.version" size="small" :bordered="false" type="success">v{{ item.version }}</n-tag>
                      <span class="truncate" style="font-size: 12.5px; font-weight: 500;">{{ item.note || '已登记二进制' }}</span>
                    </div>
                    <div class="flex-row" style="gap: 2px; flex-shrink: 0;">
                      <CopyBtn :text="item.sha256" label="已复制 SHA-256" />
                      <n-popconfirm v-if="canWriteHashes" @positive-click="delHash(item.id)">
                        <template #trigger>
                          <n-button quaternary size="tiny" type="error">
                            <template #icon><n-icon :size="13"><Trash2 /></n-icon></template>
                          </n-button>
                        </template>
                        移除此白名单指纹？
                      </n-popconfirm>
                    </div>
                  </div>
                  <div class="mono text-secondary truncate" style="font-size: 11.5px; margin-top: 6px;" :title="item.sha256">
                    {{ item.sha256 }}
                  </div>
                </div>
              </div>
              <n-empty v-else size="small" description="暂未登记可执行文件指纹" style="padding: 32px 0;" />
            </n-scrollbar>

            <div v-if="canWriteHashes" class="hash-add-form">
              <n-input v-model:value="hashForm.sha256" size="small" placeholder="粘贴 64 位 EXE SHA-256 指纹…" class="mono" />
              <div class="flex-row">
                <n-input v-model:value="hashForm.version" size="small" placeholder="版本" class="mono" style="width: 88px;" />
                <n-input v-model:value="hashForm.note" size="small" placeholder="备注（如正式发布版）" style="flex: 1;" />
                <n-button size="small" type="primary" @click="addHash">
                  <template #icon><n-icon :size="13"><Plus /></n-icon></template>
                  登记
                </n-button>
              </div>
            </div>
          </div>

          <template #footer>
            <div class="flex-between" style="font-size: 12px;">
              <span class="muted">当前已登记 <strong class="mono" style="color: var(--yq-ink);">{{ hashes.length }}</strong> 条指纹</span>
              <n-button text size="small" type="primary" @click="router.push('/apps')">切换校验模式 →</n-button>
            </div>
          </template>
        </n-card>
      </div>
    </template>

    <!-- 2. 免费试用：一体化紧凑顶栏 -->
    <template v-else-if="tab === 'trials'">
      <n-card bordered class="table-card-fill">
        <div class="table-toolbar">
          <n-input
            v-model:value="trialQuery"
            size="small"
            clearable
            placeholder="搜设备码 HWID / 来源 IP"
            style="width: 240px;"
            @keyup.enter="trialPage = 1; loadTrials()"
            @clear="trialPage = 1; loadTrials()"
          >
            <template #prefix>
              <n-icon :size="13" class="muted"><Search /></n-icon>
            </template>
          </n-input>
          <n-button size="small" secondary @click="trialPage = 1; loadTrials()">查询</n-button>
          <n-button v-if="trialQuery.trim()" size="small" quaternary @click="trialQuery = ''; trialPage = 1; loadTrials()">
            <template #icon><n-icon :size="13"><RotateCcw /></n-icon></template>
            重置
          </n-button>
          <span class="table-toolbar-meta">按硬件码防刷，支持单机重置试用资格</span>
        </div>
        <n-data-table :columns="trialColumns" :data="trials" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="800" flex-height remote />
        <div class="table-card-footer">
          <span class="muted" style="font-size: 12.5px;">共 {{ trialTotal }} 台试用设备</span>
          <n-pagination :page="trialPage" :page-size="20" :item-count="trialTotal" size="small" @update:page="(p: number) => { trialPage = p; loadTrials(); }" />
        </div>
      </n-card>
    </template>

    <!-- 3. 黑白名单：紧凑流式顶栏（新增通过页头「添加规则」弹窗） -->
    <template v-else-if="tab === 'blacklist'">
      <n-card bordered class="table-card-fill">
        <div class="table-toolbar">
          <n-select
            v-model:value="blScope"
            size="small"
            :options="[
              { label: '当前应用 + 全局', value: 'app' },
              { label: '仅全局规则', value: 'global' },
              { label: '全部应用规则', value: 'all' },
            ]"
            style="width: 146px;"
            @update:value="blPage = 1; loadBl()"
          />
          <n-select
            v-model:value="blListFilter"
            size="small"
            :options="[{ label: '全部名单', value: 'all' }, { label: '黑名单', value: 'black' }, { label: '白名单', value: 'white' }]"
            style="width: 106px;"
            @update:value="blPage = 1; loadBl()"
          />
          <n-select
            v-model:value="blTypeFilter"
            size="small"
            :options="[{ label: '全部维度', value: 'all' }, { label: 'IP', value: 'ip' }, { label: 'HWID', value: 'hwid' }]"
            style="width: 106px;"
            @update:value="blPage = 1; loadBl()"
          />
          <n-input
            v-model:value="blQuery"
            size="small"
            clearable
            placeholder="搜目标值 / 备注"
            style="width: 210px;"
            @keyup.enter="blPage = 1; loadBl()"
            @clear="blPage = 1; loadBl()"
          >
            <template #prefix>
              <n-icon :size="13" class="muted"><Search /></n-icon>
            </template>
          </n-input>
          <n-button size="small" secondary @click="blPage = 1; loadBl()">查询</n-button>
          <n-button v-if="hasBlFilters" size="small" quaternary @click="resetBlFilters">
            <template #icon><n-icon :size="13"><RotateCcw /></n-icon></template>
            重置
          </n-button>
        </div>
        <n-data-table :columns="blColumns" :data="bl" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="920" flex-height remote />
        <div class="table-card-footer">
          <span class="muted" style="font-size: 12.5px;">共 {{ blTotal }} 条生效规则</span>
          <n-pagination :page="blPage" :page-size="20" :item-count="blTotal" size="small" @update:page="(p: number) => { blPage = p; loadBl(); }" />
        </div>
      </n-card>
    </template>

    <!-- 4. 审计日志：紧凑流式顶栏 -->
    <template v-else>
      <n-card bordered class="table-card-fill">
        <div class="table-toolbar">
          <n-select
            v-model:value="logScope"
            size="small"
            :options="[
              { label: '全部日志（含平台级）', value: 'all' },
              { label: '仅平台级（登录/代理/设置）', value: 'platform' },
              { label: '仅当前应用', value: 'app' },
            ]"
            style="width: 204px;"
            @update:value="logPage = 1; loadLogs()"
          />
          <n-select
            v-model:value="logAction"
            size="small"
            :options="logActionOptions"
            style="width: 142px;"
            @update:value="logPage = 1; loadLogs()"
          />
          <n-input
            v-model:value="logQuery"
            size="small"
            clearable
            placeholder="搜卡密 / IP / 操作人 / 详情"
            style="width: 230px;"
            @keyup.enter="logPage = 1; loadLogs()"
            @clear="logPage = 1; loadLogs()"
          >
            <template #prefix>
              <n-icon :size="13" class="muted"><Search /></n-icon>
            </template>
          </n-input>
          <n-button size="small" secondary @click="logPage = 1; loadLogs()">查询</n-button>
          <n-button v-if="hasLogFilters" size="small" quaternary @click="resetLogFilters">
            <template #icon><n-icon :size="13"><RotateCcw /></n-icon></template>
            重置
          </n-button>
          <n-popconfirm v-if="canWriteSecurity && checkedLogIds.length > 0" @positive-click="deleteSelectedLogs">
            <template #trigger>
              <n-button size="small" type="error" secondary :loading="deletingSelectedLogs" style="margin-left: auto;">
                <template #icon><n-icon :size="13"><Trash2 /></n-icon></template>
                删除已选 ({{ checkedLogIds.length }})
              </n-button>
            </template>
            确认永久删除已勾选的 {{ checkedLogIds.length }} 条审计日志？删除后无法恢复。
          </n-popconfirm>
        </div>
        <n-data-table
          :columns="logColumns"
          :data="logs"
          :row-key="(r: any) => r.id"
          :row-props="clickableRowProps"
          :checked-row-keys="checkedLogIds"
          :bordered="false"
          :scroll-x="1000"
          flex-height
          remote
          @update:checked-row-keys="(keys: Array<string | number>) => { checkedLogIds = keys.map(Number); }"
        />
        <div class="table-card-footer">
          <span class="muted" style="font-size: 12.5px;">共 {{ logTotal }} 条审计记录（点击任意行可查看完整明细）</span>
          <n-pagination :page="logPage" :page-size="25" :item-count="logTotal" size="small" @update:page="(p: number) => { logPage = p; loadLogs(); }" />
        </div>
      </n-card>
    </template>

    <!-- 新增黑白名单规则弹窗 -->
    <n-modal v-model:show="blModalOpen" preset="card" title="添加黑白名单规则" style="width: 480px; max-width: 94vw;">
      <n-form ref="blFormRef" :model="blForm" :rules="blFormRules" label-placement="top" size="small">
        <div class="form-grid-2">
          <n-form-item label="名单类型">
            <n-select
              v-model:value="blForm.list"
              :options="[{ label: '黑名单（拒绝访问）', value: 'black' }, { label: '白名单（优先放行）', value: 'white' }]"
            />
          </n-form-item>
          <n-form-item label="匹配维度">
            <n-select
              v-model:value="blForm.type"
              :options="[{ label: 'IP 地址', value: 'ip' }, { label: '设备码 (HWID)', value: 'hwid' }]"
            />
          </n-form-item>
        </div>
        <n-form-item label="目标 IP 或设备码" path="value">
          <n-input v-model:value="blForm.value" placeholder="输入目标 IP 或设备码 HWID" class="mono" />
        </n-form-item>
        <div class="form-grid-2">
          <n-form-item label="过期时间（留空永久生效）" path="expire_at">
            <n-date-picker
              v-model:value="blForm.expire_at"
              type="datetime"
              clearable
              placeholder="永久生效"
              style="width: 100%;"
            />
          </n-form-item>
          <n-form-item label="备注（可选）">
            <n-input v-model:value="blForm.note" placeholder="如：恶意刷接口 IP" />
          </n-form-item>
        </div>
        <div class="soft-panel flex-between">
          <div>
            <div style="font-size: 13px; font-weight: 500;">全平台全局生效</div>
            <div class="muted" style="font-size: 12px;">
              {{ blForm.global ? '对站内所有应用均生效' : `仅对当前应用 (${store.activeAppId || '未选择'}) 生效` }}
            </div>
          </div>
          <n-switch v-model:value="blForm.global" />
        </div>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="blModalOpen = false">取消</n-button>
          <n-button type="primary" :loading="blSaving" @click="addBl">确认添加</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 清理审计日志弹窗 -->
    <n-modal v-model:show="cleanupModalOpen" preset="card" title="清理审计日志" style="width: 480px; max-width: 94vw;">
      <n-form label-placement="top" size="small">
        <n-form-item label="清理方式">
          <n-select v-model:value="cleanupForm.preset" :options="cleanupPresetOptions" />
        </n-form-item>
        <div class="form-grid-2">
          <n-form-item label="作用范围">
            <n-select
              v-model:value="cleanupForm.scope"
              :options="[
                { label: '全部日志（含平台级）', value: 'all' },
                { label: `仅当前应用 (${store.activeAppId || '未选择'})`, value: 'app', disabled: !store.activeAppId },
                { label: '仅平台级（登录/代理/设置）', value: 'platform' },
              ]"
            />
          </n-form-item>
          <n-form-item label="事件类型">
            <n-select
              v-model:value="cleanupForm.action"
              :disabled="cleanupForm.preset === 'resolved_risk'"
              :options="logActionOptions"
            />
          </n-form-item>
        </div>
        <div v-if="logQuery.trim()" class="soft-panel flex-between" style="margin-bottom: 12px;">
          <div>
            <div style="font-size: 13px; font-weight: 500;">同时套用当前搜索词</div>
            <div class="muted mono" style="font-size: 12px;">“{{ logQuery.trim() }}”</div>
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
            预计永久清理 <strong class="mono">{{ cleanupPreviewCount }}</strong> 条审计日志（不可恢复，建议先导出 CSV 备份）。
          </div>
        </n-alert>
      </n-form>
      <template #footer>
        <div class="flex-between">
          <n-button size="small" secondary @click="exportLogs">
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

    <!-- 事件 / 审计日志完整详情抽屉 -->
    <AuditDetailDrawer v-model:show="detailOpen" :row="detailRow" @updated="refreshAfterSecurityChange" />

    <!-- 程序指纹校验 SDK 接入说明弹窗 -->
    <n-modal v-model:show="hashGuideOpen" preset="card" title="程序指纹校验（EXE SHA-256）接入说明" style="width: 600px; max-width: 94vw;">
      <div class="flex-col" style="gap: 14px;">
        <div class="soft-panel">
          <div style="font-size: 13px; font-weight: 600; margin-bottom: 4px;">客户端零配置自动上报</div>
          <p class="text-secondary" style="margin: 0; font-size: 12.5px; line-height: 1.6;">
            C/C++ SDK 在调用 <code class="mono">mixrauth_init(...)</code> 时会自动计算当前运行 <code class="mono">.exe</code> 的 SHA-256，并在登录或试用时自动上报；是否开启拦截完全由服务端「程序指纹校验模式」控制，老版本客户端无需改动代码即可直接生效。
          </p>
        </div>

        <div>
          <div class="flex-between" style="margin-bottom: 6px;">
            <span style="font-size: 12.5px; font-weight: 500;">1. 获取正式发布 EXE 的 64 位 SHA-256（PowerShell）</span>
            <CopyBtn :text="hashPsCmd" button-text="复制命令" label="已复制 PowerShell 命令" size="tiny" secondary />
          </div>
          <pre class="code-box" style="margin: 0; font-size: 11.5px;">{{ hashPsCmd }}</pre>
          <div class="muted" style="font-size: 11.5px; margin-top: 4px;">
            也可在 CMD 执行 <code class="mono">certutil -hashfile YourApp.exe SHA256</code>，或在调试程序内调用 <code class="mono">mixrauth_self_sha256(hex)</code> 打印。
          </div>
        </div>

        <div>
          <div class="flex-between" style="margin-bottom: 6px;">
            <span style="font-size: 12.5px; font-weight: 500;">2. 客户端错误处理示例</span>
            <CopyBtn :text="hashCppSnippet" button-text="复制代码" label="已复制 C++ 示例" size="tiny" secondary />
          </div>
          <pre class="code-box" style="margin: 0; font-size: 11.5px;">{{ hashCppSnippet }}</pre>
        </div>

        <div class="soft-panel" style="font-size: 12px; line-height: 1.65;">
          <div><strong>未开启（off）</strong>：忽略上报的指纹。</div>
          <div><strong>仅记录（log）</strong>：未命中白名单仍放行登录，但在左侧风控面板写入「完整性拦截」告警。</div>
          <div><strong>强制拦截（enforce）</strong>：未命中白名单直接拒绝登录并返回 <code class="mono">MIXRAUTH_INTEGRITY_FAILED (1027)</code>（白名单为空时不拦截，登记首条后生效）。</div>
        </div>
      </div>

      <template #footer>
        <div class="flex-between">
          <span class="muted" style="font-size: 12px;">每次发布新版（加壳/签名后）记得先在此登记新指纹</span>
          <n-button type="primary" size="small" @click="hashGuideOpen = false; router.push('/apps')">前往应用配置切换模式</n-button>
        </div>
      </template>
    </n-modal>
  </div>
</template>

<style scoped>
.sec-split {
  flex: 1;
  min-height: 0;
}

.sec-left,
.sec-right {
  min-height: 0;
}

.hash-add-form {
  display: flex;
  flex-direction: column;
  gap: 8px;
  padding-top: 12px;
  margin-top: 12px;
  border-top: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

@media (max-width: 1024px) {
  .sec-split {
    overflow-y: auto;
  }
}
</style>

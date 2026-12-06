<script setup lang="ts">
import type { DataTableColumns, FormInst, FormRules } from 'naive-ui'
import { NButton, NTag, NPopconfirm } from 'naive-ui'
import type { EChartsCoreOption } from 'echarts/core';
import { Plus, Search, RotateCcw, ShieldAlert, Hash, Ban, Sparkles, Trash2, BookOpen } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtTime } from '@/lib/format';
import { auditActionLabel, auditDetailSummary, isRiskDisposed, resolutionMeta } from '@/lib/audit';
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
const tab = ref<'risk' | 'trials' | 'blacklist'>('risk');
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
  await Promise.all([loadRisk(), loadBl()]);
  if (detailRow.value) {
    const updated = risks.value.find((item) => item.id === detailRow.value?.id);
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
    await Promise.all([loadBl(), loadRisk()]);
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

async function loadAll() {
  await Promise.all([loadRisk(), loadTrials(), loadBl()]);
}

watch(() => store.activeAppId, () => {
  trialPage.value = 1;
  blPage.value = 1;
  void loadAll();
});
watch(tab, (next) => {
  if (next === 'risk') void loadRisk();
  else if (next === 'trials') void loadTrials();
  else if (next === 'blacklist') void loadBl();
});
onMounted(loadAll);

// 7 日风控拦截柱状图（直读服务端全量日聚合，不受 30 条列表分页截断影响）
const riskBarOption = computed<EChartsCoreOption>(() => {
  const isDark = store.dark;
  const days = riskDaily.value.map((d) => d.date);
  const counts = riskDaily.value.map((d) => d.count);
  const maxVal = counts.length ? Math.max(...counts) : 0;
  const axisColor = isDark ? '#A1A1A6' : '#8E8E93';
  const splitColor = isDark ? 'rgba(255,255,255,0.08)' : 'rgba(60,60,67,0.10)';
  return {
    tooltip: {
      trigger: 'axis',
      backgroundColor: isDark ? 'rgba(44,44,46,0.96)' : 'rgba(255,255,255,0.96)',
      borderColor: isDark ? 'rgba(255,255,255,0.12)' : 'rgba(60,60,67,0.10)',
      borderWidth: 1,
      extraCssText: 'border-radius: 10px; box-shadow: 0 8px 24px rgba(0,0,0,0.14);',
      textStyle: { color: isDark ? '#F5F5F7' : '#1D1D1F', fontSize: 12 },
    },
    grid: { top: 14, left: 6, right: 8, bottom: 2, containLabel: true },
    xAxis: {
      type: 'category',
      data: days,
      axisLine: { lineStyle: { color: splitColor } },
      axisTick: { show: false },
      axisLabel: { color: axisColor, fontSize: 11.5, fontFamily: 'SF Mono, JetBrains Mono Variable, monospace' },
    },
    yAxis: {
      type: 'value',
      minInterval: 1,
      splitLine: { lineStyle: { color: splitColor, type: 'dashed' } },
      axisLabel: { color: axisColor, fontSize: 11.5, fontFamily: 'SF Mono, JetBrains Mono Variable, monospace' },
    },
    series: [
      {
        name: '拦截次数',
        type: 'bar',
        barWidth: 22,
        data: counts.map((v) => ({
          value: v,
          itemStyle: {
            borderRadius: [6, 6, 0, 0],
            color:
              v > 0 && v === maxVal
                ? isDark
                  ? '#FF453A'
                  : '#FF3B30'
                : isDark
                  ? 'rgba(10,132,255,0.56)'
                  : 'rgba(0,122,255,0.52)',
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
        <p class="page-head-sub">程序 SHA-256 指纹白名单、反调试/篡改风控处置、免费试用与黑白名单策略</p>
      </div>
      <div class="toolbar-group">
        <n-button v-if="tab === 'blacklist' && canWriteSecurity" type="primary" @click="openBlModal">
          <template #icon><n-icon :size="14"><Plus /></n-icon></template>
          添加规则
        </n-button>
        <n-button v-else secondary @click="router.push('/logs?tab=risk')">
          前往日志中心 →
        </n-button>
      </div>
    </div>

    <n-tabs v-model:value="tab" type="segment" size="small" style="max-width: 460px; flex-shrink: 0;">
      <n-tab name="risk">指纹与风控{{ riskOpenCount > 0 ? ` (${riskOpenCount})` : '' }}</n-tab>
      <n-tab name="trials">免费试用 ({{ trialTotal }})</n-tab>
      <n-tab name="blacklist">黑白名单 ({{ blTotal }})</n-tab>
    </n-tabs>

    <!-- 1. 指纹与风控：4 列 KPI + 2:2（50% 严格中轴对齐）等高双栏 -->
    <template v-if="tab === 'risk'">
      <div class="grid-4-col">
        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>待处理风控</span>
            <span class="kpi-icon-badge" :class="riskOpenCount > 0 ? 'is-danger' : 'is-success'">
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

          <div v-if="store.isMobile" class="sf-mobile-list" style="margin: 0 -18px -16px;">
            <div v-if="risks.length === 0" class="sf-mobile-empty">暂无风控拦截事件</div>
            <div
              v-for="r in risks"
              :key="r.id"
              class="sf-mobile-item is-tap"
              @click="openDetail(r)"
            >
              <div class="sf-mobile-top">
                <n-tag size="small" :bordered="false" :type="isRiskDisposed(r) ? 'default' : 'error'">
                  {{ auditActionLabel(r.action) }}
                </n-tag>
                <span class="flex-row" style="gap: 5px; font-size: 12px;">
                  <span :style="{ width: '6px', height: '6px', borderRadius: '50%', background: resolutionMeta(r).dotColor }" />
                  <span :class="resolutionMeta(r).textClass" style="font-weight: 500;">{{ resolutionMeta(r).label }}</span>
                </span>
              </div>
              <div class="sf-mobile-meta">
                <span class="truncate" style="max-width: 100%;">{{ auditDetailSummary(r.detail, r.action) }}</span>
              </div>
              <div class="flex-between" style="font-size: 11.5px;">
                <span class="mono muted">{{ r.ip || r.card_key || '—' }}</span>
                <span class="mono muted">{{ fmtTime(r.created_at) }}</span>
              </div>
            </div>
          </div>
          <div v-else style="flex: 1; min-height: 0; margin: 0 -18px -14px; display: flex; flex-direction: column;">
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
              <n-button text size="small" type="primary" @click="router.push('/logs?tab=risk')">在日志中心查看全部风控 →</n-button>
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
        <div v-if="store.isMobile" class="sf-mobile-list">
          <div v-if="trials.length === 0" class="sf-mobile-empty">暂无免费试用设备记录</div>
          <div v-for="r in trials" :key="r.id" class="sf-mobile-item">
            <div class="sf-mobile-top">
              <div class="flex-row" style="min-width: 0; gap: 4px; flex: 1;">
                <span class="sf-mobile-title mono">{{ r.hwid }}</span>
                <CopyBtn :text="r.hwid" label="已复制设备码" />
              </div>
              <n-tag size="small" :bordered="false" :type="r.expire_at > Date.now() ? 'success' : 'default'">
                {{ r.expire_at > Date.now() ? '试用中' : '已到期' }}
              </n-tag>
            </div>
            <div class="sf-mobile-meta">
              <span class="mono">IP: {{ r.ip || '—' }}</span>
              <span class="mono">到期: {{ fmtTime(r.expire_at) }}</span>
            </div>
            <div v-if="canResetTrials" class="sf-mobile-actions">
              <span class="mono muted" style="font-size: 11.5px;">开始于 {{ fmtTime(r.created_at) }}</span>
              <n-popconfirm @positive-click="resetTrial(r.id)">
                <template #trigger>
                  <n-button text size="small" type="warning">重置试用</n-button>
                </template>
                确认重置该设备的免费试用资格？
              </n-popconfirm>
            </div>
          </div>
        </div>
        <n-data-table v-else :columns="trialColumns" :data="trials" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="800" flex-height remote />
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
        <div v-if="store.isMobile" class="sf-mobile-list">
          <div v-if="bl.length === 0" class="sf-mobile-empty">暂无黑白名单规则</div>
          <div v-for="r in bl" :key="r.id" class="sf-mobile-item">
            <div class="sf-mobile-top">
              <div class="flex-row" style="min-width: 0; gap: 6px; flex: 1;">
                <n-tag size="tiny" :bordered="false" :type="r.list === 'white' ? 'success' : 'error'">
                  {{ r.list === 'white' ? '白名单' : '黑名单' }}
                </n-tag>
                <span class="sf-mobile-title mono">{{ r.value }}</span>
              </div>
              <n-tag size="tiny" :bordered="false" class="mono">{{ r.type.toUpperCase() }}</n-tag>
            </div>
            <div class="sf-mobile-meta">
              <span>{{ r.app_id ? `应用 ${r.app_id}` : '全平台全局' }}</span>
              <span class="mono">{{ r.expire_at ? `至 ${fmtTime(r.expire_at)}` : '永久生效' }}</span>
              <span v-if="r.note">{{ r.note }}</span>
            </div>
            <div v-if="canWriteSecurity" class="sf-mobile-actions">
              <span class="mono muted" style="font-size: 11.5px;">{{ fmtTime(r.created_at) }}</span>
              <n-popconfirm @positive-click="delBl(r.id)">
                <template #trigger>
                  <n-button text size="small" type="error">删除规则</n-button>
                </template>
                确认删除该黑白名单规则？
              </n-popconfirm>
            </div>
          </div>
        </div>
        <n-data-table v-else :columns="blColumns" :data="bl" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="920" flex-height remote />
        <div class="table-card-footer">
          <span class="muted" style="font-size: 12.5px;">共 {{ blTotal }} 条生效规则</span>
          <n-pagination :page="blPage" :page-size="20" :item-count="blTotal" size="small" @update:page="(p: number) => { blPage = p; loadBl(); }" />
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

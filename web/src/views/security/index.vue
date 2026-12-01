<script setup lang="ts">
import { computed, h, onMounted, reactive, ref, watch } from 'vue';
import { useRouter } from 'vue-router';
import {
  NCard,
  NTabs,
  NTab,
  NButton,
  NIcon,
  NInput,
  NSelect,
  NSwitch,
  NDatePicker,
  NDataTable,
  NTag,
  NPagination,
  NPopconfirm,
  NScrollbar,
  NEmpty,
  NModal,
  type DataTableColumns,
} from 'naive-ui';
import type { EChartsCoreOption } from 'echarts/core';
import { Plus, Download, Search, ShieldAlert, Hash, Ban, Sparkles, Trash2, BookOpen } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtTime } from '@/lib/format';
import { auditActionLabel, auditActionTagType, auditDetailSummary } from '@/lib/audit';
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
  onClick: () => openDetail(row),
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
const blForm = reactive({
  list: 'black' as 'black' | 'white',
  type: 'ip' as 'ip' | 'hwid',
  value: '',
  note: '',
  global: true,
  expire_at: null as number | null,
});

// 审计日志（默认「全站含平台事件」，解决平台级操作日志不可见问题）
const logs = ref<any[]>([]);
const logTotal = ref(0);
const logPage = ref(1);
const logScope = ref<'all' | 'platform' | 'app'>('all');
const logAction = ref<string>('all');
const logQuery = ref('');

const logActionOptions = [
  { label: '全部事件', value: 'all' },
  { label: '控制台登录', value: 'admin_login' },
  { label: '代理登录', value: 'agent_login' },
  { label: '登录失败', value: 'console_login_fail' },
  { label: '卡密登录', value: 'card_login' },
  { label: '批量改卡/封禁', value: 'cards_batch_ban' },
  { label: '黑名单命中', value: 'blacklist_hit' },
  { label: '云函数限流', value: 'func_limit' },
  { label: '指纹校验失败', value: 'integrity_fail' },
  { label: '系统设置修改', value: 'settings_update' },
  { label: '数据库热备', value: 'db_backup_download' },
];

async function loadRisk() {
  if (!store.activeAppId) {
    hashes.value = [];
    risks.value = [];
    riskTotal.value = 0;
    riskDaily.value = [];
    return;
  }
  try {
    const [hList, r] = await Promise.all([
      consoleApi.get<any[]>(`/apps/${encodeURIComponent(store.activeAppId)}/hashes`),
      consoleApi.get<{ total: number; items: any[]; daily?: Array<{ date: string; count: number }> }>(
        `/risk-events?app_id=${encodeURIComponent(store.activeAppId)}&pageSize=30`,
      ),
    ]);
    hashes.value = hList;
    risks.value = r.items;
    riskTotal.value = r.total;
    riskDaily.value = r.daily ?? [];
  } catch (e: any) {
    notify.error(e.message || '加载风控数据失败');
  }
}

async function addHash() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  if (!hashForm.sha256.trim()) return notify.error('请粘贴 64 位 SHA-256 指纹');
  try {
    await consoleApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/hashes`, hashForm);
    notify.success('SHA-256 指纹已登记');
    Object.assign(hashForm, { sha256: '', version: '', note: '' });
    await loadRisk();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delHash(id: number) {
  try {
    await consoleApi.del(`/hashes/${id}`);
    notify.success('指纹已移除');
    await loadRisk();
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
  if (!blForm.value.trim()) return notify.error('请输入目标 IP 或设备码');
  if (!blForm.global && !store.activeAppId) return notify.error('请先选择应用，或开启全局生效');
  if (blForm.expire_at !== null && blForm.expire_at <= Date.now()) return notify.error('过期时间必须晚于当前时间');
  try {
    await consoleApi.post('/blacklist', {
      app_id: blForm.global ? null : store.activeAppId,
      list: blForm.list,
      type: blForm.type,
      value: blForm.value.trim(),
      note: blForm.note.trim(),
      expire_at: blForm.expire_at,
    });
    notify.success('名单规则已添加');
    blForm.value = '';
    blForm.note = '';
    blForm.expire_at = null;
    await loadBl();
  } catch (e: any) {
    notify.error(e.message);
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
  } catch (e: any) {
    notify.error(e.message || '加载审计日志失败');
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

const riskColumns: DataTableColumns<any> = [
  {
    title: '事件类型',
    key: 'action',
    width: 102,
    render: (r) =>
      h(
        NTag,
        { size: 'small', bordered: false, type: 'error', title: r.action },
        () => auditActionLabel(r.action),
      ),
  },
  { title: '卡密', key: 'card_key', width: 122, ellipsis: { tooltip: true }, render: (r) => h('span', { class: 'mono', style: 'font-size:12px;' }, r.card_key || '—') },
  {
    title: '详情',
    key: 'detail',
    ellipsis: { tooltip: true },
    render: (r) => h('span', { class: 'text-secondary', style: 'font-size:12px;' }, auditDetailSummary(r.detail, r.action)),
  },
  { title: '时间', key: 'created_at', width: 136, render: (r) => h('span', { class: 'mono muted', style: 'font-size:11.5px;white-space:nowrap;' }, fmtTime(r.created_at)) },
  {
    title: '操作',
    key: 'inspect',
    width: 60,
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
  { title: '设备码 (HWID)', key: 'hwid', minWidth: 240, ellipsis: { tooltip: true }, render: (t) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, t.hwid) },
  { title: '到期时间', key: 'expire_at', width: 160, render: (t) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, fmtTime(t.expire_at)) },
  { title: '最近 IP', key: 'last_ip', width: 140, render: (t) => h('span', { class: 'mono text-secondary' }, t.last_ip || '—') },
  { title: '登录次数', key: 'login_count', width: 96, render: (t) => h('span', { class: 'mono' }, String(t.login_count)) },
  {
    title: '操作',
    key: 'actions',
    width: 104,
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
    width: 84,
    render: (item) =>
      h(NTag, { size: 'small', bordered: false, type: item.list === 'white' ? 'success' : 'error' }, () => (item.list === 'white' ? '白名单' : '黑名单')),
  },
  {
    title: '维度',
    key: 'type',
    width: 78,
    render: (item) => h(NTag, { size: 'small', bordered: false, class: 'mono' }, () => item.type.toUpperCase()),
  },
  { title: '目标值', key: 'value', minWidth: 200, ellipsis: { tooltip: true }, render: (item) => h('span', { class: 'mono', style: 'font-weight:500;' }, item.value) },
  { title: '作用域', key: 'app_id', width: 112, render: (item) => h('span', { class: 'mono text-secondary' }, item.app_id || '全局') },
  {
    title: '有效期',
    key: 'expire_at',
    width: 150,
    render: (item) => h('span', { class: item.expire_at ? 'mono text-secondary' : 'muted', style: 'font-size:12px;' }, item.expire_at ? fmtTime(item.expire_at) : '永久生效'),
  },
  { title: '备注', key: 'note', width: 180, ellipsis: { tooltip: true }, render: (item) => item.note || '—' },
  {
    title: '操作',
    key: 'actions',
    width: 78,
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

const logColumns: DataTableColumns<any> = [
  { title: '时间', key: 'created_at', width: 148, render: (l) => h('span', { class: 'mono muted', style: 'font-size:12px;white-space:nowrap;' }, fmtTime(l.created_at)) },
  {
    title: '事件',
    key: 'action',
    width: 116,
    render: (l) =>
      h(
        NTag,
        { size: 'small', bordered: false, type: auditActionTagType(l.action), title: l.action },
        () => auditActionLabel(l.action),
      ),
  },
  { title: '关联主体', key: 'card_key', width: 196, ellipsis: { tooltip: true }, render: (l) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, l.card_key || l.operator_name || (l.operator_type === 'client' ? '客户端' : l.operator_type)) },
  { title: '来源 IP', key: 'ip', width: 132, render: (l) => h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, l.ip || '—') },
  { title: '详情', key: 'detail', minWidth: 240, ellipsis: { tooltip: true }, render: (l) => h('span', { class: 'text-secondary', style: 'font-size:12px;' }, auditDetailSummary(l.detail, l.action)) },
  {
    title: '操作',
    key: 'inspect',
    width: 68,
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
];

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
      <NButton v-if="tab === 'logs'" secondary @click="exportLogs">
        <template #icon><NIcon :size="14"><Download /></NIcon></template>
        导出日志 CSV
      </NButton>
    </div>

    <NTabs v-model:value="tab" type="line" style="flex-shrink: 0;">
      <NTab name="risk">指纹与风控 ({{ riskTotal }})</NTab>
      <NTab name="trials">免费试用 ({{ trialTotal }})</NTab>
      <NTab name="blacklist">黑白名单 ({{ blTotal }})</NTab>
      <NTab name="logs">审计日志 ({{ logTotal }})</NTab>
    </NTabs>

    <!-- 1. 指纹与风控：4 列 KPI + 2:2（50% 严格中轴对齐）等高双栏 -->
    <template v-if="tab === 'risk'">
      <div class="grid-4-col">
        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>近期风控拦截</span>
            <span class="kpi-icon-badge" :class="riskTotal > 0 ? 'is-danger' : ''">
              <NIcon :size="14"><ShieldAlert /></NIcon>
            </span>
          </div>
          <div class="kpi-value" :class="riskTotal > 0 ? 'text-danger' : ''">{{ riskTotal }}</div>
          <div class="kpi-sub">反调试 / 脱机篡改 / 异常签名</div>
        </NCard>

        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>白名单指纹</span>
            <span class="kpi-icon-badge is-primary">
              <NIcon :size="14"><Hash /></NIcon>
            </span>
          </div>
          <div class="kpi-value">{{ hashes.length }}</div>
          <div class="kpi-sub">当前校验模式：{{ integrityLabel.text }}</div>
        </NCard>

        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>黑白名单规则</span>
            <span class="kpi-icon-badge">
              <NIcon :size="14"><Ban /></NIcon>
            </span>
          </div>
          <div class="kpi-value">{{ blTotal }}</div>
          <div class="kpi-sub">支持全局或按应用拦截 IP / HWID</div>
        </NCard>

        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>免费试用设备</span>
            <span class="kpi-icon-badge">
              <NIcon :size="14"><Sparkles /></NIcon>
            </span>
          </div>
          <div class="kpi-value">{{ trialTotal }}</div>
          <div class="kpi-sub">按硬件码防刷，支持单机重置</div>
        </NCard>
      </div>

      <div class="grid-2-col sec-split">
        <!-- 左 50%：7 日拦截柱图 + 内部滚动表格 -->
        <NCard title="近期风控拦截事件" bordered class="eq-card sec-left">
          <template #header-extra>
            <span class="mono muted" style="font-size: 12px;">最近 30 条</span>
          </template>

          <div style="height: 118px; flex-shrink: 0; margin-bottom: 10px;">
            <EChartBox :option="riskBarOption" height="118px" />
          </div>

          <div style="flex: 1; min-height: 0; margin: 0 -18px -14px; display: flex; flex-direction: column;">
            <NDataTable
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
              <NButton text size="small" type="primary" @click="tab = 'logs'">查看完整审计流 →</NButton>
            </div>
          </template>
        </NCard>

        <!-- 右 50%：程序 SHA-256 白名单（列表内部滚动 + 底部登记） -->
        <NCard title="程序 EXE SHA-256 白名单" bordered class="eq-card sec-right">
          <template #header-extra>
            <div class="flex-row" style="gap: 8px;">
              <NButton text size="small" type="primary" @click="hashGuideOpen = true">
                <template #icon><NIcon :size="13"><BookOpen /></NIcon></template>
                接入说明
              </NButton>
              <NTag size="small" :bordered="false" :type="integrityLabel.type">{{ integrityLabel.text }}</NTag>
            </div>
          </template>

          <div class="card-scroll-body">
            <NScrollbar style="flex: 1; min-height: 0;">
              <div v-if="hashes.length > 0" class="flex-col" style="gap: 8px; padding-right: 4px;">
                <div v-for="item in hashes" :key="item.id" class="soft-panel" style="padding: 10px 12px;">
                  <div class="flex-between">
                    <div class="flex-row" style="min-width: 0;">
                      <NTag v-if="item.version" size="small" :bordered="false" type="success">v{{ item.version }}</NTag>
                      <span class="truncate" style="font-size: 12.5px; font-weight: 500;">{{ item.note || '已登记二进制' }}</span>
                    </div>
                    <div class="flex-row" style="gap: 2px; flex-shrink: 0;">
                      <CopyBtn :text="item.sha256" label="已复制 SHA-256" />
                      <NPopconfirm v-if="canWriteHashes" @positive-click="delHash(item.id)">
                        <template #trigger>
                          <NButton quaternary size="tiny" type="error">
                            <template #icon><NIcon :size="13"><Trash2 /></NIcon></template>
                          </NButton>
                        </template>
                        移除此白名单指纹？
                      </NPopconfirm>
                    </div>
                  </div>
                  <div class="mono text-secondary truncate" style="font-size: 11.5px; margin-top: 6px;" :title="item.sha256">
                    {{ item.sha256 }}
                  </div>
                </div>
              </div>
              <NEmpty v-else size="small" description="暂未登记可执行文件指纹" style="padding: 32px 0;" />
            </NScrollbar>

            <div v-if="canWriteHashes" class="hash-add-form">
              <NInput v-model:value="hashForm.sha256" placeholder="粘贴 64 位 EXE SHA-256 指纹…" class="mono" />
              <div class="flex-row">
                <NInput v-model:value="hashForm.version" placeholder="版本" class="mono" style="width: 96px;" />
                <NInput v-model:value="hashForm.note" placeholder="备注（如正式发布版）" style="flex: 1;" />
                <NButton type="primary" @click="addHash">
                  <template #icon><NIcon :size="14"><Plus /></NIcon></template>
                  登记
                </NButton>
              </div>
            </div>
          </div>

          <template #footer>
            <div class="flex-between" style="font-size: 12px;">
              <span class="muted">当前已登记 <strong class="mono" style="color: var(--yq-ink);">{{ hashes.length }}</strong> 条指纹</span>
              <NButton text size="small" type="primary" @click="router.push('/apps')">切换校验模式 →</NButton>
            </div>
          </template>
        </NCard>
      </div>
    </template>

    <!-- 2. 免费试用 -->
    <template v-else-if="tab === 'trials'">
      <NCard bordered size="small" :content-style="{ padding: '12px 16px' }" style="flex-shrink: 0;">
        <div class="toolbar-row">
          <div class="toolbar-group">
            <NInput
              v-model:value="trialQuery"
              clearable
              placeholder="搜设备码 HWID / 来源 IP"
              style="width: 260px;"
              @keyup.enter="trialPage = 1; loadTrials()"
              @clear="trialPage = 1; loadTrials()"
            >
              <template #prefix>
                <NIcon :size="14" class="muted"><Search /></NIcon>
              </template>
            </NInput>
            <NButton secondary @click="trialPage = 1; loadTrials()">查询</NButton>
          </div>
          <span class="mono muted" style="font-size: 12.5px;">共 {{ trialTotal }} 台试用设备</span>
        </div>
      </NCard>
      <NCard bordered class="table-card-fill">
        <NDataTable :columns="trialColumns" :data="trials" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="800" flex-height remote />
        <div class="table-card-footer">
          <span class="muted" style="font-size: 12.5px;">共 {{ trialTotal }} 台试用设备</span>
          <NPagination :page="trialPage" :page-size="20" :item-count="trialTotal" size="small" @update:page="(p: number) => { trialPage = p; loadTrials(); }" />
        </div>
      </NCard>
    </template>

    <!-- 3. 黑白名单 -->
    <template v-else-if="tab === 'blacklist'">
      <NCard v-if="canWriteSecurity" bordered size="small" :content-style="{ padding: '12px 16px' }" style="flex-shrink: 0;">
        <div class="toolbar-group">
          <NSelect
            v-model:value="blForm.list"
            :options="[{ label: '黑名单', value: 'black' }, { label: '白名单', value: 'white' }]"
            style="width: 98px;"
          />
          <NSelect
            v-model:value="blForm.type"
            :options="[{ label: 'IP 地址', value: 'ip' }, { label: '设备码', value: 'hwid' }]"
            style="width: 98px;"
          />
          <NInput v-model:value="blForm.value" placeholder="输入目标 IP 或设备码 HWID" class="mono" style="flex: 1; min-width: 180px;" />
          <NDatePicker
            v-model:value="blForm.expire_at"
            type="datetime"
            clearable
            placeholder="过期时间（留空永久）"
            style="width: 196px;"
          />
          <NInput v-model:value="blForm.note" placeholder="备注（可选）" style="width: 140px;" />
          <div class="flex-row" style="padding: 0 4px;">
            <NSwitch v-model:value="blForm.global" size="small" />
            <span style="font-size: 12.5px;">全局</span>
          </div>
          <NButton type="primary" @click="addBl">
            <template #icon><NIcon :size="14"><Plus /></NIcon></template>
            添加
          </NButton>
        </div>
      </NCard>

      <NCard bordered class="table-card-fill">
        <div class="toolbar-row" style="padding: 10px 14px; border-bottom: 1px solid var(--yq-divider); flex-shrink: 0;">
          <div class="toolbar-group">
            <NSelect
              v-model:value="blScope"
              size="small"
              :options="[
                { label: '当前应用 + 全局', value: 'app' },
                { label: '仅全局规则', value: 'global' },
                { label: '全部应用规则', value: 'all' },
              ]"
              style="width: 148px;"
              @update:value="blPage = 1; loadBl()"
            />
            <NSelect
              v-model:value="blListFilter"
              size="small"
              :options="[{ label: '全部名单', value: 'all' }, { label: '黑名单', value: 'black' }, { label: '白名单', value: 'white' }]"
              style="width: 108px;"
              @update:value="blPage = 1; loadBl()"
            />
            <NSelect
              v-model:value="blTypeFilter"
              size="small"
              :options="[{ label: '全部维度', value: 'all' }, { label: 'IP', value: 'ip' }, { label: 'HWID', value: 'hwid' }]"
              style="width: 108px;"
              @update:value="blPage = 1; loadBl()"
            />
            <NInput
              v-model:value="blQuery"
              size="small"
              clearable
              placeholder="搜目标值 / 备注"
              style="width: 180px;"
              @keyup.enter="blPage = 1; loadBl()"
              @clear="blPage = 1; loadBl()"
            />
            <NButton size="small" secondary @click="blPage = 1; loadBl()">查询</NButton>
          </div>
          <span class="mono muted" style="font-size: 12px;">共 {{ blTotal }} 条生效规则</span>
        </div>
        <NDataTable :columns="blColumns" :data="bl" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="920" flex-height remote />
        <div class="table-card-footer">
          <span class="muted" style="font-size: 12.5px;">共 {{ blTotal }} 条规则</span>
          <NPagination :page="blPage" :page-size="20" :item-count="blTotal" size="small" @update:page="(p: number) => { blPage = p; loadBl(); }" />
        </div>
      </NCard>
    </template>

    <!-- 4. 审计日志 -->
    <template v-else>
      <NCard bordered size="small" :content-style="{ padding: '12px 16px' }" style="flex-shrink: 0;">
        <div class="toolbar-row">
          <div class="toolbar-group">
            <NSelect
              v-model:value="logScope"
              :options="[
                { label: '全部日志（含平台级）', value: 'all' },
                { label: '仅平台级（登录/代理/设置）', value: 'platform' },
                { label: '仅当前应用', value: 'app' },
              ]"
              style="width: 210px;"
              @update:value="logPage = 1; loadLogs()"
            />
            <NSelect
              v-model:value="logAction"
              :options="logActionOptions"
              style="width: 148px;"
              @update:value="logPage = 1; loadLogs()"
            />
            <NInput
              v-model:value="logQuery"
              clearable
              placeholder="搜卡密 / IP / 操作人 / 详情"
              style="width: 240px;"
              @keyup.enter="logPage = 1; loadLogs()"
              @clear="logPage = 1; loadLogs()"
            >
              <template #prefix>
                <NIcon :size="14" class="muted"><Search /></NIcon>
              </template>
            </NInput>
            <NButton secondary @click="logPage = 1; loadLogs()">筛选</NButton>
          </div>
          <span class="mono muted" style="font-size: 12.5px;">共 {{ logTotal }} 条记录</span>
        </div>
      </NCard>

      <NCard bordered class="table-card-fill">
        <NDataTable
          :columns="logColumns"
          :data="logs"
          :row-key="(r: any) => r.id"
          :row-props="clickableRowProps"
          :bordered="false"
          :scroll-x="960"
          flex-height
          remote
        />
        <div class="table-card-footer">
          <span class="muted" style="font-size: 12.5px;">共 {{ logTotal }} 条审计记录（点击任意行可查看完整明细）</span>
          <NPagination :page="logPage" :page-size="25" :item-count="logTotal" size="small" @update:page="(p: number) => { logPage = p; loadLogs(); }" />
        </div>
      </NCard>
    </template>

    <!-- 事件 / 审计日志完整详情抽屉 -->
    <AuditDetailDrawer v-model:show="detailOpen" :row="detailRow" @hash-added="loadRisk" />

    <!-- 程序指纹校验 SDK 接入说明弹窗 -->
    <NModal v-model:show="hashGuideOpen" preset="card" title="程序指纹校验（EXE SHA-256）接入说明" style="width: 600px; max-width: 94vw;">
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
          <NButton type="primary" size="small" @click="hashGuideOpen = false; router.push('/apps')">前往应用配置切换模式</NButton>
        </div>
      </template>
    </NModal>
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

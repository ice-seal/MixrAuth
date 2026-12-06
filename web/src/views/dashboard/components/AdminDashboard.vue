<script setup lang="ts">
import type { DataTableColumns } from 'naive-ui'
import { NTag } from 'naive-ui'
import type { EChartsCoreOption } from 'echarts/core';
import { Radio, Activity, KeyRound, ShieldCheck, Plus, RefreshCw, ArrowRight, Code2 } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { buildCppSnippet, fmtDuration, fmtTime } from '@/lib/format';
import { auditActionLabel, auditActionTagType, auditTargetSummary, isRiskDisposed } from '@/lib/audit';
import { useAppStore, useAuthStore } from '@/store';
import { notify } from '@/ui/toast';
import EChartBox from '@/components/EChartBox.vue';
import CopyBtn from '@/components/CopyBtn.vue';
import AuditDetailDrawer, { type AuditLogItem } from '@/components/AuditDetailDrawer.vue';

interface AuditRow {
  id: number;
  action: string;
  app_id: string | null;
  card_key: string | null;
  ip: string | null;
  detail?: unknown;
  resolution?: string | null;
  resolution_action?: string | null;
  resolution_by?: string | null;
  resolution_at?: number | null;
  operator_name: string;
  created_at: number;
}

interface CardTypeStatRow {
  id: number;
  app_id: string;
  name: string;
  duration_seconds: number | null;
  points: number;
  price: number;
  enabled: boolean;
  total: number;
  active: number;
  unused: number;
  frozen: number;
  banned: number;
  expired: number;
}

const router = useRouter();
const store = useAppStore();
const authStore = useAuthStore();
const loading = ref(false);
const sdkModalOpen = ref(false);
const detailRow = ref<AuditLogItem | null>(null);
const detailOpen = computed({
  get: () => Boolean(detailRow.value),
  set: (v: boolean) => {
    if (!v) detailRow.value = null;
  },
});

const logRowProps = (row: AuditRow) => ({
  style: 'cursor: pointer;',
  onClick: () => {
    detailRow.value = row;
  },
});

const data = ref<{
  version: string;
  totals: {
    apps: number;
    cards: number;
    active: number;
    unused: number;
    expired: number;
    banned: number;
    frozen: number;
    online: number;
    online_card: number;
    online_trial: number;
    today_activations: number;
    today_logins: number;
    expiring_7d: number;
    agents: number;
    risk_today: number;
    risk_7d: number;
  };
  trend: Array<{ date: string; activations: number; logins: number }>;
  card_type_stats: CardTypeStatRow[];
  recent_logs: AuditRow[];
} | null>(null);

async function load() {
  loading.value = true;
  try {
    const q = store.activeAppId ? `?app_id=${encodeURIComponent(store.activeAppId)}` : '';
    data.value = await consoleApi.get(`/dashboard${q}`);
  } catch (e: any) {
    notify.error(e.message || '加载运行概览失败');
  } finally {
    loading.value = false;
  }
}

async function onHashAdded() {
  await load();
  if (detailRow.value && data.value?.recent_logs) {
    const updated = data.value.recent_logs.find((r) => r.id === detailRow.value?.id);
    if (updated) detailRow.value = updated;
  }
}

watch(() => store.activeAppId, load);
onMounted(load);

const sdkSnippet = computed(() => {
  const app = store.activeApp;
  if (!app) return '';
  return buildCppSnippet(store.siteUrl || window.location.origin, app.app_id, app.sign_pub);
});

const integrityMeta = computed(() => {
  const mode = store.activeApp?.integrity_mode;
  if (mode === 'enforce') return { text: '严格拦截', cls: 'text-success' };
  if (mode === 'log') return { text: '仅记录', cls: 'text-warning' };
  return { text: '未开启', cls: 'muted' };
});

const trendOption = computed<EChartsCoreOption>(() => {
  const trend = data.value?.trend ?? [];
  const isDark = store.dark;
  const primary = isDark ? '#0A84FF' : '#007AFF';
  const secondary = isDark ? '#30D158' : '#28CD41';
  const axisColor = isDark ? '#A1A1A6' : '#8E8E93';
  const splitColor = isDark ? 'rgba(255,255,255,0.08)' : 'rgba(60,60,67,0.10)';
  const tipBg = isDark ? 'rgba(44,44,46,0.96)' : 'rgba(255,255,255,0.96)';
  const tipBorder = isDark ? 'rgba(255,255,255,0.12)' : 'rgba(60,60,67,0.10)';
  const tipText = isDark ? '#F5F5F7' : '#1D1D1F';

  return {
    tooltip: {
      trigger: 'axis',
      backgroundColor: tipBg,
      borderColor: tipBorder,
      borderWidth: 1,
      extraCssText: 'border-radius: 10px; box-shadow: 0 8px 24px rgba(0,0,0,0.14);',
      textStyle: { color: tipText, fontSize: 12 },
    },
    legend: {
      right: 4,
      top: 0,
      itemWidth: 10,
      itemHeight: 6,
      textStyle: { color: axisColor, fontSize: 12 },
    },
    grid: { top: 30, left: 8, right: 12, bottom: 6, containLabel: true },
    xAxis: {
      type: 'category',
      boundaryGap: false,
      data: trend.map((t) => t.date),
      axisLine: { lineStyle: { color: splitColor } },
      axisTick: { show: false },
      axisLabel: { color: axisColor, fontSize: 11.5, fontFamily: 'SF Mono, JetBrains Mono Variable, monospace' },
    },
    yAxis: {
      type: 'value',
      min: 0,
      minInterval: 1,
      splitLine: { lineStyle: { color: splitColor, type: 'dashed' } },
      axisLabel: { color: axisColor, fontSize: 11.5, fontFamily: 'SF Mono, JetBrains Mono Variable, monospace' },
    },
    series: [
      {
        name: '登录次数',
        type: 'line',
        smooth: true,
        smoothMonotone: 'x',
        symbol: 'circle',
        symbolSize: 6,
        showSymbol: false,
        data: trend.map((t) => t.logins),
        lineStyle: { width: 2.25, color: primary },
        itemStyle: { color: primary },
        areaStyle: {
          color: {
            type: 'linear',
            x: 0,
            y: 0,
            x2: 0,
            y2: 1,
            colorStops: [
              { offset: 0, color: isDark ? 'rgba(10,132,255,0.26)' : 'rgba(0,122,255,0.16)' },
              { offset: 1, color: isDark ? 'rgba(10,132,255,0.0)' : 'rgba(0,122,255,0.0)' },
            ],
          },
        },
      },
      {
        name: '新增激活',
        type: 'line',
        smooth: true,
        smoothMonotone: 'x',
        symbol: 'circle',
        symbolSize: 5,
        showSymbol: false,
        data: trend.map((t) => t.activations),
        lineStyle: { width: 1.85, type: 'dashed', color: secondary },
        itemStyle: { color: secondary },
      },
    ],
  };
});

const statusLegend = computed(() => {
  const t = data.value?.totals;
  if (!t) return [];
  const total = Math.max(1, t.cards);
  const isDark = store.dark;
  return [
    { label: '使用中', value: t.active, pct: Math.round((t.active / total) * 100), color: isDark ? '#0A84FF' : '#007AFF' },
    { label: '未使用', value: t.unused, pct: Math.round((t.unused / total) * 100), color: isDark ? '#30D158' : '#28CD41' },
    { label: '已冻结', value: t.frozen, pct: Math.round((t.frozen / total) * 100), color: isDark ? '#FF9F0A' : '#FF9500' },
    { label: '封禁 / 到期', value: t.banned + t.expired, pct: Math.round(((t.banned + t.expired) / total) * 100), color: isDark ? '#FF453A' : '#FF3B30' },
  ];
});

const donutOption = computed<EChartsCoreOption>(() => {
  const isDark = store.dark;
  const t = data.value?.totals;
  const hasData = (t?.cards ?? 0) > 0;
  const seriesData = hasData
    ? statusLegend.value.filter((i) => i.value > 0).map((i) => ({ name: i.label, value: i.value, itemStyle: { color: i.color } }))
    : [{ name: '暂无卡密', value: 1, itemStyle: { color: isDark ? '#2C2C2E' : '#E5E5EA' } }];

  return {
    tooltip: {
      show: hasData,
      trigger: 'item',
      confine: true,
      backgroundColor: isDark ? 'rgba(44,44,46,0.96)' : 'rgba(255,255,255,0.96)',
      borderColor: isDark ? 'rgba(255,255,255,0.12)' : 'rgba(60,60,67,0.10)',
      borderWidth: 1,
      extraCssText: 'border-radius: 10px; box-shadow: 0 8px 24px rgba(0,0,0,0.14);',
      textStyle: { color: isDark ? '#F5F5F7' : '#1D1D1F', fontSize: 12 },
      formatter: '{b}：{c} 张 ({d}%)',
    },
    series: [
      {
        type: 'pie',
        radius: ['68%', '86%'],
        center: ['50%', '50%'],
        padAngle: 2,
        itemStyle: { borderRadius: 6 },
        avoidLabelOverlap: false,
        label: { show: false },
        labelLine: { show: false },
        data: seriesData,
      },
    ],
  };
});

const logColumns: DataTableColumns<AuditRow> = [
  {
    title: '操作人',
    key: 'operator_name',
    width: 72,
    ellipsis: { tooltip: true },
    render: (row) => h('span', { style: 'font-weight:500;' }, row.operator_name || '客户端'),
  },
  {
    title: '操作事件',
    key: 'action',
    width: 108,
    render: (row) =>
      h(
        NTag,
        {
          size: 'small',
          bordered: false,
          type: isRiskDisposed(row) ? 'default' : auditActionTagType(row.action),
          title: row.action,
        },
        () => auditActionLabel(row.action),
      ),
  },
  {
    title: '关联对象',
    key: 'card_key',
    ellipsis: { tooltip: true },
    render: (row) =>
      h(
        'span',
        { class: row.card_key ? 'mono' : 'text-secondary', style: 'font-size:12px;' },
        auditTargetSummary(row),
      ),
  },
  {
    title: '时间',
    key: 'created_at',
    width: 140,
    align: 'right',
    render: (row) =>
      h('span', { class: 'mono muted', style: 'font-size:11.5px;white-space:nowrap;' }, fmtTime(row.created_at)),
  },
];

function cardTypeSpecText(row: CardTypeStatRow): string {
  const dur = fmtDuration(row.duration_seconds);
  return row.points > 0 ? `${dur} · ${row.points}点` : dur;
}

const cardTypeColumns: DataTableColumns<CardTypeStatRow> = [
  {
    title: '卡种名称',
    key: 'name',
    ellipsis: { tooltip: true },
    render: (row) =>
      h('div', { class: 'ct-name-cell' }, [
        h('span', { class: 'ct-name-main truncate' }, row.name),
        h('span', { class: 'ct-name-spec muted mono' }, cardTypeSpecText(row)),
        !row.enabled ? h(NTag, { size: 'tiny', bordered: false, type: 'default' }, () => '停用') : null,
      ]),
  },
  {
    title: '使用中',
    key: 'active',
    width: 62,
    render: (row) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, String(row.active)),
  },
  {
    title: '剩余可用',
    key: 'unused',
    width: 72,
    render: (row) => {
      const cls = row.total > 0 && row.unused === 0 ? 'text-warning' : row.unused > 0 ? 'text-primary' : 'muted';
      return h('span', { class: `mono ${cls}`, style: 'font-size:12.5px;font-weight:600;' }, String(row.unused));
    },
  },
  {
    title: '消耗进度',
    key: 'progress',
    width: 116,
    render: (row) => {
      if (row.total === 0) {
        return h('span', { class: 'muted', style: 'font-size:12px;' }, '暂无制卡');
      }
      const consumed = row.total - row.unused;
      const pct = Math.round((consumed / row.total) * 100);
      return h('div', { class: 'ct-bar-wrap' }, [
        h('div', { class: 'ct-bar-track' }, [
          h('div', {
            class: 'ct-bar-fill',
            style: {
              width: `${pct}%`,
              backgroundColor: pct >= 90 ? 'var(--yq-warning)' : 'var(--yq-primary)',
            },
          }),
        ]),
        h('span', { class: 'mono muted', style: 'font-size:11.5px;width:30px;text-align:right;flex-shrink:0;' }, `${pct}%`),
      ]);
    },
  },
  {
    title: '总计',
    key: 'total',
    width: 54,
    align: 'right',
    render: (row) => h('span', { class: 'mono', style: 'font-size:12.5px;font-weight:500;' }, String(row.total)),
  },
];
</script>

<template>
  <n-scrollbar
    :style="store.isMobile ? 'height: auto;' : 'height: 100%;'"
    :content-style="store.isMobile
      ? 'display: flex; flex-direction: column; gap: 12px;'
      : 'height: 100%; min-height: 740px; display: flex; flex-direction: column; gap: 14px;'"
  >
    <!-- 顶部页头 -->
    <div class="page-head">
      <div>
        <h1 class="page-head-title">运行概览</h1>
        <p class="page-head-sub">
          实时掌握在线设备、卡密库存消耗与近期安全动态
          <template v-if="store.activeApp?.latest_version">
            · 最新客户端版本 <span class="mono">v{{ store.activeApp.latest_version }}</span>
          </template>
        </p>
      </div>
      <div class="toolbar-group">
        <n-button v-if="store.activeApp" secondary @click="sdkModalOpen = true">
          <template #icon><n-icon :size="14"><Code2 /></n-icon></template>
          SDK 接入
        </n-button>
        <n-button secondary :loading="loading" @click="load">
          <template #icon><n-icon :size="14"><RefreshCw /></n-icon></template>
          刷新
        </n-button>
        <n-button v-if="authStore.hasPerm('cards:read')" type="primary" @click="router.push('/cards')">
          <template #icon><n-icon :size="14"><Plus /></n-icon></template>
          {{ authStore.hasPerm('cards:generate') ? '管理卡密' : '查看卡密' }}
        </n-button>
      </div>
    </div>

    <!-- 0 应用引导态 -->
    <n-card v-if="store.apps.length === 0 && !loading" bordered style="flex: 1; display: flex; align-items: center; justify-content: center;">
      <n-empty description="尚未创建应用，请先创建第一个应用开始发卡与授权管理">
        <template #extra>
          <n-button v-if="authStore.hasPerm('apps:write')" type="primary" @click="router.push('/apps')">前往创建第一个应用</n-button>
        </template>
      </n-empty>
    </n-card>

    <!-- 首次骨架屏（与正式网格严格同轴） -->
    <template v-else-if="!data">
      <div class="grid-4-col">
        <n-card v-for="i in 4" :key="i" bordered class="kpi-card">
          <n-skeleton text style="width: 42%;" />
          <n-skeleton text style="width: 48%; height: 24px;" />
          <n-skeleton text style="width: 68%;" />
        </n-card>
      </div>
      <div class="grid-2-col dash-chart-row">
        <n-card bordered class="eq-card"><n-skeleton height="100%" /></n-card>
        <n-card bordered class="eq-card"><n-skeleton height="100%" /></n-card>
      </div>
      <div class="grid-2-col dash-bottom-row">
        <n-card bordered class="eq-card"><n-skeleton height="100%" /></n-card>
        <n-card bordered class="eq-card"><n-skeleton height="100%" /></n-card>
      </div>
    </template>

    <template v-else>
      <!-- 1. 严格 4 列 102px 洁净 KPI 卡（中缝 50% 与下方两行 0px 贯通对齐） -->
      <div class="grid-4-col">
        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>当前在线设备</span>
            <span class="kpi-icon-badge is-primary">
              <n-icon :size="14"><Radio /></n-icon>
            </span>
          </div>
          <div class="kpi-value">{{ data.totals.online }}</div>
          <div class="kpi-sub">
            正式卡 {{ data.totals.online_card }} · 免费试用 {{ data.totals.online_trial }}
          </div>
        </n-card>

        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>今日新增激活</span>
            <span class="kpi-icon-badge is-success">
              <n-icon :size="14"><Activity /></n-icon>
            </span>
          </div>
          <div class="kpi-value">{{ data.totals.today_activations }}</div>
          <div class="kpi-sub">
            今日登录 {{ data.totals.today_logins }} 次 · 使用中 {{ data.totals.active }} 张
          </div>
        </n-card>

        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>卡密总库存</span>
            <span class="kpi-icon-badge">
              <n-icon :size="14"><KeyRound /></n-icon>
            </span>
          </div>
          <div class="kpi-value">{{ data.totals.cards }}</div>
          <div class="kpi-sub">
            可用 {{ data.totals.unused }} · 使用中 {{ data.totals.active }} · 异常 {{ data.totals.frozen + data.totals.banned }}
          </div>
        </n-card>

        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>今日风控拦截</span>
            <span class="kpi-icon-badge" :class="data.totals.risk_today > 0 ? 'is-danger' : 'is-success'">
              <n-icon :size="14"><ShieldCheck /></n-icon>
            </span>
          </div>
          <div class="kpi-value" :class="data.totals.risk_today > 0 ? 'text-danger' : ''">{{ data.totals.risk_today }}</div>
          <div class="kpi-sub">
            近 7 日 {{ data.totals.risk_7d }} 次 · 完整性：{{ integrityMeta.text }}
          </div>
        </n-card>
      </div>

      <!-- 2. 严格 2:2（50% 中轴）影青 ECharts 图表双栏 -->
      <div class="grid-2-col dash-chart-row">
        <n-card title="近 7 日活跃趋势" bordered class="eq-card">
          <template #header-extra>
            <span class="muted" style="font-size: 12px;">按日统计登录与激活</span>
          </template>
          <EChartBox :option="trendOption" height="168px" />
        </n-card>

        <n-card title="卡密状态分布" bordered class="eq-card">
          <template #header-extra>
            <span class="mono muted" style="font-size: 12px;">总计 {{ data.totals.cards }} 张</span>
          </template>
          <div class="donut-wrap">
            <div class="donut-chart-area">
              <EChartBox :option="donutOption" height="100%" />
              <div class="donut-center">
                <div class="donut-total mono">{{ data.totals.cards }}</div>
                <div class="donut-label">卡密总量</div>
              </div>
            </div>
            <div class="donut-legend">
              <div v-for="item in statusLegend" :key="item.label" class="donut-legend-row">
                <span class="flex-row" style="gap: 8px; min-width: 0;">
                  <span class="legend-dot" :style="{ backgroundColor: item.color }" />
                  <span class="text-secondary truncate">{{ item.label }}</span>
                </span>
                <span class="mono" style="flex-shrink: 0;">
                  <strong>{{ item.value }}</strong>
                  <span class="muted" style="margin-left: 5px; font-size: 11.5px;">{{ item.pct }}%</span>
                </span>
              </div>
            </div>
          </div>
        </n-card>
      </div>

      <!-- 3. 严格 2:2（50% 中轴）底部双表等高卡片（左：最近操作记录｜右：各卡种库存与消耗） -->
      <div class="grid-2-col dash-bottom-row">
        <n-card title="最近操作记录" bordered class="eq-card eq-card-flush">
          <template #header-extra>
            <n-button text size="small" type="primary" @click="router.push('/logs')">
              日志中心
              <template #icon><n-icon :size="13"><ArrowRight /></n-icon></template>
            </n-button>
          </template>
          <div v-if="store.isMobile" class="sf-mobile-list">
            <div
              v-for="row in data.recent_logs"
              :key="row.id"
              class="sf-mobile-item is-tap"
              @click="detailRow = row"
            >
              <div class="sf-mobile-top">
                <n-tag
                  size="small"
                  :bordered="false"
                  :type="isRiskDisposed(row) ? 'default' : auditActionTagType(row.action)"
                >
                  {{ auditActionLabel(row.action) }}
                </n-tag>
                <span class="mono muted" style="font-size: 11.5px;">{{ fmtTime(row.created_at) }}</span>
              </div>
              <div class="sf-mobile-meta">
                <span style="font-weight: 500; color: var(--yq-ink);">{{ row.operator_name || '客户端' }}</span>
                <span class="mono truncate" style="max-width: 220px;">{{ auditTargetSummary(row) }}</span>
              </div>
            </div>
            <div v-if="data.recent_logs.length === 0" class="sf-mobile-empty">暂无最近操作记录</div>
          </div>
          <n-data-table
            v-else
            :columns="logColumns"
            :data="data.recent_logs"
            :row-key="(r: AuditRow) => r.id"
            :row-props="logRowProps"
            :bordered="false"
            size="small"
            flex-height
            style="flex: 1; min-height: 0;"
          />
          <template #footer>
            <div class="flex-between" style="font-size: 12px;">
              <span class="muted">展示最近 {{ data.recent_logs.length }} 条记录（点击行看详情）</span>
              <span :class="data.totals.expiring_7d > 0 ? 'text-warning' : 'muted'" class="mono">
                7 日内到期 {{ data.totals.expiring_7d }} 张
              </span>
            </div>
          </template>
        </n-card>

        <n-card title="各卡种库存与消耗" bordered class="eq-card eq-card-flush">
          <template #header-extra>
            <n-button text size="small" type="primary" @click="router.push('/card-types')">
              管理卡种
              <template #icon><n-icon :size="13"><ArrowRight /></n-icon></template>
            </n-button>
          </template>
          <div v-if="store.isMobile && data.card_type_stats.length > 0" class="sf-mobile-list">
            <div v-for="ct in data.card_type_stats" :key="ct.id" class="sf-mobile-item">
              <div class="sf-mobile-top">
                <div style="min-width: 0; flex: 1;">
                  <div class="sf-mobile-title">{{ ct.name }}</div>
                  <div class="mono muted" style="font-size: 11.5px; margin-top: 1px;">{{ cardTypeSpecText(ct) }}</div>
                </div>
                <span class="mono" style="font-size: 12px; flex-shrink: 0;">
                  余 <strong class="text-primary">{{ ct.unused }}</strong> / {{ ct.total }}
                </span>
              </div>
              <div v-if="ct.total > 0" class="ct-bar-wrap">
                <div class="ct-bar-track">
                  <div
                    class="ct-bar-fill"
                    :style="{
                      width: `${Math.round(((ct.total - ct.unused) / ct.total) * 100)}%`,
                      backgroundColor: Math.round(((ct.total - ct.unused) / ct.total) * 100) >= 90 ? 'var(--yq-warning)' : 'var(--yq-primary)',
                    }"
                  />
                </div>
                <span class="mono muted" style="font-size: 11.5px; width: 32px; text-align: right; flex-shrink: 0;">
                  {{ Math.round(((ct.total - ct.unused) / ct.total) * 100) }}%
                </span>
              </div>
              <div v-else class="muted" style="font-size: 11.5px;">暂无制卡</div>
            </div>
          </div>
          <n-data-table
            v-else-if="data.card_type_stats.length > 0"
            :columns="cardTypeColumns"
            :data="data.card_type_stats"
            :row-key="(r: CardTypeStatRow) => r.id"
            :bordered="false"
            size="small"
            flex-height
            style="flex: 1; min-height: 0;"
          />
          <div v-else class="empty-table-wrap">
            <n-empty size="small" description="暂未配置卡种规则">
              <template #extra>
                <n-button v-if="authStore.hasPerm('card_types:write')" size="small" secondary @click="router.push('/card-types')">前往创建卡种</n-button>
              </template>
            </n-empty>
          </div>
          <template #footer>
            <div class="flex-between" style="font-size: 12px;">
              <span class="muted">共 <strong class="mono" style="color: var(--yq-ink);">{{ data.card_type_stats.length }}</strong> 个卡种规则</span>
              <span class="mono muted">剩余可用 {{ data.totals.unused }} 张</span>
            </div>
          </template>
        </n-card>
      </div>
    </template>

    <!-- 按需弹出的 C++ SDK 快速接入弹窗（不占用日常概览首页空间） -->
    <n-modal
      v-model:show="sdkModalOpen"
      preset="card"
      title="C++ SDK 快速接入"
      style="width: 620px; max-width: 94vw;"
    >
      <template v-if="store.activeApp && sdkSnippet">
        <div class="sdk-modal-grid">
          <div class="spec-cell">
            <div class="spec-cell-label">应用标识 (AppID)</div>
            <div class="spec-cell-val mono">{{ store.activeApp.app_id }}</div>
          </div>
          <div class="spec-cell">
            <div class="spec-cell-label">验签算法</div>
            <div class="spec-cell-val mono">ECDSA P-256</div>
          </div>
          <div class="spec-cell">
            <div class="spec-cell-label">心跳周期</div>
            <div class="spec-cell-val mono">{{ store.activeApp.heartbeat_interval ?? 30 }}s</div>
          </div>
          <div class="spec-cell">
            <div class="spec-cell-label">完整性校验</div>
            <div class="spec-cell-val" :class="integrityMeta.cls">{{ integrityMeta.text }}</div>
          </div>
        </div>

        <div class="flex-between" style="margin: 14px 0 6px;">
          <span class="muted" style="font-size: 12px;">客户端配置常量（C / C++ 单头文件即插即用）</span>
          <CopyBtn
            :text="sdkSnippet"
            button-text="复制代码"
            label="已复制 C SDK 配置代码"
            size="small"
            secondary
          />
        </div>
        <pre class="code-box" style="margin: 0;">{{ sdkSnippet }}</pre>
      </template>

      <template #footer>
        <div class="flex-between">
          <CopyBtn
            v-if="store.activeApp"
            :text="store.activeApp.sign_pub"
            button-text="复制验签公钥"
            label="已复制 ECDSA P-256 公钥"
            size="small"
            secondary
          />
          <n-button text size="small" type="primary" @click="sdkModalOpen = false; router.push('/cloud')">
            前往云端配置
            <template #icon><n-icon :size="13"><ArrowRight /></n-icon></template>
          </n-button>
        </div>
      </template>
    </n-modal>

    <AuditDetailDrawer v-model:show="detailOpen" :row="detailRow" @updated="onHashAdded" />
  </n-scrollbar>
</template>

<style scoped>
.dash-chart-row {
  height: 242px;
  flex-shrink: 0;
}

.dash-bottom-row {
  flex: 1;
  min-height: 310px;
}

/* 卡密状态分布：紧凑水平排版，宽屏居中不拉散、窄屏自动微缩不截断 */
.donut-wrap {
  flex: 1;
  min-height: 0;
  width: 100%;
  max-width: 440px;
  margin: 0 auto;
  display: grid;
  grid-template-columns: 152px minmax(0, 1fr);
  align-items: center;
  gap: 28px;
}

.donut-chart-area {
  position: relative;
  width: 152px;
  height: 152px;
  justify-self: center;
}

.donut-center {
  position: absolute;
  inset: 0;
  display: flex;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  pointer-events: none;
}

.donut-total {
  font-size: 21px;
  font-weight: 600;
  color: var(--yq-ink);
  line-height: 1.1;
}

.donut-label {
  font-size: 11.5px;
  color: var(--yq-ink-3);
  margin-top: 3px;
}

.donut-legend {
  display: flex;
  flex-direction: column;
  gap: 10px;
  font-size: 13px;
  min-width: 0;
}

.donut-legend-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}

.legend-dot {
  width: 8px;
  height: 8px;
  border-radius: 50%;
  flex-shrink: 0;
}

/* 卡种库存表格内部样式 */
.empty-table-wrap {
  flex: 1;
  display: flex;
  align-items: center;
  justify-content: center;
  padding: 24px;
}

:deep(.ct-name-cell) {
  display: flex;
  flex-direction: column;
  align-items: flex-start;
  gap: 1px;
  min-width: 0;
  line-height: 1.3;
}

:deep(.ct-name-main) {
  font-weight: 500;
  color: var(--yq-ink);
  max-width: 100%;
}

:deep(.ct-name-spec) {
  font-size: 11px;
  max-width: 100%;
}

:deep(.ct-bar-wrap) {
  display: flex;
  align-items: center;
  gap: 8px;
}

:deep(.ct-bar-track) {
  flex: 1;
  height: 5px;
  border-radius: 999px;
  background-color: var(--yq-divider);
  overflow: hidden;
}

:deep(.ct-bar-fill) {
  height: 100%;
  border-radius: 999px;
  transition: width 240ms ease;
}

.sdk-modal-grid {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 10px;
}

@media (max-width: 1320px) {
  .donut-wrap {
    grid-template-columns: 136px minmax(0, 1fr);
    gap: 18px;
  }
  .donut-chart-area {
    width: 136px;
    height: 136px;
  }
}

@media (max-width: 1024px) {
  .dash-chart-row {
    height: auto;
  }
  .dash-bottom-row {
    min-height: 0;
  }
}

@media (max-width: 640px) {
  .donut-wrap {
    grid-template-columns: 118px minmax(0, 1fr);
    gap: 14px;
  }
  .donut-chart-area {
    width: 118px;
    height: 118px;
  }
  .donut-total {
    font-size: 18px;
  }
  .donut-legend {
    gap: 7px;
    font-size: 12px;
  }
}
</style>

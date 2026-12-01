<script setup lang="ts">
import { computed, h, onMounted, ref, watch } from 'vue';
import { useRouter } from 'vue-router';
import {
  NCard,
  NGrid,
  NGridItem,
  NButton,
  NIcon,
  NTag,
  NDataTable,
  NEmpty,
  NSkeleton,
  NScrollbar,
  NTooltip,
  type DataTableColumns,
} from 'naive-ui';
import type { EChartsCoreOption } from 'echarts/core';
import { Radio, Activity, KeyRound, ShieldCheck, Plus, RefreshCw, ArrowRight } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { buildCppSnippet, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import type { NaiveTagType } from '@/theme/yingqing';
import EChartBox from '@/components/EChartBox.vue';
import CopyBtn from '@/components/CopyBtn.vue';

interface AuditRow {
  id: number;
  action: string;
  app_id: string | null;
  card_key: string | null;
  ip: string | null;
  operator_name: string;
  created_at: number;
}

const router = useRouter();
const store = useAppStore();
const loading = ref(false);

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
    today_activations: number;
    agents: number;
    risk_today: number;
  };
  trend: Array<{ date: string; activations: number; logins: number }>;
  recent_logs: AuditRow[];
} | null>(null);

async function load() {
  loading.value = true;
  try {
    const q = store.activeAppId ? `?app_id=${encodeURIComponent(store.activeAppId)}` : '';
    data.value = await adminApi.get(`/dashboard${q}`);
  } finally {
    loading.value = false;
  }
}

watch(() => store.activeAppId, load);
onMounted(load);

const sdkSnippet = computed(() => {
  const app = store.activeApp;
  if (!app) return '';
  return buildCppSnippet(store.siteUrl || window.location.origin, app.app_id, app.sign_pub);
});

const trendOption = computed<EChartsCoreOption>(() => {
  const trend = data.value?.trend ?? [];
  const isDark = store.dark;
  const primary = isDark ? '#5BB8C9' : '#2B7A8C';
  const secondary = isDark ? '#63E2B7' : '#6A9EA9';
  const axisColor = isDark ? 'rgba(255,255,255,0.38)' : '#8795A1';
  const splitColor = isDark ? 'rgba(255,255,255,0.06)' : '#EDF2F4';
  const tipBg = isDark ? '#1E1E24' : '#FFFFFF';
  const tipBorder = isDark ? 'rgba(255,255,255,0.12)' : '#E5ECEF';
  const tipText = isDark ? 'rgba(255,255,255,0.9)' : '#1F2933';

  return {
    tooltip: {
      trigger: 'axis',
      backgroundColor: tipBg,
      borderColor: tipBorder,
      borderWidth: 1,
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
      axisLabel: { color: axisColor, fontSize: 11, fontFamily: 'JetBrains Mono Variable, monospace' },
    },
    yAxis: {
      type: 'value',
      min: 0,
      minInterval: 1,
      splitLine: { lineStyle: { color: splitColor, type: 'dashed' } },
      axisLabel: { color: axisColor, fontSize: 11, fontFamily: 'JetBrains Mono Variable, monospace' },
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
        lineStyle: { width: 2, color: primary },
        itemStyle: { color: primary },
        areaStyle: {
          color: {
            type: 'linear',
            x: 0,
            y: 0,
            x2: 0,
            y2: 1,
            colorStops: [
              { offset: 0, color: isDark ? 'rgba(91,184,201,0.22)' : 'rgba(43,122,140,0.14)' },
              { offset: 1, color: isDark ? 'rgba(91,184,201,0.0)' : 'rgba(43,122,140,0.0)' },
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
        lineStyle: { width: 1.75, type: 'dashed', color: secondary },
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
    { label: '使用中', value: t.active, pct: Math.round((t.active / total) * 100), color: isDark ? '#5BB8C9' : '#2B7A8C' },
    { label: '未使用', value: t.unused, pct: Math.round((t.unused / total) * 100), color: isDark ? '#3F4B53' : '#CBD7DC' },
    { label: '已冻结', value: t.frozen, pct: Math.round((t.frozen / total) * 100), color: isDark ? '#F2C97D' : '#D97706' },
    { label: '封禁 / 到期', value: t.banned + t.expired, pct: Math.round(((t.banned + t.expired) / total) * 100), color: isDark ? '#E88080' : '#D03050' },
  ];
});

const donutOption = computed<EChartsCoreOption>(() => {
  const isDark = store.dark;
  const t = data.value?.totals;
  const hasData = (t?.cards ?? 0) > 0;
  const seriesData = hasData
    ? statusLegend.value.filter((i) => i.value > 0).map((i) => ({ name: i.label, value: i.value, itemStyle: { color: i.color } }))
    : [{ name: '暂无卡密', value: 1, itemStyle: { color: isDark ? '#2B2F36' : '#E5ECEF' } }];

  return {
    tooltip: {
      show: hasData,
      trigger: 'item',
      confine: true,
      backgroundColor: isDark ? '#1E1E24' : '#FFFFFF',
      borderColor: isDark ? 'rgba(255,255,255,0.12)' : '#E5ECEF',
      borderWidth: 1,
      textStyle: { color: isDark ? 'rgba(255,255,255,0.9)' : '#1F2933', fontSize: 12 },
      formatter: '{b}：{c} 张 ({d}%)',
    },
    series: [
      {
        type: 'pie',
        radius: ['67%', '86%'],
        center: ['50%', '50%'],
        avoidLabelOverlap: false,
        label: { show: false },
        labelLine: { show: false },
        data: seriesData,
      },
    ],
  };
});

function actionTagType(action: string): NaiveTagType {
  if (
    action.includes('fail') ||
    action.includes('deny') ||
    action.includes('err') ||
    action.includes('ban') ||
    action.includes('risk') ||
    action.includes('report') ||
    action.includes('kick')
  ) {
    return 'error';
  }
  if (action.includes('freeze') || action.includes('unbind')) return 'warning';
  if (action.includes('login') || action.includes('activate')) return 'success';
  if (action.includes('create') || action.includes('generate')) return 'info';
  return 'default';
}

const logColumns: DataTableColumns<AuditRow> = [
  {
    title: '操作人',
    key: 'operator_name',
    width: 96,
    ellipsis: { tooltip: true },
    render: (row) => h('span', { style: 'font-weight:500;' }, row.operator_name || '客户端'),
  },
  {
    title: '操作类型',
    key: 'action',
    width: 174,
    render: (row) => h(NTag, { size: 'small', bordered: false, type: actionTagType(row.action) }, () => row.action),
  },
  {
    title: '目标 / 卡密',
    key: 'card_key',
    ellipsis: { tooltip: true },
    render: (row) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, row.card_key || row.app_id || '—'),
  },
  {
    title: '时间',
    key: 'created_at',
    width: 146,
    align: 'right',
    render: (row) => h('span', { class: 'mono muted', style: 'font-size:12px;' }, fmtTime(row.created_at)),
  },
];
</script>

<template>
  <NScrollbar style="height: 100%;" content-style="height: 100%; min-height: 760px; display: flex; flex-direction: column; gap: 14px;">
    <!-- 顶部页头 -->
    <div class="page-head">
      <div>
        <h1 class="page-head-title">概览</h1>
        <p class="page-head-sub">
          当前应用：<strong style="color: var(--yq-ink); font-weight: 500;">{{ store.activeApp?.name || '全部应用' }}</strong>
          <span v-if="store.activeApp" class="mono" style="margin-left: 6px;">({{ store.activeApp.app_id }})</span>
        </p>
      </div>
      <div class="toolbar-group">
        <NButton secondary :loading="loading" @click="load">
          <template #icon><NIcon :size="15"><RefreshCw /></NIcon></template>
          刷新
        </NButton>
        <NTooltip :disabled="store.canWrite">
          <template #trigger>
            <NButton type="primary" :disabled="!store.canWrite" @click="router.push('/cards')">
              <template #icon><NIcon :size="15"><Plus /></NIcon></template>
              管理卡密
            </NButton>
          </template>
          当前为只读观察者账号，无写操作权限
        </NTooltip>
      </div>
    </div>

    <!-- 0 应用引导态 -->
    <NCard v-if="store.apps.length === 0 && !loading" bordered style="flex: 1; display: flex; align-items: center; justify-content: center;">
      <NEmpty description="尚未创建应用，请先创建应用以生成独立 ECDSA P-256 验签密钥">
        <template #extra>
          <NButton type="primary" @click="router.push('/apps')">前往创建第一个应用</NButton>
        </template>
      </NEmpty>
    </NCard>

    <!-- 首次骨架屏 -->
    <template v-else-if="!data">
      <NGrid cols="1 s:2 l:4" responsive="screen" :x-gap="14" :y-gap="14">
        <NGridItem v-for="i in 4" :key="i">
          <NCard bordered class="kpi-card">
            <NSkeleton text style="width: 40%;" />
            <NSkeleton text style="width: 50%; height: 26px;" />
            <NSkeleton text style="width: 65%;" />
          </NCard>
        </NGridItem>
      </NGrid>
      <NGrid cols="1 l:24" responsive="screen" :x-gap="14" :y-gap="14">
        <NGridItem span="1 l:16"><NCard bordered style="height: 316px;"><NSkeleton height="100%" /></NCard></NGridItem>
        <NGridItem span="1 l:8"><NCard bordered style="height: 316px;"><NSkeleton height="100%" /></NCard></NGridItem>
      </NGrid>
    </template>

    <template v-else>
      <!-- 1. 严格 6+6+6+6 等高 112px 洁净 KPI 卡 -->
      <NGrid cols="1 s:2 l:4" responsive="screen" :x-gap="14" :y-gap="14">
        <NGridItem>
          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>当前在线设备</span>
              <NIcon :size="16" class="text-primary"><Radio /></NIcon>
            </div>
            <div class="kpi-value">{{ data.totals.online }}</div>
            <div class="kpi-sub">
              心跳周期 {{ store.activeApp?.heartbeat_interval ?? 30 }}s · SQLite 持久会话
            </div>
          </NCard>
        </NGridItem>

        <NGridItem>
          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>今日新增激活</span>
              <NIcon :size="16" class="muted"><Activity /></NIcon>
            </div>
            <div class="kpi-value">{{ data.totals.today_activations }}</div>
            <div class="kpi-sub">有效使用中 {{ data.totals.active }} 张</div>
          </NCard>
        </NGridItem>

        <NGridItem>
          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>卡密总库存</span>
              <NIcon :size="16" class="muted"><KeyRound /></NIcon>
            </div>
            <div class="kpi-value">{{ data.totals.cards }}</div>
            <div class="kpi-sub">未用 {{ data.totals.unused }} · 封禁 {{ data.totals.banned }} · 代理 {{ data.totals.agents }}</div>
          </NCard>
        </NGridItem>

        <NGridItem>
          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>今日风控拦截</span>
              <NIcon :size="16" :class="data.totals.risk_today > 0 ? 'text-danger' : 'muted'"><ShieldCheck /></NIcon>
            </div>
            <div class="kpi-value" :class="data.totals.risk_today > 0 ? 'text-danger' : ''">{{ data.totals.risk_today }}</div>
            <div class="kpi-sub">
              白名单模式：{{ store.activeApp?.integrity_mode === 'enforce' ? '严格拦截' : store.activeApp?.integrity_mode === 'log' ? '仅记录' : '未开启' }}
            </div>
          </NCard>
        </NGridItem>
      </NGrid>

      <!-- 2. 16:8 影青 ECharts 图表双栏（等高 286px，贴合单屏） -->
      <NGrid cols="1 l:24" responsive="screen" :x-gap="14" :y-gap="14" style="flex-shrink: 0;">
        <NGridItem span="1 l:16">
          <NCard title="近 7 日活跃趋势" bordered class="eq-card" style="height: 286px;">
            <template #header-extra>
              <span class="muted" style="font-size: 12px;">按日统计登录与激活</span>
            </template>
            <EChartBox :option="trendOption" height="206px" />
          </NCard>
        </NGridItem>

        <NGridItem span="1 l:8">
          <NCard title="卡密状态分布" bordered class="eq-card" style="height: 286px;">
            <template #header-extra>
              <span class="mono muted" style="font-size: 12px;">总计 {{ data.totals.cards }}</span>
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
          </NCard>
        </NGridItem>
      </NGrid>

      <!-- 3. 14:10 底部等高三段式卡片（撑满剩余一屏，卡片内部独立滚动） -->
      <div class="dash-bottom-row">
        <NCard title="最近操作记录" bordered class="eq-card" style="min-height: 0;">
          <template #header-extra>
            <NButton text size="small" type="primary" @click="router.push('/security')">
              全部日志
              <template #icon><NIcon :size="13"><ArrowRight /></NIcon></template>
            </NButton>
          </template>
          <div style="flex: 1; min-height: 0; margin: -16px -18px; display: flex; flex-direction: column;">
            <NDataTable
              :columns="logColumns"
              :data="data.recent_logs"
              :bordered="false"
              size="small"
              flex-height
              style="flex: 1; min-height: 0;"
            />
          </div>
          <template #footer>
            <div class="flex-between" style="font-size: 12px;">
              <span class="muted">全链路关键操作均写入 SQLite 审计日志</span>
              <span class="mono muted">v{{ data.version }}</span>
            </div>
          </template>
        </NCard>

        <NCard title="C++ SDK 极简接入" bordered class="eq-card" style="min-height: 0;">
          <template #header-extra>
            <CopyBtn
              v-if="sdkSnippet"
              :text="sdkSnippet"
              button-text="复制代码"
              label="已复制 C SDK 配置代码"
              size="small"
              secondary
            />
          </template>
          <div style="flex: 1; min-height: 0; display: flex; flex-direction: column;">
            <pre v-if="sdkSnippet" class="code-box" style="margin: 0; flex: 1; overflow: auto;">{{ sdkSnippet }}</pre>
            <NEmpty v-else size="small" description="选择应用后自动生成对接配置" />
          </div>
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
              <span v-else class="muted" style="font-size: 12px;">ECDSA P-256</span>
              <NButton text size="small" type="primary" @click="router.push('/cloud')">
                云端配置
                <template #icon><NIcon :size="13"><ArrowRight /></NIcon></template>
              </NButton>
            </div>
          </template>
        </NCard>
      </div>
    </template>
  </NScrollbar>
</template>

<style scoped>
.donut-wrap {
  flex: 1;
  min-height: 0;
  display: grid;
  grid-template-columns: 164px minmax(0, 1fr);
  align-items: center;
  gap: 18px;
}

.donut-chart-area {
  position: relative;
  width: 164px;
  height: 164px;
  justify-self: center;
}

.dash-bottom-row {
  flex: 1;
  min-height: 220px;
  display: grid;
  grid-template-columns: 14fr 10fr;
  gap: 14px;
}

@media (max-width: 1320px) {
  .donut-wrap {
    grid-template-columns: 144px minmax(0, 1fr);
    gap: 12px;
  }
  .donut-chart-area {
    width: 144px;
    height: 144px;
  }
}

@media (max-width: 1024px) {
  .dash-bottom-row {
    grid-template-columns: 1fr;
  }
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
  font-size: 22px;
  font-weight: 600;
  color: var(--yq-ink);
  line-height: 1.1;
}

.donut-label {
  font-size: 11.5px;
  color: var(--yq-ink-3);
  margin-top: 4px;
}

.donut-legend {
  display: flex;
  flex-direction: column;
  gap: 11px;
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
</style>

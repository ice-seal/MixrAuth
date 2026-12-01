<script setup lang="ts">
import { computed, h, onMounted, ref, watch } from 'vue';
import { useRouter } from 'vue-router';
import {
  NCard,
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

const integrityMeta = computed(() => {
  const mode = store.activeApp?.integrity_mode;
  if (mode === 'enforce') return { text: '严格拦截', cls: 'text-success' };
  if (mode === 'log') return { text: '仅记录', cls: 'text-warning' };
  return { text: '未开启', cls: 'muted' };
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
  <NScrollbar style="height: 100%;" content-style="height: 100%; min-height: 812px; display: flex; flex-direction: column; gap: 14px;">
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

    <!-- 首次骨架屏（与正式网格严格同轴） -->
    <template v-else-if="!data">
      <div class="dash-kpi-grid">
        <NCard v-for="i in 4" :key="i" bordered class="kpi-card">
          <NSkeleton text style="width: 42%;" />
          <NSkeleton text style="width: 48%; height: 24px;" />
          <NSkeleton text style="width: 68%;" />
        </NCard>
      </div>
      <div class="dash-split-16-8 dash-chart-row">
        <NCard bordered class="eq-card"><NSkeleton height="100%" /></NCard>
        <NCard bordered class="eq-card"><NSkeleton height="100%" /></NCard>
      </div>
      <div class="dash-split-16-8 dash-bottom-row">
        <NCard bordered class="eq-card"><NSkeleton height="100%" /></NCard>
        <NCard bordered class="eq-card"><NSkeleton height="100%" /></NCard>
      </div>
    </template>

    <template v-else>
      <!-- 1. 严格 4 等分 102px 洁净 KPI 卡 -->
      <div class="dash-kpi-grid">
        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>当前在线设备</span>
            <span class="kpi-icon-badge is-primary">
              <NIcon :size="14"><Radio /></NIcon>
            </span>
          </div>
          <div class="kpi-value">{{ data.totals.online }}</div>
          <div class="kpi-sub">
            心跳周期 {{ store.activeApp?.heartbeat_interval ?? 30 }}s · SQLite 持久会话
          </div>
        </NCard>

        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>今日新增激活</span>
            <span class="kpi-icon-badge">
              <NIcon :size="14"><Activity /></NIcon>
            </span>
          </div>
          <div class="kpi-value">{{ data.totals.today_activations }}</div>
          <div class="kpi-sub">有效使用中 {{ data.totals.active }} 张</div>
        </NCard>

        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>卡密总库存</span>
            <span class="kpi-icon-badge">
              <NIcon :size="14"><KeyRound /></NIcon>
            </span>
          </div>
          <div class="kpi-value">{{ data.totals.cards }}</div>
          <div class="kpi-sub">未用 {{ data.totals.unused }} · 封禁 {{ data.totals.banned }} · 代理 {{ data.totals.agents }}</div>
        </NCard>

        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>今日风控拦截</span>
            <span class="kpi-icon-badge" :class="data.totals.risk_today > 0 ? 'is-danger' : ''">
              <NIcon :size="14"><ShieldCheck /></NIcon>
            </span>
          </div>
          <div class="kpi-value" :class="data.totals.risk_today > 0 ? 'text-danger' : ''">{{ data.totals.risk_today }}</div>
          <div class="kpi-sub">白名单模式：{{ integrityMeta.text }}</div>
        </NCard>
      </div>

      <!-- 2. 严格 16:8 影青 ECharts 图表双栏（与第 3 行共用同一条 66.7% 垂直中缝） -->
      <div class="dash-split-16-8 dash-chart-row">
        <NCard title="近 7 日活跃趋势" bordered class="eq-card">
          <template #header-extra>
            <span class="muted" style="font-size: 12px;">按日统计登录与激活</span>
          </template>
          <EChartBox :option="trendOption" height="168px" />
        </NCard>

        <NCard title="卡密状态分布" bordered class="eq-card">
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
      </div>

      <!-- 3. 严格 16:8 底部等高三段式卡片（同轴贯通 + 等高底栏 + 卡片内部独立滚动） -->
      <div class="dash-split-16-8 dash-bottom-row">
        <NCard title="最近操作记录" bordered class="eq-card eq-card-flush">
          <template #header-extra>
            <NButton text size="small" type="primary" @click="router.push('/security')">
              全部日志
              <template #icon><NIcon :size="13"><ArrowRight /></NIcon></template>
            </NButton>
          </template>
          <NDataTable
            :columns="logColumns"
            :data="data.recent_logs"
            :bordered="false"
            size="small"
            flex-height
            style="flex: 1; min-height: 0;"
          />
          <template #footer>
            <div class="flex-between" style="font-size: 12px;">
              <span class="muted">全链路关键操作均写入 SQLite 审计日志</span>
              <span class="mono muted">v{{ data.version }}</span>
            </div>
          </template>
        </NCard>

        <NCard title="C++ SDK 极简接入" bordered class="eq-card">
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

          <div v-if="store.activeApp && sdkSnippet" class="sdk-body">
            <!-- 2×2 核心接入参数速查 -->
            <div class="sdk-meta-grid">
              <div class="sdk-meta-cell">
                <span class="sdk-meta-label">应用标识 (AppID)</span>
                <span class="sdk-meta-val mono" :title="store.activeApp.app_id">{{ store.activeApp.app_id }}</span>
              </div>
              <div class="sdk-meta-cell">
                <span class="sdk-meta-label">验签算法</span>
                <span class="sdk-meta-val mono">ECDSA P-256</span>
              </div>
              <div class="sdk-meta-cell">
                <span class="sdk-meta-label">心跳周期</span>
                <span class="sdk-meta-val mono">{{ store.activeApp.heartbeat_interval ?? 30 }}s · 自动保活</span>
              </div>
              <div class="sdk-meta-cell">
                <span class="sdk-meta-label">完整性校验</span>
                <span class="sdk-meta-val" :class="integrityMeta.cls">{{ integrityMeta.text }}</span>
              </div>
            </div>

            <!-- 紧凑 5 行代码区（自然高度不硬撑留白） -->
            <div class="sdk-code-block">
              <div class="sdk-code-head">
                <span>客户端配置常量 (C / C++)</span>
                <span class="mono">5 行即插即用</span>
              </div>
              <pre class="code-box sdk-code-pre">{{ sdkSnippet }}</pre>
            </div>
          </div>

          <div v-else class="sdk-empty-wrap">
            <NEmpty size="small" description="选择应用后自动生成对接配置" />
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
/* 严格三行对齐网格：Row 1 4 等分，Row 2 & Row 3 共用同一条 66.7% 竖向中缝 */
.dash-kpi-grid {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 14px;
  flex-shrink: 0;
}

.dash-split-16-8 {
  display: grid;
  grid-template-columns: minmax(0, 2fr) minmax(0, 1fr);
  gap: 14px;
}

.dash-chart-row {
  height: 242px;
  flex-shrink: 0;
}

.dash-bottom-row {
  flex: 1;
  min-height: 382px;
}

/* 卡密状态分布：紧凑水平排版，宽屏居中不拉散、窄屏自动微缩不截断 */
.donut-wrap {
  flex: 1;
  min-height: 0;
  width: 100%;
  max-width: 400px;
  margin: 0 auto;
  display: grid;
  grid-template-columns: 144px minmax(0, 1fr);
  align-items: center;
  gap: 20px;
}

.donut-chart-area {
  position: relative;
  width: 144px;
  height: 144px;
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

/* 右下角 SDK 接入卡片结构化内容区 */
.sdk-body {
  flex: 1;
  min-height: 0;
  min-width: 0;
  display: flex;
  flex-direction: column;
  gap: 10px;
  overflow-y: auto;
}

.sdk-empty-wrap {
  flex: 1;
  display: flex;
  align-items: center;
  justify-content: center;
}

.sdk-meta-grid {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 8px;
  flex-shrink: 0;
}

.sdk-meta-cell {
  padding: 6px 10px;
  border-radius: 6px;
  background-color: var(--yq-surface-soft);
  border: 1px solid var(--yq-divider);
  display: flex;
  flex-direction: column;
  gap: 2px;
  min-width: 0;
}

.sdk-meta-label {
  font-size: 11.5px;
  color: var(--yq-ink-3);
  line-height: 1.3;
}

.sdk-meta-val {
  font-size: 12.5px;
  font-weight: 500;
  color: var(--yq-ink);
  line-height: 1.35;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.sdk-code-block {
  display: flex;
  flex-direction: column;
  gap: 5px;
  min-width: 0;
  flex-shrink: 0;
}

.sdk-code-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  font-size: 11.5px;
  color: var(--yq-ink-3);
}

.sdk-code-pre {
  margin: 0;
  padding: 8px 11px;
  font-size: 11.5px;
  line-height: 1.52;
}

@media (max-width: 1320px) {
  .donut-wrap {
    grid-template-columns: 132px minmax(0, 1fr);
    gap: 12px;
  }
  .donut-chart-area {
    width: 132px;
    height: 132px;
  }
}

@media (max-width: 1024px) {
  .dash-kpi-grid {
    grid-template-columns: repeat(2, minmax(0, 1fr));
  }
  .dash-split-16-8 {
    grid-template-columns: 1fr;
  }
  .dash-chart-row {
    height: auto;
  }
}

@media (max-width: 640px) {
  .dash-kpi-grid {
    grid-template-columns: 1fr;
  }
}
</style>

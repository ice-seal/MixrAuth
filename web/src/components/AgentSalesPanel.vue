<script setup lang="ts">
import { computed, h, onMounted, ref, watch } from 'vue';
import {
  NCard,
  NButton,
  NIcon,
  NRadioGroup,
  NRadioButton,
  NDatePicker,
  NSelect,
  NDataTable,
  NTag,
  NScrollbar,
  NSpin,
  NEmpty,
  type DataTableColumns,
} from 'naive-ui';
import type { EChartsCoreOption } from 'echarts/core';
import { Download, TrendingUp, Banknote, Package, Users } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import EChartBox from '@/components/EChartBox.vue';

interface SalesResponse {
  range: string;
  granularity: 'hour' | 'day';
  start_at: number | null;
  end_at: number | null;
  summary: {
    total_cards: number;
    active_cards: number;
    unused_cards: number;
    total_amount: number;
    active_agents: number;
    activation_rate: number;
  };
  trend: Array<{ label: string; cards: number; active: number; amount: number }>;
  by_card_type: Array<{
    app_id: string;
    card_type: string;
    cards: number;
    active: number;
    unused: number;
    amount: number;
  }>;
  by_agent: Array<{
    agent_id: number;
    username: string;
    nickname: string;
    level: number;
    parent_username: string | null;
    status: string;
    own_cards: number;
    own_active: number;
    own_unused: number;
    own_amount: number;
    team_cards: number;
    team_active: number;
    team_unused: number;
    team_amount: number;
  }>;
}

const props = withDefaults(
  defineProps<{
    mode: 'global' | 'agent';
    agentId?: number;
    agentName?: string;
    hasSub?: boolean;
  }>(),
  {
    hasSub: false,
  },
);

const emit = defineEmits<{
  (e: 'select-agent', agentId: number): void;
}>();

const store = useAppStore();

const range = ref<'today' | '7d' | '30d' | 'month' | 'all' | 'custom'>('7d');
const customDates = ref<[number, number] | null>(null);
const appId = ref<string>('');
const scope = ref<'mine' | 'subtree'>('subtree');
const loading = ref(false);
const data = ref<SalesResponse | null>(null);

const rangePresets = [
  { label: '今日', value: 'today' as const },
  { label: '近 7 天', value: '7d' as const },
  { label: '近 30 天', value: '30d' as const },
  { label: '本月', value: 'month' as const },
  { label: '全部', value: 'all' as const },
];

const appOptions = computed(() => [
  { label: '全部应用', value: '' },
  ...store.apps.map((a) => ({ label: `${a.name} (${a.app_id})`, value: a.app_id })),
]);

function buildQueryParams(): URLSearchParams {
  const qs = new URLSearchParams({ range: range.value });
  if (range.value === 'custom' && customDates.value) {
    qs.set('start_at', String(customDates.value[0]));
    qs.set('end_at', String(customDates.value[1]));
  }
  if (appId.value) qs.set('app_id', appId.value);
  if (props.mode === 'agent' && props.agentId) {
    qs.set('agent_id', String(props.agentId));
    if (props.hasSub && scope.value === 'subtree') qs.set('include_sub', '1');
  }
  return qs;
}

async function load() {
  if (props.mode === 'agent' && !props.agentId) return;
  loading.value = true;
  try {
    data.value = await adminApi.get<SalesResponse>(`/agents/sales?${buildQueryParams()}`);
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    loading.value = false;
  }
}

async function exportCsv() {
  try {
    const fname =
      props.mode === 'agent' && props.agentName
        ? `${props.agentName}-sales-${range.value}.csv`
        : `agent-sales-${range.value}.csv`;
    await adminApi.download('GET', `/agents/sales/export?${buildQueryParams()}`, fname);
  } catch (e: any) {
    notify.error(e.message);
  }
}

function onPresetChange(v: 'today' | '7d' | '30d' | 'month' | 'all') {
  range.value = v;
  customDates.value = null;
  load();
}

function onDateRangeChange(v: [number, number] | null) {
  customDates.value = v;
  if (v) {
    range.value = 'custom';
  } else if (range.value === 'custom') {
    range.value = '7d';
  }
  load();
}

watch(
  () => [props.agentId, props.hasSub],
  () => {
    scope.value = props.hasSub ? 'subtree' : 'mine';
    load();
  },
);

onMounted(() => {
  scope.value = props.hasSub ? 'subtree' : 'mine';
  load();
});

const summary = computed(
  () =>
    data.value?.summary ?? {
      total_cards: 0,
      active_cards: 0,
      unused_cards: 0,
      total_amount: 0,
      active_agents: 0,
      activation_rate: 0,
    },
);

const trendOption = computed<EChartsCoreOption>(() => {
  const isDark = store.dark;
  const rows = data.value?.trend ?? [];
  const primary = isDark ? '#5BB8C9' : '#2B7A8C';
  const amber = isDark ? '#F2C97D' : '#D97706';
  const axisColor = isDark ? 'rgba(255,255,255,0.45)' : '#8795A1';
  const splitColor = isDark ? 'rgba(255,255,255,0.08)' : '#ECF1F3';
  const textColor = isDark ? 'rgba(255,255,255,0.75)' : '#4B5563';

  return {
    animationDuration: 350,
    tooltip: {
      trigger: 'axis',
      backgroundColor: isDark ? '#1E1E24' : '#FFFFFF',
      borderColor: isDark ? 'rgba(255,255,255,0.12)' : '#DCE6EA',
      borderWidth: 1,
      textStyle: { color: isDark ? 'rgba(255,255,255,0.9)' : '#1F2933', fontSize: 12 },
      valueFormatter: (val: unknown, idx?: number) => {
        const n = Number(val ?? 0);
        return idx === 1 ? `¥${n.toFixed(2)}` : `${n} 张`;
      },
    },
    legend: {
      top: 0,
      left: 'center',
      itemWidth: 10,
      itemHeight: 8,
      textStyle: { color: textColor, fontSize: 11.5 },
    },
    grid: { top: 36, left: 8, right: 8, bottom: 4, containLabel: true },
    xAxis: {
      type: 'category',
      data: rows.map((r) => r.label),
      axisLine: { lineStyle: { color: splitColor } },
      axisTick: { show: false },
      axisLabel: { color: axisColor, fontSize: 11, fontFamily: 'JetBrains Mono Variable, monospace' },
    },
    yAxis: [
      {
        type: 'value',
        name: '张数',
        nameTextStyle: { color: axisColor, fontSize: 10.5 },
        min: 0,
        minInterval: 1,
        splitLine: { lineStyle: { color: splitColor, type: 'dashed' } },
        axisLabel: { color: axisColor, fontSize: 11, fontFamily: 'JetBrains Mono Variable, monospace' },
      },
      {
        type: 'value',
        name: '金额(元)',
        nameTextStyle: { color: axisColor, fontSize: 10.5 },
        min: 0,
        splitLine: { show: false },
        axisLabel: { color: axisColor, fontSize: 11, fontFamily: 'JetBrains Mono Variable, monospace' },
      },
    ],
    series: [
      {
        name: '制卡销量',
        type: 'bar',
        barMaxWidth: 22,
        itemStyle: { color: isDark ? 'rgba(91,184,201,0.55)' : 'rgba(43,122,140,0.48)', borderRadius: [3, 3, 0, 0] },
        data: rows.map((r) => r.cards),
      },
      {
        name: '拿货金额',
        type: 'line',
        yAxisIndex: 1,
        smooth: true,
        symbol: 'circle',
        symbolSize: 5,
        showSymbol: rows.length <= 10,
        lineStyle: { width: 2, color: amber },
        itemStyle: { color: amber },
        data: rows.map((r) => Number((r.amount / 100).toFixed(2))),
      },
    ],
  };
});

const cardTypeColumns = computed<DataTableColumns<SalesResponse['by_card_type'][number]>>(() => {
  const totalCards = Math.max(1, summary.value.total_cards);
  return [
    {
      title: '所属应用',
      key: 'app_id',
      width: 96,
      render: (r) => h(NTag, { size: 'small', bordered: false, class: 'mono' }, () => r.app_id),
    },
    {
      title: '卡种名称',
      key: 'card_type',
      minWidth: 110,
      ellipsis: { tooltip: true },
      render: (r) => h('span', { style: 'font-weight: 500;' }, r.card_type),
    },
    {
      title: '制卡数',
      key: 'cards',
      width: 74,
      render: (r) => h('span', { class: 'mono', style: 'font-weight: 600;' }, `${r.cards} 张`),
    },
    {
      title: '已激活',
      key: 'active',
      width: 74,
      render: (r) => h('span', { class: 'mono text-primary' }, `${r.active} 张`),
    },
    {
      title: '拿货总额',
      key: 'amount',
      width: 96,
      render: (r) => h('span', { class: 'mono text-success', style: 'font-weight: 500;' }, fmtYuan(r.amount)),
    },
    {
      title: '销量占比',
      key: 'share',
      width: 112,
      render: (r) => {
        const pct = Math.round((r.cards / totalCards) * 100);
        return h('div', { class: 'sales-bar-wrap' }, [
          h('div', { class: 'sales-bar-track' }, [
            h('div', { class: 'sales-bar-fill', style: { width: `${pct}%` } }),
          ]),
          h('span', { class: 'mono muted', style: 'font-size: 11.5px; width: 32px; flex-shrink: 0;' }, `${pct}%`),
        ]);
      },
    },
  ];
});

const agentRankColumns = computed<DataTableColumns<SalesResponse['by_agent'][number]>>(() => [
  {
    title: '排名',
    key: 'rank',
    width: 62,
    render: (_r, idx) =>
      h(
        NTag,
        {
          size: 'small',
          bordered: false,
          type: idx === 0 ? 'warning' : idx === 1 ? 'info' : 'default',
          class: 'mono',
        },
        () => `#${idx + 1}`,
      ),
  },
  {
    title: '代理账号',
    key: 'username',
    width: 176,
    ellipsis: { tooltip: true },
    render: (r) =>
      h('span', { style: 'font-weight: 500;' }, [
        r.username,
        r.nickname ? h('span', { class: 'muted', style: 'margin-left: 6px; font-weight: 400; font-size: 12px;' }, `(${r.nickname})`) : null,
      ]),
  },
  {
    title: '层级',
    key: 'level',
    width: 72,
    render: (r) => h(NTag, { size: 'small', bordered: false, type: r.level === 1 ? 'info' : 'default', class: 'mono' }, () => `L${r.level}`),
  },
  {
    title: '上级代理',
    key: 'parent_username',
    width: 108,
    ellipsis: { tooltip: true },
    render: (r) => h('span', { class: r.parent_username ? 'mono text-secondary' : 'muted', style: 'font-size: 12.5px;' }, r.parent_username || '直属'),
  },
  {
    title: '个人制卡',
    key: 'own_cards',
    width: 86,
    render: (r) => h('span', { class: 'mono text-secondary' }, `${r.own_cards} 张`),
  },
  {
    title: '个人拿货额',
    key: 'own_amount',
    width: 104,
    render: (r) => h('span', { class: 'mono text-secondary' }, fmtYuan(r.own_amount)),
  },
  {
    title: '团队总制卡',
    key: 'team_cards',
    width: 96,
    render: (r) => h('span', { class: 'mono', style: 'font-weight: 600;' }, `${r.team_cards} 张`),
  },
  {
    title: '团队总拿货额',
    key: 'team_amount',
    width: 114,
    render: (r) => h('span', { class: 'mono text-success', style: 'font-weight: 600;' }, fmtYuan(r.team_amount)),
  },
  {
    title: '团队激活率',
    key: 'rate',
    width: 94,
    render: (r) => {
      const pct = r.team_cards > 0 ? Math.round((r.team_active / r.team_cards) * 100) : 0;
      return h('span', { class: 'mono text-primary', style: 'font-size: 12.5px;' }, `${pct}% (${r.team_active})`);
    },
  },
  {
    title: '操作',
    key: 'actions',
    width: 92,
    fixed: 'right',
    render: (r) =>
      h(
        NButton,
        {
          text: true,
          size: 'small',
          type: 'primary',
          onClick: () => emit('select-agent', r.agent_id),
        },
        () => '查看代理',
      ),
  },
]);
</script>

<template>
  <!-- 全平台代理销量统计视图 -->
  <NScrollbar
    v-if="mode === 'global'"
    style="flex: 1; min-height: 0;"
    content-style="display: flex; flex-direction: column; gap: 14px; padding-bottom: 4px;"
  >
    <!-- 筛选条 -->
    <NCard bordered size="small" :content-style="{ padding: '10px 14px' }">
      <div class="flex-between" style="gap: 10px; flex-wrap: wrap;">
        <div class="toolbar-group">
          <NRadioGroup
            :value="range === 'custom' ? '' : range"
            size="small"
            @update:value="(v: any) => v && onPresetChange(v)"
          >
            <NRadioButton v-for="p in rangePresets" :key="p.value" :value="p.value">{{ p.label }}</NRadioButton>
          </NRadioGroup>
          <NDatePicker
            :value="customDates"
            type="daterange"
            size="small"
            clearable
            style="width: 240px;"
            @update:value="onDateRangeChange"
          />
          <NSelect
            :value="appId"
            :options="appOptions"
            size="small"
            style="width: 170px;"
            @update:value="(v: string) => { appId = v; load(); }"
          />
        </div>
        <NButton size="small" secondary @click="exportCsv">
          <template #icon><NIcon :size="13"><Download /></NIcon></template>
          导出销量 CSV
        </NButton>
      </div>
    </NCard>

    <NSpin :show="loading">
      <div class="flex-col" style="gap: 14px;">
        <!-- 4 列 102px 核心 KPI -->
        <div class="grid-4-col">
          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>代理制卡销量</span>
              <span class="kpi-icon-badge is-primary"><NIcon :size="14"><TrendingUp /></NIcon></span>
            </div>
            <div class="kpi-value">{{ summary.total_cards }}</div>
            <div class="kpi-sub">已激活 {{ summary.active_cards }} 张 · 激活率 {{ summary.activation_rate }}%</div>
          </NCard>

          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>代理拿货总额</span>
              <span class="kpi-icon-badge"><NIcon :size="14"><Banknote /></NIcon></span>
            </div>
            <div class="kpi-value text-success">{{ fmtYuan(summary.total_amount) }}</div>
            <div class="kpi-sub">按代理实际拿货单价汇总</div>
          </NCard>

          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>未激活余卡</span>
              <span class="kpi-icon-badge"><NIcon :size="14"><Package /></NIcon></span>
            </div>
            <div class="kpi-value">{{ summary.unused_cards }}</div>
            <div class="kpi-sub">所选时段内代理手中待售库存</div>
          </NCard>

          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>活跃出卡代理</span>
              <span class="kpi-icon-badge"><NIcon :size="14"><Users /></NIcon></span>
            </div>
            <div class="kpi-value">{{ summary.active_agents }}</div>
            <div class="kpi-sub">所选时段内有出卡记录的代理</div>
          </NCard>
        </div>

        <!-- 50% 中轴双栏：销量趋势图 + 各卡种销量分布 -->
        <div class="grid-2-col">
          <NCard bordered size="small" title="销量与拿货额趋势">
            <template #header-extra>
              <span class="muted" style="font-size: 12px;">
                {{ data?.granularity === 'hour' ? '按小时统计' : '按日统计' }}
              </span>
            </template>
            <EChartBox :option="trendOption" height="236px" />
          </NCard>

          <NCard bordered size="small" title="各卡种销量分布" :content-style="{ padding: '0' }">
            <template #header-extra>
              <span class="mono muted" style="font-size: 12px;">{{ data?.by_card_type.length ?? 0 }} 个卡种</span>
            </template>
            <NDataTable
              v-if="(data?.by_card_type.length ?? 0) > 0"
              :columns="cardTypeColumns"
              :data="data?.by_card_type ?? []"
              :row-key="(r: any) => `${r.app_id}:${r.card_type}`"
              :bordered="false"
              size="small"
              :max-height="210"
              :scroll-x="540"
            />
            <div v-else style="padding: 58px 0;">
              <NEmpty size="small" description="所选时段内暂无代理制卡记录" />
            </div>
          </NCard>
        </div>

        <!-- 代理商销量排行榜 -->
        <NCard bordered size="small" title="代理商销量排行榜" :content-style="{ padding: '0' }">
          <template #header-extra>
            <span class="muted" style="font-size: 12px;">按团队总拿货额降序排列（含下级贡献）</span>
          </template>
          <NDataTable
            :columns="agentRankColumns"
            :data="data?.by_agent ?? []"
            :row-key="(r: any) => r.agent_id"
            :bordered="false"
            :scroll-x="960"
          />
        </NCard>
      </div>
    </NSpin>
  </NScrollbar>

  <!-- 单代理工作台内嵌「销量统计」视图 -->
  <div v-else class="agent-sales-embed">
    <div class="agent-sales-bar">
      <div class="toolbar-group">
        <NRadioGroup
          v-if="hasSub"
          :value="scope"
          size="small"
          @update:value="(v: 'mine' | 'subtree') => { scope = v; load(); }"
        >
          <NRadioButton value="subtree">含下级（团队）</NRadioButton>
          <NRadioButton value="mine">仅本人</NRadioButton>
        </NRadioGroup>
        <NRadioGroup
          :value="range === 'custom' ? '' : range"
          size="small"
          @update:value="(v: any) => v && onPresetChange(v)"
        >
          <NRadioButton v-for="p in rangePresets" :key="p.value" :value="p.value">{{ p.label }}</NRadioButton>
        </NRadioGroup>
        <NDatePicker
          :value="customDates"
          type="daterange"
          size="small"
          clearable
          style="width: 220px;"
          @update:value="onDateRangeChange"
        />
      </div>
      <NButton size="tiny" secondary @click="exportCsv">
        <template #icon><NIcon :size="12"><Download /></NIcon></template>
        导出 CSV
      </NButton>
    </div>

    <NScrollbar style="flex: 1; min-height: 0;" content-style="padding: 12px 16px 16px;">
      <NSpin :show="loading">
        <div class="flex-col" style="gap: 14px;">
          <!-- 4 列精简指标条 -->
          <div class="embed-spec-bar">
            <div>
              <div class="embed-spec-label">制卡销量</div>
              <div class="embed-spec-val mono">{{ summary.total_cards }} 张</div>
            </div>
            <div>
              <div class="embed-spec-label">拿货总额</div>
              <div class="embed-spec-val mono text-success">{{ fmtYuan(summary.total_amount) }}</div>
            </div>
            <div>
              <div class="embed-spec-label">已激活 / 激活率</div>
              <div class="embed-spec-val mono text-primary">{{ summary.active_cards }} 张 ({{ summary.activation_rate }}%)</div>
            </div>
            <div>
              <div class="embed-spec-label">未激活余卡</div>
              <div class="embed-spec-val mono">{{ summary.unused_cards }} 张</div>
            </div>
          </div>

          <!-- 趋势图 -->
          <div class="soft-panel" style="padding: 10px 12px;">
            <div class="flex-between" style="margin-bottom: 4px;">
              <span style="font-size: 12.5px; font-weight: 600;">
                {{ hasSub && scope === 'subtree' ? '团队销量与拿货额趋势' : '个人销量与拿货额趋势' }}
              </span>
              <span class="muted" style="font-size: 11.5px;">
                {{ data?.granularity === 'hour' ? '今日分时' : '按日统计' }}
              </span>
            </div>
            <EChartBox :option="trendOption" height="180px" />
          </div>

          <!-- 按卡种销量明细 -->
          <div>
            <div style="font-size: 13px; font-weight: 600; margin-bottom: 8px;">按卡种销量明细</div>
            <NDataTable
              v-if="(data?.by_card_type.length ?? 0) > 0"
              :columns="cardTypeColumns"
              :data="data?.by_card_type ?? []"
              :row-key="(r: any) => `${r.app_id}:${r.card_type}`"
              :bordered="false"
              size="small"
              :scroll-x="540"
            />
            <NEmpty v-else size="small" description="所选时段内暂无出卡销量" style="padding: 20px 0;" />
          </div>

          <!-- 团队成员贡献明细（仅含下级时展示） -->
          <div v-if="hasSub && scope === 'subtree' && (data?.by_agent.length ?? 0) > 1">
            <div style="font-size: 13px; font-weight: 600; margin-bottom: 8px;">团队成员业绩明细</div>
            <NDataTable
              :columns="agentRankColumns"
              :data="data?.by_agent ?? []"
              :row-key="(r: any) => r.agent_id"
              :bordered="false"
              size="small"
              :scroll-x="920"
            />
          </div>
        </div>
      </NSpin>
    </NScrollbar>
  </div>
</template>

<style scoped>
.agent-sales-embed {
  flex: 1;
  min-height: 0;
  display: flex;
  flex-direction: column;
}

.agent-sales-bar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 8px;
  padding: 10px 16px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.embed-spec-bar {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 10px;
  padding: 10px 14px;
  background-color: var(--yq-surface-soft);
  border: 1px solid var(--yq-divider);
  border-radius: 6px;
}

.embed-spec-label {
  font-size: 11.5px;
  color: var(--yq-ink-3);
  margin-bottom: 2px;
}

.embed-spec-val {
  font-size: 15px;
  font-weight: 600;
  color: var(--yq-ink);
}

:deep(.sales-bar-wrap) {
  display: flex;
  align-items: center;
  gap: 8px;
}

:deep(.sales-bar-track) {
  flex: 1;
  height: 6px;
  background-color: var(--yq-divider);
  border-radius: 99px;
  overflow: hidden;
}

:deep(.sales-bar-fill) {
  height: 100%;
  background-color: var(--yq-primary);
  border-radius: 99px;
  transition: width 0.25s ease;
}
</style>

<script setup lang="ts">
import { computed, h, onMounted, ref, watch } from 'vue';
import { useRoute, useRouter } from 'vue-router';
import {
  NButton,
  NCard,
  NDataTable,
  NDatePicker,
  NIcon,
  NInput,
  NPagination,
  NRadioButton,
  NRadioGroup,
  NSelect,
  NTag,
  type DataTableColumns,
  type DataTableRowKey,
} from 'naive-ui';
import { Download, RotateCcw, Search } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { fmtDuration, fmtTime, fmtYuan } from '@/lib/format';
import { CARD_STATUS_TAG } from '@/theme/yingqing';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

interface CardTypeSalesRow {
  app_id: string;
  card_type: string;
  cards: number;
  active: number;
  unused: number;
  amount: number;
}

interface CardSalesStats {
  total_cards: number;
  active_cards: number;
  valid_cards: number;
  unused_cards: number;
  activation_rate: number;
  total_amount: number;
  by_card_type: CardTypeSalesRow[];
}

type TimePreset = 'all' | 'today' | '7d' | '30d' | 'month' | 'custom';
type ActivationState = 'all' | 'activated' | 'unactivated';

const route = useRoute();
const router = useRouter();
const store = useAppStore();
const caps = computed(() => new Set(store.agent?.caps ?? []));
const hasBatchCap = computed(
  () => caps.value.has('unbind') || caps.value.has('freeze') || caps.value.has('ban') || caps.value.has('delete_unused'),
);

const items = ref<any[]>([]);
const loading = ref(false);
const total = ref(0);
const page = ref(1);
const selected = ref<DataTableRowKey[]>([]);
const selectedIds = computed(() => selected.value.map((k) => Number(k)));

const myCardTypes = ref<Array<{ card_type_id: number; app_id: string; app_name: string; name: string }>>([]);
const subAgents = ref<Array<{ id: number; username: string; nickname: string; level: number }>>([]);

const stats = ref<CardSalesStats>({
  total_cards: 0,
  active_cards: 0,
  valid_cards: 0,
  unused_cards: 0,
  activation_rate: 0,
  total_amount: 0,
  by_card_type: [],
});

const scope = ref<'mine' | 'subtree'>('mine');
const filterOwnerId = ref<number | 0>(0);
const timePreset = ref<TimePreset>('all');
const customRange = ref<[number, number] | null>(null);
const activationState = ref<ActivationState>('all');
const selectedCardType = ref('');
const search = ref('');

const activationStateOptions = [
  { label: '全部状态', value: 'all' },
  { label: '已激活', value: 'activated' },
  { label: '未激活', value: 'unactivated' },
];

const hasSubAgents = computed(() => subAgents.value.length > 0);

const subAgentFilterOptions = computed(() => [
  { label: '全部（含下级）', value: 0 },
  ...subAgents.value.map((s) => ({
    label: `${s.username}${s.nickname && s.nickname !== s.username ? ` (${s.nickname})` : ''} · L${s.level}`,
    value: s.id,
  })),
]);

const cardTypeOptions = computed(() => {
  const names = new Set<string>();
  for (const ct of myCardTypes.value) names.add(ct.name);
  for (const row of stats.value.by_card_type) names.add(row.card_type);
  return [
    { label: '全部卡类型', value: '' },
    ...[...names].map((name) => ({ label: name, value: name })),
  ];
});

const distinctApps = computed(() => {
  const set = new Set<string>();
  for (const ct of myCardTypes.value) set.add(ct.app_id);
  for (const row of stats.value.by_card_type) set.add(row.app_id);
  return set.size;
});

const showAppCol = computed(() => distinctApps.value > 1);
const showOwnerCol = computed(() => scope.value === 'subtree' && hasSubAgents.value);

const allTypesTotalCards = computed(() =>
  stats.value.by_card_type.reduce((acc, x) => acc + x.cards, 0),
);

const hasActiveFilters = computed(
  () =>
    timePreset.value !== 'all' ||
    activationState.value !== 'all' ||
    Boolean(selectedCardType.value) ||
    filterOwnerId.value > 0 ||
    Boolean(search.value.trim()),
);

function startOfDay(ts: number): number {
  const d = new Date(ts);
  d.setHours(0, 0, 0, 0);
  return d.getTime();
}

function endOfDay(ts: number): number {
  return startOfDay(ts) + 86400_000 - 1;
}

function computePresetRange(preset: Exclude<TimePreset, 'all' | 'custom'>): [number, number] {
  const now = Date.now();
  const today0 = startOfDay(now);
  const todayEnd = endOfDay(now);
  if (preset === 'today') return [today0, todayEnd];
  if (preset === '7d') return [today0 - 6 * 86400_000, todayEnd];
  if (preset === '30d') return [today0 - 29 * 86400_000, todayEnd];
  const d = new Date(today0);
  d.setDate(1);
  return [d.getTime(), todayEnd];
}

function resolveTimeBounds(): { start_at?: number; end_at?: number } {
  if (timePreset.value === 'all' || !customRange.value) return {};
  const [s, e] = customRange.value;
  return { start_at: Math.min(s, e), end_at: Math.max(s, e) };
}

function buildQueryParams(forExport = false): URLSearchParams {
  const qs = new URLSearchParams();
  if (scope.value === 'subtree' && filterOwnerId.value > 0) {
    qs.set('owner_agent_id', String(filterOwnerId.value));
    qs.set('include_sub', '1');
  } else {
    qs.set('scope', scope.value === 'subtree' && hasSubAgents.value ? 'subtree' : 'mine');
  }

  if (activationState.value === 'activated') {
    qs.set('time_field', 'activated');
  } else {
    qs.set('time_field', 'created');
    if (activationState.value === 'unactivated') {
      qs.set('status', 'unactivated');
    }
  }

  const { start_at, end_at } = resolveTimeBounds();
  if (start_at !== undefined) qs.set('start_at', String(start_at));
  if (end_at !== undefined) qs.set('end_at', String(end_at));
  if (selectedCardType.value) qs.set('card_type', selectedCardType.value);
  if (search.value.trim()) qs.set('q', search.value.trim());
  if (!forExport) {
    qs.set('page', String(page.value));
    qs.set('pageSize', '20');
    qs.set('with_stats', '1');
  }
  return qs;
}

async function load() {
  loading.value = true;
  try {
    const r = await agentApi.get<{ total: number; items: any[]; stats?: CardSalesStats }>(
      `/cards?${buildQueryParams(false)}`,
    );
    items.value = r.items;
    total.value = r.total;
    selected.value = [];
    if (r.stats) stats.value = r.stats;
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    loading.value = false;
  }
}

function reloadFromFirstPage() {
  page.value = 1;
  load();
}

function onScopeChange(v: 'mine' | 'subtree') {
  scope.value = v;
  if (v === 'mine') {
    filterOwnerId.value = 0;
    if (route.query.owner_agent_id) router.replace({ path: '/agent/cards' });
  }
  reloadFromFirstPage();
}

function selectPreset(val: TimePreset) {
  timePreset.value = val;
  if (val === 'all') {
    customRange.value = null;
  } else if (val !== 'custom') {
    customRange.value = computePresetRange(val);
  }
  reloadFromFirstPage();
}

function onCustomRangeChange(val: [number, number] | null) {
  customRange.value = val;
  timePreset.value = val ? 'custom' : 'all';
  reloadFromFirstPage();
}

function toggleCardTypeChip(cardType: string) {
  selectedCardType.value = !cardType || selectedCardType.value === cardType ? '' : cardType;
  reloadFromFirstPage();
}

function resetFilters() {
  timePreset.value = 'all';
  customRange.value = null;
  activationState.value = 'all';
  selectedCardType.value = '';
  filterOwnerId.value = 0;
  search.value = '';
  if (route.query.owner_agent_id) router.replace({ path: '/agent/cards' });
  reloadFromFirstPage();
}

async function runBatch(action: string) {
  if (selectedIds.value.length === 0) return;
  try {
    const r = await agentApi.post<{ affected: number }>('/cards/batch', { ids: selectedIds.value, action });
    notify.success(`操作成功，影响 ${r.affected} 张卡密`);
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function exportCards(format: 'csv' | 'txt') {
  const qs = buildQueryParams(true);
  qs.set('format', format);
  try {
    await agentApi.download('GET', `/cards/export?${qs}`, `agent-cards.${format}`);
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function loadMeta() {
  try {
    const reqs: Promise<any>[] = [agentApi.get<any[]>('/card-types')];
    if (caps.value.has('sub_agent')) {
      reqs.push(agentApi.get<{ items: any[] }>('/sub-agents?pageSize=200'));
    }
    const [cts, subsRes] = await Promise.all(reqs);
    myCardTypes.value = cts ?? [];
    subAgents.value = subsRes?.items ?? [];
  } catch {
    // 忽略元数据加载异常，不影响主表格
  }
}

function applyRouteOwnerQuery() {
  const raw = route.query.owner_agent_id;
  const aid = typeof raw === 'string' && /^\d+$/.test(raw) ? Number(raw) : 0;
  if (aid > 0 && subAgents.value.some((s) => s.id === aid)) {
    scope.value = 'subtree';
    filterOwnerId.value = aid;
  }
}

watch(
  () => route.query.owner_agent_id,
  () => {
    applyRouteOwnerQuery();
    reloadFromFirstPage();
  },
);

onMounted(async () => {
  await loadMeta();
  applyRouteOwnerQuery();
  await load();
});

const tableScrollX = computed(
  () => (hasBatchCap.value ? 42 : 0) + 798 + (showAppCol.value ? 86 : 0) + (showOwnerCol.value ? 96 : 0),
);

const columns = computed<DataTableColumns<any>>(() => [
  ...(hasBatchCap.value ? [{ type: 'selection' as const, width: 42 }] : []),
  {
    title: '卡密凭证',
    key: 'card_key',
    minWidth: 210,
    render: (c) =>
      h('div', { style: 'display:flex;flex-direction:column;gap:2px;' }, [
        h('div', { style: 'display:flex;align-items:center;gap:4px;white-space:nowrap;' }, [
          h(
            'span',
            {
              class: 'mono',
              style: `font-size:12.5px;font-weight:500;${c.status === 'banned' ? 'text-decoration:line-through;opacity:0.55;' : ''}`,
            },
            c.card_key,
          ),
          h(CopyBtn, { text: c.card_key, label: '已复制卡密', tooltip: '复制卡密' }),
        ]),
        h('span', { class: 'mono muted', style: 'font-size:11px;' }, fmtTime(c.created_at)),
      ]),
  },
  ...(showAppCol.value
    ? [
        {
          title: '所属应用',
          key: 'app_id',
          width: 86,
          render: (c: any) => h(NTag, { size: 'small', bordered: false, class: 'mono' }, () => c.app_id),
        },
      ]
    : []),
  {
    title: '卡种',
    key: 'card_type',
    width: 96,
    ellipsis: { tooltip: true },
  },
  {
    title: '状态',
    key: 'display_status',
    width: 78,
    render: (c) => {
      const m = CARD_STATUS_TAG[c.display_status] ?? { label: c.display_status, type: 'default' as const };
      return h(NTag, { size: 'small', bordered: false, type: m.type }, () => m.label);
    },
  },
  {
    title: '激活时间',
    key: 'activated_at',
    width: 134,
    render: (c) =>
      c.activated_at
        ? h('span', { class: 'mono text-secondary', style: 'font-size:12px;white-space:nowrap;' }, fmtTime(c.activated_at))
        : h('span', { class: 'mono muted' }, '—'),
  },
  {
    title: '剩余时长',
    key: 'remaining',
    width: 96,
    render: (c) =>
      h(
        'span',
        { class: 'mono', style: 'font-size:12px;white-space:nowrap;' },
        c.status === 'unused' ? fmtDuration(c.duration_seconds) : fmtDuration(c.remaining_seconds),
      ),
  },
  {
    title: '拿货成本',
    key: 'cost',
    width: 84,
    render: (c) => h('span', { class: 'mono text-secondary', style: 'font-size:12px;white-space:nowrap;' }, fmtYuan(c.cost)),
  },
  ...(showOwnerCol.value
    ? [
        {
          title: '归属代理',
          key: 'owner_name',
          width: 96,
          ellipsis: { tooltip: true },
          render: (c: any) =>
            c.owner_name
              ? h(NTag, { size: 'small', bordered: false }, () => c.owner_name)
              : h('span', { class: 'muted' }, '—'),
        },
      ]
    : []),
  {
    title: '备注',
    key: 'note',
    minWidth: 100,
    ellipsis: { tooltip: true },
    render: (c) => h('span', { style: 'font-size:12px;', class: c.note ? 'text-secondary' : 'muted' }, c.note || '—'),
  },
]);
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">卡密与销量</h1>
        <p class="page-head-sub">按时间区间、激活状态与卡类型实时统计本人及下级代理制卡与核销销量</p>
      </div>
      <div class="toolbar-group">
        <NButton secondary @click="exportCards('csv')">
          <template #icon><NIcon :size="14"><Download /></NIcon></template>
          导出 CSV
        </NButton>
        <NButton secondary @click="exportCards('txt')">
          <template #icon><NIcon :size="14"><Download /></NIcon></template>
          导出 TXT
        </NButton>
      </div>
    </div>

    <NCard bordered class="table-card-fill">
      <!-- 筛选栏 -->
      <div class="acp-toolbar">
        <div class="acp-toolbar-row">
          <NRadioGroup
            v-if="hasSubAgents"
            :value="scope"
            size="small"
            @update:value="onScopeChange"
          >
            <NRadioButton value="mine">仅本人</NRadioButton>
            <NRadioButton value="subtree">含下级</NRadioButton>
          </NRadioGroup>

          <NRadioGroup
            :value="timePreset === 'custom' ? '' : timePreset"
            size="small"
            @update:value="(v: TimePreset) => selectPreset(v)"
          >
            <NRadioButton value="all">全部</NRadioButton>
            <NRadioButton value="today">今日</NRadioButton>
            <NRadioButton value="7d">近 7 天</NRadioButton>
            <NRadioButton value="30d">近 30 天</NRadioButton>
            <NRadioButton value="month">本月</NRadioButton>
          </NRadioGroup>

          <NDatePicker
            :value="customRange"
            type="datetimerange"
            size="small"
            clearable
            format="yyyy/MM/dd HH:mm:ss"
            start-placeholder="开始时间"
            end-placeholder="结束时间"
            style="width: 368px; max-width: 100%;"
            @update:value="onCustomRangeChange"
          />
        </div>

        <div class="acp-toolbar-row">
          <NSelect
            :value="activationState"
            :options="activationStateOptions"
            size="small"
            style="width: 108px;"
            @update:value="(v: ActivationState) => { activationState = v; reloadFromFirstPage(); }"
          />
          <NSelect
            :value="selectedCardType"
            :options="cardTypeOptions"
            size="small"
            filterable
            style="width: 144px;"
            @update:value="(v: string) => { selectedCardType = v; reloadFromFirstPage(); }"
          />
          <NSelect
            v-if="scope === 'subtree' && hasSubAgents"
            :value="filterOwnerId"
            :options="subAgentFilterOptions"
            size="small"
            filterable
            style="width: 168px;"
            @update:value="(v: number) => { filterOwnerId = v; reloadFromFirstPage(); }"
          />
          <NInput
            v-model:value="search"
            size="small"
            clearable
            placeholder="搜卡密 / 备注 / 批次"
            style="width: 210px;"
            @keyup.enter="reloadFromFirstPage"
            @clear="reloadFromFirstPage"
          >
            <template #prefix>
              <NIcon :size="13" class="muted"><Search /></NIcon>
            </template>
          </NInput>
          <NButton size="small" secondary @click="reloadFromFirstPage">查询</NButton>
          <NButton v-if="hasActiveFilters" size="small" quaternary @click="resetFilters">
            <template #icon><NIcon :size="13"><RotateCcw /></NIcon></template>
            重置
          </NButton>
        </div>
      </div>

      <!-- 实时销量汇总条 -->
      <div class="acp-stats-strip">
        <div v-if="activationState === 'all'" class="acp-stats-metrics">
          <div class="acp-stat-item">
            <span class="acp-stat-label">制卡数</span>
            <span class="acp-stat-val mono">{{ stats.total_cards }} 张</span>
          </div>
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">拿货额</span>
            <span class="acp-stat-val mono text-primary">{{ fmtYuan(stats.total_amount) }}</span>
          </div>
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">已激活</span>
            <span class="acp-stat-val mono text-success">
              {{ stats.active_cards }} 张
              <span class="muted" style="font-weight: 400; font-size: 11.5px;">({{ stats.activation_rate }}%)</span>
            </span>
          </div>
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">未激活</span>
            <span class="acp-stat-val mono text-secondary">{{ stats.unused_cards }} 张</span>
          </div>
        </div>

        <div v-else-if="activationState === 'activated'" class="acp-stats-metrics">
          <div class="acp-stat-item">
            <span class="acp-stat-label">已激活销量</span>
            <span class="acp-stat-val mono">{{ stats.total_cards }} 张</span>
          </div>
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">对应拿货额</span>
            <span class="acp-stat-val mono text-primary">{{ fmtYuan(stats.total_amount) }}</span>
          </div>
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">使用中</span>
            <span class="acp-stat-val mono text-success">{{ stats.valid_cards }} 张</span>
          </div>
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">已失效/停用</span>
            <span class="acp-stat-val mono text-secondary">{{ Math.max(0, stats.total_cards - stats.valid_cards) }} 张</span>
          </div>
        </div>

        <div v-else class="acp-stats-metrics">
          <div class="acp-stat-item">
            <span class="acp-stat-label">未激活库存</span>
            <span class="acp-stat-val mono">{{ stats.total_cards }} 张</span>
          </div>
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">对应拿货额</span>
            <span class="acp-stat-val mono text-primary">{{ fmtYuan(stats.total_amount) }}</span>
          </div>
        </div>

        <div v-if="stats.by_card_type.length > 0" class="acp-type-chips">
          <span class="acp-chips-label">按卡种</span>
          <button
            type="button"
            class="acp-type-chip"
            :class="{ active: !selectedCardType }"
            @click="toggleCardTypeChip('')"
          >
            <span>全部</span>
            <span class="mono acp-chip-num">{{ allTypesTotalCards }}张</span>
          </button>
          <button
            v-for="item in stats.by_card_type"
            :key="`${item.app_id}::${item.card_type}`"
            type="button"
            class="acp-type-chip"
            :class="{ active: selectedCardType === item.card_type }"
            @click="toggleCardTypeChip(item.card_type)"
          >
            <span>{{ showAppCol ? `${item.app_id} · ` : '' }}{{ item.card_type }}</span>
            <span class="mono acp-chip-num">{{ item.cards }}张 · {{ fmtYuan(item.amount) }}</span>
          </button>
        </div>
      </div>

      <!-- 卡密明细表格 -->
      <NDataTable
        v-model:checked-row-keys="selected"
        class="agent-cards-table"
        :columns="columns"
        :data="items"
        :loading="loading"
        :row-key="(r: any) => r.id"
        :bordered="false"
        :scroll-x="tableScrollX"
        flex-height
        remote
      />

      <div v-if="selectedIds.length > 0 || total > 20" class="table-card-footer">
        <div v-if="selectedIds.length > 0" class="batch-inline">
          <span>已选 <strong class="mono text-primary">{{ selectedIds.length }}</strong> 项：</span>
          <NButton v-if="caps.has('unbind')" text size="small" type="primary" @click="runBatch('unbind_all')">解绑</NButton>
          <NButton v-if="caps.has('freeze')" text size="small" type="warning" @click="runBatch('freeze')">冻结</NButton>
          <NButton v-if="caps.has('freeze')" text size="small" @click="runBatch('unfreeze')">解冻</NButton>
          <NButton v-if="caps.has('ban')" text size="small" type="error" @click="runBatch('ban')">封禁</NButton>
          <NButton v-if="caps.has('ban')" text size="small" type="success" @click="runBatch('unban')">解封</NButton>
          <NButton v-if="caps.has('delete_unused')" text size="small" type="error" @click="runBatch('delete')">删除未用卡</NButton>
          <NButton text size="small" @click="selected = []">取消</NButton>
        </div>
        <span v-else class="muted" style="font-size: 12.5px;">共 {{ total }} 张卡密</span>

        <NPagination
          v-if="total > 20"
          :page="page"
          :page-size="20"
          :item-count="total"
          size="small"
          @update:page="(p: number) => { page = p; load(); }"
        />
      </div>
    </NCard>
  </div>
</template>

<style scoped>
.acp-toolbar {
  display: flex;
  flex-direction: column;
  gap: 8px;
  padding: 10px 16px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.acp-toolbar-row {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 8px;
}

.acp-stats-strip {
  display: flex;
  flex-direction: column;
  gap: 7px;
  padding: 9px 16px;
  background-color: var(--yq-surface-soft);
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.acp-stats-metrics {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 10px 14px;
}

.acp-stat-item {
  display: inline-flex;
  align-items: baseline;
  gap: 6px;
}

.acp-stat-label {
  font-size: 12px;
  color: var(--yq-ink-3);
}

.acp-stat-val {
  font-size: 13.5px;
  font-weight: 600;
  color: var(--yq-ink);
}

.acp-stat-sep {
  width: 1px;
  height: 12px;
  background-color: var(--yq-border);
}

.acp-type-chips {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 6px;
}

.acp-chips-label {
  font-size: 11.5px;
  color: var(--yq-ink-3);
  margin-right: 2px;
}

.acp-type-chip {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  padding: 2px 8px;
  font-size: 11.5px;
  line-height: 1.5;
  color: var(--yq-ink-2);
  background-color: var(--yq-surface);
  border: 1px solid var(--yq-border);
  border-radius: 4px;
  cursor: pointer;
  transition: border-color 0.15s, background-color 0.15s, color 0.15s;
}

.acp-type-chip:hover {
  border-color: var(--yq-primary);
  color: var(--yq-primary);
}

.acp-type-chip.active {
  border-color: var(--yq-primary);
  background-color: var(--yq-primary-wash);
  color: var(--yq-primary);
  font-weight: 500;
}

.acp-chip-num {
  font-size: 11px;
  opacity: 0.85;
}

.agent-cards-table :deep(.n-data-table-th),
.agent-cards-table :deep(.n-data-table-td) {
  padding-left: 10px;
  padding-right: 10px;
}
</style>

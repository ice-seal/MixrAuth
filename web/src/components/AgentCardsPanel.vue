<script setup lang="ts">
import { computed, h, onMounted, ref, watch } from 'vue';
import {
  NButton,
  NDataTable,
  NDatePicker,
  NIcon,
  NInput,
  NPagination,
  NPopconfirm,
  NRadioButton,
  NRadioGroup,
  NSelect,
  NTag,
  type DataTableColumns,
} from 'naive-ui';
import { RotateCcw, Search } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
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
type TimeField = 'created' | 'activated';

const props = defineProps<{
  agentId?: number;
  agentName?: string;
  hasSub?: boolean;
}>();

const emit = defineEmits<{
  'select-agent': [agentId: number];
  'cards-changed': [];
}>();

const store = useAppStore();

const loading = ref(false);
const cards = ref<any[]>([]);
const total = ref(0);
const page = ref(1);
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
const timeField = ref<TimeField>('created');
const timePreset = ref<TimePreset>('all');
const customRange = ref<[number, number] | null>(null);
const selectedAppId = ref('');
const selectedCardType = ref('');
const status = ref('');
const query = ref('');

const statusOptions = computed(() =>
  timeField.value === 'activated'
    ? [
        { label: '全部状态', value: '' },
        { label: '使用中', value: 'active' },
        { label: '已冻结', value: 'frozen' },
        { label: '已封禁', value: 'banned' },
        { label: '已到期', value: 'expired' },
      ]
    : [
        { label: '全部状态', value: '' },
        { label: '使用中', value: 'active' },
        { label: '未使用', value: 'unused' },
        { label: '已冻结', value: 'frozen' },
        { label: '已封禁', value: 'banned' },
        { label: '已到期', value: 'expired' },
      ],
);

const appOptions = computed(() => [
  { label: '全部应用', value: '' },
  ...store.apps.map((a) => ({ label: a.name || a.app_id, value: a.app_id })),
]);

const showAppCol = computed(() => store.apps.length > 1);
const showOwnerCol = computed(() => !props.agentId || (scope.value === 'subtree' && Boolean(props.hasSub)));
const tableScrollX = computed(() => 672 + (showAppCol.value ? 78 : 0) + (showOwnerCol.value ? 86 : 0));

const multiAppInChips = computed(() => {
  const set = new Set(stats.value.by_card_type.map((x) => x.app_id));
  return set.size > 1;
});

const allTypesTotalCards = computed(() =>
  stats.value.by_card_type.reduce((acc, x) => acc + x.cards, 0),
);

const hasActiveFilters = computed(
  () =>
    timeField.value !== 'created' ||
    timePreset.value !== 'all' ||
    Boolean(selectedAppId.value) ||
    Boolean(selectedCardType.value) ||
    Boolean(status.value) ||
    Boolean(query.value.trim()),
);

function startOfDay(ts: number): number {
  const d = new Date(ts);
  d.setHours(0, 0, 0, 0);
  return d.getTime();
}

function endOfDay(ts: number): number {
  return startOfDay(ts) + 86400_000 - 1;
}

function resolveTimeBounds(): { start_at?: number; end_at?: number } {
  const now = Date.now();
  const today0 = startOfDay(now);
  if (timePreset.value === 'today') return { start_at: today0, end_at: endOfDay(now) };
  if (timePreset.value === '7d') return { start_at: today0 - 6 * 86400_000, end_at: endOfDay(now) };
  if (timePreset.value === '30d') return { start_at: today0 - 29 * 86400_000, end_at: endOfDay(now) };
  if (timePreset.value === 'month') {
    const d = new Date(today0);
    d.setDate(1);
    return { start_at: d.getTime(), end_at: endOfDay(now) };
  }
  if (timePreset.value === 'custom' && customRange.value) {
    const [s, e] = customRange.value;
    return { start_at: startOfDay(Math.min(s, e)), end_at: endOfDay(Math.max(s, e)) };
  }
  return {};
}

function buildQueryParams(forExport = false): URLSearchParams {
  const qs = new URLSearchParams();
  if (props.agentId !== undefined) {
    qs.set('owner_agent_id', String(props.agentId));
    if (scope.value === 'subtree' && props.hasSub) qs.set('include_sub', '1');
  } else {
    qs.set('agents_only', '1');
  }
  const { start_at, end_at } = resolveTimeBounds();
  qs.set('time_field', timeField.value);
  if (start_at !== undefined) qs.set('start_at', String(start_at));
  if (end_at !== undefined) qs.set('end_at', String(end_at));
  if (selectedAppId.value) qs.set('app_id', selectedAppId.value);
  if (selectedCardType.value) qs.set('card_type', selectedCardType.value);
  if (status.value) qs.set('status', status.value);
  if (query.value.trim()) qs.set('q', query.value.trim());
  if (!forExport) {
    qs.set('page', String(page.value));
    qs.set('pageSize', '20');
    qs.set('with_stats', '1');
  }
  return qs;
}

async function loadCards() {
  loading.value = true;
  try {
    const r = await adminApi.get<{ total: number; items: any[]; stats?: CardSalesStats }>(
      `/cards?${buildQueryParams(false)}`,
    );
    cards.value = r.items;
    total.value = r.total;
    if (r.stats) {
      stats.value = r.stats;
    }
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    loading.value = false;
  }
}

function reloadFromFirstPage() {
  page.value = 1;
  loadCards();
}

function setTimeField(val: TimeField) {
  timeField.value = val;
  if (val === 'activated' && status.value === 'unused') {
    status.value = '';
  }
  reloadFromFirstPage();
}

function selectPreset(val: TimePreset) {
  timePreset.value = val;
  if (val !== 'custom') customRange.value = null;
  reloadFromFirstPage();
}

function onCustomRangeChange(val: [number, number] | null) {
  customRange.value = val;
  timePreset.value = val ? 'custom' : 'all';
  reloadFromFirstPage();
}

function toggleCardTypeChip(cardType: string, appId?: string) {
  if (!cardType || (selectedCardType.value === cardType && (!appId || !multiAppInChips.value || selectedAppId.value === appId))) {
    selectedCardType.value = '';
  } else {
    selectedCardType.value = cardType;
    if (appId && multiAppInChips.value) {
      selectedAppId.value = appId;
    }
  }
  reloadFromFirstPage();
}

function resetFilters() {
  timeField.value = 'created';
  timePreset.value = 'all';
  customRange.value = null;
  selectedAppId.value = '';
  selectedCardType.value = '';
  status.value = '';
  query.value = '';
  reloadFromFirstPage();
}

async function exportCards(format: 'csv' | 'txt') {
  const qs = buildQueryParams(true);
  qs.set('format', format);
  const prefix = props.agentName ? `${props.agentName}-cards` : 'all-agent-cards';
  try {
    await adminApi.download('GET', `/cards/export?${qs}`, `${prefix}.${format}`);
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function execCardAction(card: any, action: 'freeze' | 'unfreeze' | 'ban' | 'unban' | 'unbind_all' | 'delete') {
  try {
    await adminApi.post('/cards/batch', { ids: [card.id], action });
    notify.success('操作已生效');
    await loadCards();
    emit('cards-changed');
  } catch (e: any) {
    notify.error(e.message);
  }
}

const columns = computed<DataTableColumns<any>>(() => [
  {
    title: '卡密凭证',
    key: 'card_key',
    minWidth: 196,
    render: (c) =>
      h('div', { style: 'display:flex;flex-direction:column;gap:2px;' }, [
        h('div', { style: 'display:flex;align-items:center;gap:4px;white-space:nowrap;' }, [
          h(
            'span',
            {
              class: 'mono',
              style: `font-size:12px;font-weight:500;${c.status === 'banned' ? 'text-decoration:line-through;opacity:0.55;' : ''}`,
            },
            c.card_key,
          ),
          h(CopyBtn, { text: c.card_key, label: '已复制卡密', tooltip: '复制卡密' }),
        ]),
        h(
          'span',
          { class: 'mono muted', style: 'font-size:11px;' },
          timeField.value === 'activated'
            ? `激活 ${fmtTime(c.activated_at)}`
            : `制卡 ${fmtTime(c.created_at)}`,
        ),
      ]),
  },
  ...(showAppCol.value
    ? [
        {
          title: '所属应用',
          key: 'app_id',
          width: 78,
          render: (c: any) => h(NTag, { size: 'small', bordered: false, class: 'mono' }, () => c.app_id),
        },
      ]
    : []),
  {
    title: '卡种',
    key: 'card_type',
    minWidth: 76,
    ellipsis: { tooltip: true },
  },
  {
    title: '状态',
    key: 'display_status',
    width: 74,
    render: (c) => {
      const m = CARD_STATUS_TAG[c.display_status] ?? { label: c.display_status, type: 'default' as const };
      return h(NTag, { size: 'small', bordered: false, type: m.type }, () => m.label);
    },
  },
  {
    title: '剩余时长',
    key: 'remaining',
    width: 98,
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
    width: 80,
    render: (c) => h('span', { class: 'mono text-secondary', style: 'font-size:12px;white-space:nowrap;' }, fmtYuan(c.cost)),
  },
  ...(showOwnerCol.value
    ? [
        {
          title: '归属代理',
          key: 'owner_name',
          width: 86,
          ellipsis: { tooltip: true },
          render: (c: any) =>
            c.owner_agent_id && c.owner_name
              ? h(
                  NButton,
                  {
                    text: true,
                    size: 'small',
                    type: 'primary',
                    style: 'font-size:12px;',
                    onClick: () => emit('select-agent', c.owner_agent_id),
                  },
                  () => c.owner_name,
                )
              : h('span', { class: 'muted' }, '—'),
        },
      ]
    : []),
  {
    title: '操作',
    key: 'actions',
    width: 148,
    fixed: 'right',
    render: (c) =>
      store.canWrite
        ? h('div', { style: 'display:inline-flex;align-items:center;gap:8px;white-space:nowrap;' }, [
            c.display_status !== 'banned'
              ? h(
                  NButton,
                  {
                    text: true,
                    size: 'small',
                    type: c.frozen_by ? 'warning' : 'default',
                    onClick: () => execCardAction(c, c.frozen_by ? 'unfreeze' : 'freeze'),
                  },
                  () => (c.frozen_by ? '解冻' : '冻结'),
                )
              : null,
            h(
              NButton,
              {
                text: true,
                size: 'small',
                type: c.status === 'banned' ? 'success' : 'error',
                onClick: () => execCardAction(c, c.status === 'banned' ? 'unban' : 'ban'),
              },
              () => (c.status === 'banned' ? '解封' : '封禁'),
            ),
            c.bound_devices > 0
              ? h(
                  NButton,
                  { text: true, size: 'small', type: 'primary', onClick: () => execCardAction(c, 'unbind_all') },
                  () => '解绑',
                )
              : null,
            h(
              NPopconfirm,
              { onPositiveClick: () => execCardAction(c, 'delete') },
              {
                trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '删除'),
                default: () => `确认删除卡密「${c.card_key}」？`,
              },
            ),
          ])
        : h('span', { class: 'muted' }, '只读'),
  },
]);

const scopeFooterHint = computed(() => {
  if (props.agentId === undefined) return '（全部代理商制作）';
  return scope.value === 'subtree' && props.hasSub ? '（含全部下级代理）' : '（仅该代理本人制作）';
});

watch(
  () => props.agentId,
  () => {
    scope.value = 'mine';
    selectedCardType.value = '';
    query.value = '';
    page.value = 1;
    loadCards();
  },
);

onMounted(() => {
  loadCards();
});

defineExpose({
  reload: loadCards,
  exportCards,
});
</script>

<template>
  <div class="acp-wrap">
    <!-- 筛选条：时间范围 + 代理范围 + 状态/关键词 -->
    <div class="acp-toolbar">
      <div class="acp-toolbar-row">
        <NRadioGroup
          v-if="agentId !== undefined && hasSub"
          :value="scope"
          size="small"
          @update:value="(v: 'mine' | 'subtree') => { scope = v; reloadFromFirstPage(); }"
        >
          <NRadioButton value="mine">仅本人</NRadioButton>
          <NRadioButton value="subtree">含下级</NRadioButton>
        </NRadioGroup>

        <NRadioGroup
          :value="timeField"
          size="small"
          @update:value="(v: TimeField) => setTimeField(v)"
        >
          <NRadioButton value="created">按制卡</NRadioButton>
          <NRadioButton value="activated">按激活</NRadioButton>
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
          type="daterange"
          size="small"
          clearable
          style="width: 214px;"
          @update:value="onCustomRangeChange"
        />
      </div>

      <div class="acp-toolbar-row">
        <NSelect
          v-if="store.apps.length > 1"
          :value="selectedAppId"
          :options="appOptions"
          size="small"
          style="width: 112px;"
          @update:value="(v: string) => { selectedAppId = v; reloadFromFirstPage(); }"
        />
        <NSelect
          :value="status"
          :options="statusOptions"
          size="small"
          style="width: 102px;"
          @update:value="(v: string) => { status = v; reloadFromFirstPage(); }"
        />
        <NInput
          v-model:value="query"
          size="small"
          clearable
          placeholder="搜卡密 / 备注 / 批次"
          style="width: 196px;"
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

    <!-- 同条件实时销量汇总条 + 可点击卡种筛选标签 -->
    <div class="acp-stats-strip">
      <div v-if="timeField === 'created'" class="acp-stats-metrics">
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
          <span class="acp-stat-label">未使用</span>
          <span class="acp-stat-val mono text-secondary">{{ stats.unused_cards }} 张</span>
        </div>
      </div>

      <div v-else class="acp-stats-metrics">
        <div class="acp-stat-item">
          <span class="acp-stat-label">激活销量</span>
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
          :class="{
            active:
              selectedCardType === item.card_type &&
              (!multiAppInChips || !selectedAppId || selectedAppId === item.app_id),
          }"
          @click="toggleCardTypeChip(item.card_type, item.app_id)"
        >
          <span>{{ multiAppInChips ? `${item.app_id} · ` : '' }}{{ item.card_type }}</span>
          <span class="mono acp-chip-num">{{ item.cards }}张 · {{ fmtYuan(item.amount) }}</span>
        </button>
      </div>
    </div>

    <!-- 卡密明细表格 -->
    <NDataTable
      class="acp-table"
      :columns="columns"
      :data="cards"
      :loading="loading"
      :row-key="(r: any) => r.id"
      :bordered="false"
      :scroll-x="tableScrollX"
      flex-height
      remote
    />

    <!-- 底部分页条（仅超出一页时展示，避免重复占据空间） -->
    <div v-if="total > 20" class="table-card-footer" style="min-height: 40px; padding: 6px 14px;">
      <span class="muted" style="font-size: 12px;">
        共 {{ total }} 张卡密{{ scopeFooterHint }}
      </span>
      <NPagination
        :page="page"
        :page-size="20"
        :item-count="total"
        size="small"
        @update:page="(p: number) => { page = p; loadCards(); }"
      />
    </div>
  </div>
</template>

<style scoped>
.acp-wrap {
  display: flex;
  flex-direction: column;
  flex: 1;
  min-height: 0;
}

.acp-toolbar {
  display: flex;
  flex-direction: column;
  gap: 8px;
  padding: 9px 14px;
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
  padding: 8px 14px;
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

.acp-table :deep(.n-data-table-th),
.acp-table :deep(.n-data-table-td) {
  padding-left: 10px;
  padding-right: 10px;
}
</style>

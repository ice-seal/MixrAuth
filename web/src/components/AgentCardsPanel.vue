<script setup lang="ts">
import type { DataTableColumns } from 'naive-ui'
import { NButton, NPopconfirm, NTag } from 'naive-ui'
import CopyBtn from '@/components/CopyBtn.vue'
import { fmtDuration, fmtTime, fmtYuan } from '@/lib/format'
import { consoleApi } from '@/service'
import { useAppStore, useAuthStore } from '@/store'
import { CARD_STATUS_TAG } from '@/theme/yingqing'
import { notify } from '@/ui/toast'

interface CardTypeSalesRow {
  app_id: string
  card_type: string
  cards: number
  active: number
  unused: number
  amount: number
}

interface CardSalesStats {
  total_cards: number
  active_cards: number
  valid_cards: number
  unused_cards: number
  activation_rate: number
  total_amount: number
  by_card_type: CardTypeSalesRow[]
}

type TimePreset = 'all' | 'today' | '7d' | '30d' | 'month' | 'custom'
type ActivationState = 'all' | 'activated' | 'unactivated'

const props = withDefaults(
  defineProps<{
    adminOnly?: boolean
    agentId?: number
    agentName?: string
    hasSub?: boolean
    scope?: 'mine' | 'subtree'
    hideScopeToggle?: boolean
    cardTypes?: Array<{ id?: number, card_type_id?: number, app_id: string, app_name?: string, name: string }>
  }>(),
  {
    adminOnly: false,
    hideScopeToggle: false,
  },
)

const emit = defineEmits<{
  'select-agent': [agentId: number]
  'cards-changed': []
  'update:scope': [value: 'mine' | 'subtree']
}>()

const appStore = useAppStore()
const authStore = useAuthStore()

const loading = ref(false)
const cards = ref<any[]>([])
const total = ref(0)
const page = ref(1)
const stats = ref<CardSalesStats>({
  total_cards: 0,
  active_cards: 0,
  valid_cards: 0,
  unused_cards: 0,
  activation_rate: 0,
  total_amount: 0,
  by_card_type: [],
})

const scope = ref<'mine' | 'subtree'>(props.scope ?? 'mine')
watch(() => props.scope, (next) => {
  if (next && next !== scope.value) {
    scope.value = next
    page.value = 1
    loadCards()
  }
})
const timePreset = ref<TimePreset>('all')
const customRange = ref<[number, number] | null>(null)
const activationState = ref<ActivationState>('all')
const selectedAppId = ref('')
const selectedCardType = ref('')
const query = ref('')

const activationStateOptions = [
  { label: '全部状态', value: 'all' },
  { label: '已激活', value: 'activated' },
  { label: '未激活', value: 'unactivated' },
]

const agentAppNameMap = computed(() => {
  const m = new Map<string, string>()
  for (const a of appStore.apps) {
    if (a.app_id)
      m.set(a.app_id, a.name || a.app_id)
  }
  for (const ct of props.cardTypes ?? []) {
    if (ct.app_id && ct.app_name)
      m.set(ct.app_id, ct.app_name)
  }
  return m
})

const distinctAgentApps = computed(() => {
  const set = new Set<string>()
  for (const ct of props.cardTypes ?? []) {
    if (ct.app_id)
      set.add(ct.app_id)
  }
  for (const item of stats.value.by_card_type) {
    if (item.app_id)
      set.add(item.app_id)
  }
  return [...set]
})

const showAppCol = computed(() => (authStore.isAgent ? distinctAgentApps.value.length > 1 : appStore.apps.length > 1))

const appOptions = computed(() => {
  if (authStore.isAgent) {
    return [
      { label: '全部应用', value: '' },
      ...distinctAgentApps.value.map(id => ({ label: agentAppNameMap.value.get(id) || id, value: id })),
    ]
  }
  return [
    { label: '全部应用', value: '' },
    ...appStore.apps.map(a => ({ label: a.name || a.app_id, value: a.app_id })),
  ]
})

const cardTypeOptions = computed(() => {
  const names = new Set<string>()
  for (const ct of props.cardTypes ?? []) {
    if (!selectedAppId.value || ct.app_id === selectedAppId.value)
      names.add(ct.name)
  }
  for (const item of stats.value.by_card_type) {
    if (!selectedAppId.value || item.app_id === selectedAppId.value)
      names.add(item.card_type)
  }
  return [
    { label: '全部卡类型', value: '' },
    ...[...names].map(name => ({ label: name, value: name })),
  ]
})

const showScopeToggle = computed(() => !props.adminOnly && Boolean(props.hasSub) && (authStore.isAgent || props.agentId !== undefined))
const showCost = computed(() => !props.adminOnly)
const showOwnerCol = computed(() => {
  if (props.adminOnly)
    return false
  if (authStore.isAgent)
    return scope.value === 'subtree' && Boolean(props.hasSub)
  return props.agentId === undefined || (scope.value === 'subtree' && Boolean(props.hasSub))
})

const allowFreeze = computed(() => authStore.hasPerm('cards:freeze'))
const allowBan = computed(() => authStore.hasPerm('cards:ban'))
const allowUnbind = computed(() => authStore.hasPerm('cards:unbind'))
const allowDelete = computed(() => authStore.hasPerm('cards:delete'))
const allowNote = computed(() => authStore.isAgent || authStore.hasPerm('cards:manage_advanced'))

const hasAnyRowAction = computed(() => allowFreeze.value || allowBan.value || allowUnbind.value || allowDelete.value || allowNote.value)

const tableScrollX = computed(
  () =>
    670
    + (showAppCol.value ? 136 : 0)
    + (showCost.value ? 92 : 0)
    + (showOwnerCol.value ? 96 : 0)
    + (hasAnyRowAction.value ? 174 : 0),
)

const hasActiveFilters = computed(
  () =>
    timePreset.value !== 'all'
    || activationState.value !== 'all'
    || Boolean(selectedAppId.value)
    || Boolean(selectedCardType.value)
    || Boolean(query.value.trim()),
)

function startOfDay(ts: number): number {
  const d = new Date(ts)
  d.setHours(0, 0, 0, 0)
  return d.getTime()
}

function endOfDay(ts: number): number {
  return startOfDay(ts) + 86400_000 - 1
}

function computePresetRange(preset: Exclude<TimePreset, 'all' | 'custom'>): [number, number] {
  const now = Date.now()
  const today0 = startOfDay(now)
  const todayEnd = endOfDay(now)
  if (preset === 'today')
    return [today0, todayEnd]
  if (preset === '7d')
    return [today0 - 6 * 86400_000, todayEnd]
  if (preset === '30d')
    return [today0 - 29 * 86400_000, todayEnd]
  const d = new Date(today0)
  d.setDate(1)
  return [d.getTime(), todayEnd]
}

function resolveTimeBounds(): { start_at?: number, end_at?: number } {
  if (timePreset.value === 'all' || !customRange.value)
    return {}
  const [s, e] = customRange.value
  return { start_at: Math.min(s, e), end_at: Math.max(s, e) }
}

function buildQueryParams(forExport = false): URLSearchParams {
  const qs = new URLSearchParams()

  if (authStore.isAgent) {
    const myId = authStore.userInfo?.id
    if (props.agentId !== undefined && props.agentId !== myId) {
      qs.set('owner_agent_id', String(props.agentId))
      if (scope.value === 'subtree' && props.hasSub)
        qs.set('include_sub', '1')
    }
    else {
      qs.set('scope', scope.value === 'subtree' && props.hasSub ? 'subtree' : 'mine')
    }
  }
  else if (props.adminOnly) {
    qs.set('admin_only', '1')
  }
  else if (props.agentId !== undefined) {
    qs.set('owner_agent_id', String(props.agentId))
    if (scope.value === 'subtree' && props.hasSub)
      qs.set('include_sub', '1')
  }
  else {
    qs.set('agents_only', '1')
  }

  if (activationState.value === 'activated') {
    qs.set('time_field', 'activated')
  }
  else {
    qs.set('time_field', 'created')
    if (activationState.value === 'unactivated')
      qs.set('status', 'unactivated')
  }

  const { start_at, end_at } = resolveTimeBounds()
  if (start_at !== undefined)
    qs.set('start_at', String(start_at))
  if (end_at !== undefined)
    qs.set('end_at', String(end_at))
  if (selectedAppId.value)
    qs.set('app_id', selectedAppId.value)
  if (selectedCardType.value)
    qs.set('card_type', selectedCardType.value)
  if (query.value.trim())
    qs.set('q', query.value.trim())
  if (!forExport) {
    qs.set('page', String(page.value))
    qs.set('pageSize', '20')
    qs.set('with_stats', '1')
  }
  return qs
}

async function loadCards() {
  loading.value = true
  try {
    const r = await consoleApi.get<{ total: number, items: any[], stats?: CardSalesStats }>(
      `/cards?${buildQueryParams(false)}`,
    )
    cards.value = r.items
    total.value = r.total
    if (r.stats)
      stats.value = r.stats
  }
  catch (e: any) {
    notify.error(e.message)
  }
  finally {
    loading.value = false
  }
}

function reloadFromFirstPage() {
  page.value = 1
  loadCards()
}

function selectPreset(val: TimePreset) {
  timePreset.value = val
  if (val === 'all') {
    customRange.value = null
  }
  else if (val !== 'custom') {
    customRange.value = computePresetRange(val)
  }
  reloadFromFirstPage()
}

function onCustomRangeChange(val: [number, number] | null) {
  customRange.value = val
  timePreset.value = val ? 'custom' : 'all'
  reloadFromFirstPage()
}

function resetFilters() {
  timePreset.value = 'all'
  customRange.value = null
  activationState.value = 'all'
  selectedAppId.value = ''
  selectedCardType.value = ''
  query.value = ''
  reloadFromFirstPage()
}

async function exportCards(format: 'csv' | 'txt') {
  const qs = buildQueryParams(true)
  qs.set('format', format)
  const prefix = props.adminOnly
    ? 'admin-direct-cards'
    : props.agentName
      ? `${props.agentName}-cards`
      : 'all-agent-cards'
  try {
    await consoleApi.download('GET', `/cards/export?${qs}`, `${prefix}.${format}`)
  }
  catch (e: any) {
    notify.error(e.message)
  }
}

async function execCardAction(
  card: any,
  action: 'freeze' | 'unfreeze' | 'ban' | 'unban' | 'unbind_all' | 'delete' | 'set_note',
  extra: Record<string, unknown> = {},
) {
  try {
    const res = await consoleApi.post<{ affected: number }>('/cards/batch', { ids: [card.id], action, ...extra })
    if (res.affected === 0) {
      notify.info('该卡密当前状态或权限不支持此操作')
    }
    else {
      notify.success('操作已生效')
    }
    await loadCards()
    emit('cards-changed')
  }
  catch (e: any) {
    notify.error(e.message)
  }
}

// 封禁弹窗（避免误点直接永久封禁）
const banModal = ref(false)
const banTarget = ref<any | null>(null)
const banSaving = ref(false)
const banForm = reactive({ hours: 0, reason: '', freeze: false })

function openBanModal(card: any) {
  banTarget.value = card
  banForm.hours = 0
  banForm.reason = ''
  banForm.freeze = false
  banModal.value = true
}

async function submitBan() {
  if (!banTarget.value)
    return
  banSaving.value = true
  try {
    await execCardAction(banTarget.value, 'ban', {
      ban_hours: (banForm.hours ?? 0) > 0 ? banForm.hours : 0,
      ban_reason: banForm.reason.trim(),
      ban_freeze: allowFreeze.value ? banForm.freeze : false,
    })
    banModal.value = false
  }
  finally {
    banSaving.value = false
  }
}

// 修改备注弹窗
const noteModal = ref(false)
const noteTarget = ref<any | null>(null)
const noteValue = ref('')
const noteSaving = ref(false)

function openNoteModal(card: any) {
  noteTarget.value = card
  noteValue.value = card.note || ''
  noteModal.value = true
}

async function submitNote() {
  if (!noteTarget.value)
    return
  noteSaving.value = true
  try {
    await execCardAction(noteTarget.value, 'set_note', { note: noteValue.value.trim() })
    noteModal.value = false
  }
  finally {
    noteSaving.value = false
  }
}

const columns = computed<DataTableColumns<any>>(() => [
  {
    title: '卡密凭证',
    key: 'card_key',
    width: 224,
    render: c =>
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
          minWidth: 136,
          ellipsis: { tooltip: true },
          render: (c: any) => h(NTag, { size: 'small', bordered: false }, () => agentAppNameMap.value.get(c.app_id) || c.app_id),
        },
      ]
    : []),
  {
    title: '卡种',
    key: 'card_type',
    minWidth: 120,
    ellipsis: { tooltip: true },
  },
  {
    title: '状态',
    key: 'display_status',
    width: 84,
    render: (c) => {
      const m = CARD_STATUS_TAG[c.display_status] ?? { label: c.display_status, type: 'default' as const }
      return h(NTag, { size: 'small', bordered: false, type: m.type }, () => m.label)
    },
  },
  {
    title: '激活时间',
    key: 'activated_at',
    width: 146,
    render: c =>
      c.activated_at
        ? h('span', { class: 'mono text-secondary', style: 'font-size:12px;white-space:nowrap;' }, fmtTime(c.activated_at))
        : h('span', { class: 'mono muted' }, '—'),
  },
  {
    title: '剩余时长',
    key: 'remaining',
    width: 96,
    render: c =>
      h(
        'span',
        { class: 'mono', style: 'font-size:12px;white-space:nowrap;' },
        c.status === 'unused' ? fmtDuration(c.duration_seconds) : fmtDuration(c.remaining_seconds),
      ),
  },
  ...(showCost.value
    ? [
        {
          title: '拿货成本',
          key: 'cost',
          width: 92,
          render: (c: any) =>
            h('span', { class: 'mono text-secondary', style: 'font-size:12px;white-space:nowrap;' }, fmtYuan(c.cost)),
        },
      ]
    : []),
  ...(showOwnerCol.value
    ? [
        {
          title: '归属代理',
          key: 'owner_name',
          minWidth: 96,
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
  ...(hasAnyRowAction.value
    ? [
        {
          title: '操作',
          key: 'actions',
          width: 174,
          align: 'right' as const,
          fixed: 'right' as const,
          render: (c: any) => {
            const canDeleteRow = allowDelete.value && (!authStore.isAgent || (c.status === 'unused' && !c.frozen_by))
            const isAppFrozen = c.frozen_by === 'app'
            const btns = [
              allowNote.value
                ? h(
                    NButton,
                    { text: true, size: 'small', onClick: () => openNoteModal(c) },
                    () => '备注',
                  )
                : null,
              allowFreeze.value && c.display_status !== 'banned' && !isAppFrozen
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
              allowBan.value
                ? h(
                    NButton,
                    {
                      text: true,
                      size: 'small',
                      type: c.status === 'banned' ? 'success' : 'error',
                      onClick: () => (c.status === 'banned' ? execCardAction(c, 'unban') : openBanModal(c)),
                    },
                    () => (c.status === 'banned' ? '解封' : '封禁'),
                  )
                : null,
              allowUnbind.value && c.bound_devices > 0
                ? h(
                    NButton,
                    { text: true, size: 'small', type: 'primary', onClick: () => execCardAction(c, 'unbind_all') },
                    () => '解绑',
                  )
                : null,
              canDeleteRow
                ? h(
                    NPopconfirm,
                    { onPositiveClick: () => execCardAction(c, 'delete') },
                    {
                      trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '删除'),
                      default: () => `确认删除卡密「${c.card_key}」？`,
                    },
                  )
                : null,
            ].filter(Boolean)

            return btns.length > 0
              ? h('div', { style: 'display:inline-flex;align-items:center;gap:6px;white-space:nowrap;' }, btns)
              : h('span', { class: 'muted' }, '—')
          },
        },
      ]
    : []),
])

const scopeFooterHint = computed(() => {
  if (props.adminOnly)
    return '（管理员直属生成）'
  if (authStore.isAdmin && props.agentId === undefined)
    return '（全部代理商制作）'
  return scope.value === 'subtree' && props.hasSub ? '（含全部下级代理）' : '（仅该代理本人制作）'
})

watch([() => props.agentId, () => props.adminOnly], () => {
  scope.value = 'mine'
  emit('update:scope', 'mine')
  selectedCardType.value = ''
  query.value = ''
  page.value = 1
  loadCards()
})

onMounted(() => {
  loadCards()
})

defineExpose({
  reload: loadCards,
  exportCards,
})
</script>

<template>
  <div class="acp-wrap">
    <!-- 统一紧凑流式筛选条：宽屏单行一气呵成，窄屏按「时间组 / 属性检索组」自然换行左对齐 -->
    <div class="acp-toolbar">
      <div class="acp-toolbar-group">
        <n-radio-group
          v-if="showScopeToggle && !hideScopeToggle"
          :value="scope"
          size="small"
          @update:value="(v: 'mine' | 'subtree') => { scope = v; emit('update:scope', v); reloadFromFirstPage(); }"
        >
          <n-radio-button value="mine">仅本人</n-radio-button>
          <n-radio-button value="subtree">含下级</n-radio-button>
        </n-radio-group>

        <n-radio-group
          :value="timePreset === 'custom' ? '' : timePreset"
          size="small"
          @update:value="(v: TimePreset) => selectPreset(v)"
        >
          <n-radio-button value="all">全部</n-radio-button>
          <n-radio-button value="today">今日</n-radio-button>
          <n-radio-button value="7d">近 7 天</n-radio-button>
          <n-radio-button value="30d">近 30 天</n-radio-button>
          <n-radio-button value="month">本月</n-radio-button>
        </n-radio-group>

        <n-date-picker
          :value="customRange"
          type="datetimerange"
          size="small"
          clearable
          format="yyyy/MM/dd HH:mm"
          start-placeholder="开始日期"
          end-placeholder="结束日期"
          style="width: 262px; max-width: 100%;"
          @update:value="onCustomRangeChange"
        />
      </div>

      <span class="toolbar-sep acp-sep" />

      <div class="acp-toolbar-group">
        <n-select
          v-if="showAppCol"
          :value="selectedAppId"
          :options="appOptions"
          size="small"
          style="width: 118px;"
          @update:value="(v: string) => { selectedAppId = v; selectedCardType = ''; reloadFromFirstPage(); }"
        />
        <n-select
          :value="activationState"
          :options="activationStateOptions"
          size="small"
          style="width: 102px;"
          @update:value="(v: ActivationState) => { activationState = v; reloadFromFirstPage(); }"
        />
        <n-select
          :value="selectedCardType"
          :options="cardTypeOptions"
          size="small"
          filterable
          style="width: 132px;"
          @update:value="(v: string) => { selectedCardType = v; reloadFromFirstPage(); }"
        />
        <n-input
          v-model:value="query"
          size="small"
          clearable
          placeholder="搜卡密 / 备注 / 批次"
          style="width: 192px;"
          @keyup.enter="reloadFromFirstPage"
          @clear="reloadFromFirstPage"
        >
          <template #prefix>
            <n-icon :size="13" class="muted"><Search /></n-icon>
          </template>
        </n-input>
        <n-button size="small" secondary @click="reloadFromFirstPage">查询</n-button>
        <n-button v-if="hasActiveFilters" size="small" quaternary @click="resetFilters">
          <template #icon><n-icon :size="13"><RotateCcw /></n-icon></template>
          重置
        </n-button>
      </div>
    </div>

    <!-- 单行实时销量汇总条 -->
    <div class="acp-stats-strip">
      <div v-if="activationState === 'all'" class="acp-stats-metrics">
        <div class="acp-stat-item">
          <span class="acp-stat-label">制卡数</span>
          <span class="acp-stat-val mono">{{ stats.total_cards }} 张</span>
        </div>
        <template v-if="showCost">
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">拿货额</span>
            <span class="acp-stat-val mono text-primary">{{ fmtYuan(stats.total_amount) }}</span>
          </div>
        </template>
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
        <template v-if="showCost">
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">对应拿货额</span>
            <span class="acp-stat-val mono text-primary">{{ fmtYuan(stats.total_amount) }}</span>
          </div>
        </template>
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
        <template v-if="showCost">
          <span class="acp-stat-sep" />
          <div class="acp-stat-item">
            <span class="acp-stat-label">对应拿货额</span>
            <span class="acp-stat-val mono text-primary">{{ fmtYuan(stats.total_amount) }}</span>
          </div>
        </template>
      </div>
    </div>

    <!-- 卡密明细：手机端切换 iOS 分组卡片列表 -->
    <div v-if="appStore.isMobile" class="sf-mobile-list">
      <div v-if="loading && cards.length === 0" class="sf-mobile-empty">加载中...</div>
      <div v-else-if="cards.length === 0" class="sf-mobile-empty">暂无卡密记录</div>
      <div v-for="c in cards" :key="c.id" class="sf-mobile-item">
        <div class="sf-mobile-top">
          <div class="flex-row" style="min-width: 0; gap: 6px; flex: 1;">
            <span
              class="sf-mobile-title mono"
              :style="c.status === 'banned' ? 'text-decoration: line-through; opacity: 0.55;' : ''"
            >
              {{ c.card_key }}
            </span>
            <CopyBtn :text="c.card_key" label="已复制卡密" />
          </div>
          <n-tag
            size="small"
            :bordered="false"
            :type="CARD_STATUS_TAG[c.display_status]?.type ?? 'default'"
            style="flex-shrink: 0;"
          >
            {{ CARD_STATUS_TAG[c.display_status]?.label ?? c.display_status }}
          </n-tag>
        </div>
        <div class="sf-mobile-meta">
          <span>{{ c.card_type }}</span>
          <span class="mono">{{ c.status === 'unused' ? fmtDuration(c.duration_seconds) : fmtDuration(c.remaining_seconds) }}</span>
          <span v-if="showCost && c.cost_price != null" class="mono text-primary">{{ fmtYuan(c.cost_price) }}</span>
          <span v-if="c.note" class="truncate" style="max-width: 180px;">备注: {{ c.note }}</span>
        </div>
        <div class="sf-mobile-actions">
          <span class="mono muted" style="font-size: 11.5px;">{{ fmtTime(c.created_at) }}</span>
          <div class="flex-row" style="gap: 10px;">
            <n-button
              v-if="allowFreeze && c.status !== 'banned' && c.frozen_by !== 'app'"
              text
              size="small"
              :type="c.frozen_by ? 'success' : 'warning'"
              @click="execCardAction(c, c.frozen_by ? 'unfreeze' : 'freeze')"
            >
              {{ c.frozen_by ? '解冻' : '冻结' }}
            </n-button>
            <n-button
              v-if="allowUnbind && c.bound_devices > 0"
              text
              size="small"
              type="primary"
              @click="execCardAction(c, 'unbind_all')"
            >
              解绑
            </n-button>
            <n-button
              v-if="allowBan"
              text
              size="small"
              :type="c.status === 'banned' ? 'success' : 'error'"
              @click="c.status === 'banned' ? execCardAction(c, 'unban') : openBanModal(c)"
            >
              {{ c.status === 'banned' ? '解封' : '封禁' }}
            </n-button>
          </div>
        </div>
      </div>
    </div>

    <!-- 桌面端卡密明细表格 -->
    <n-data-table
      v-else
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

    <!-- 底部分页条（仅超出一页时展示） -->
    <div v-if="total > 20" class="table-card-footer" style="min-height: 40px; padding: 6px 14px;">
      <span class="muted" style="font-size: 12px;">
        共 {{ total }} 张卡密{{ scopeFooterHint }}
      </span>
      <n-pagination
        :page="page"
        :page-size="20"
        :item-count="total"
        size="small"
        @update:page="(p: number) => { page = p; loadCards(); }"
      />
    </div>

    <!-- 封禁弹窗 -->
    <n-modal v-model:show="banModal" preset="card" :title="`封禁卡密 · ${banTarget?.card_key || ''}`" style="width: 420px; max-width: 92vw;">
      <n-form label-placement="top" size="small">
        <n-form-item label="封禁时长（小时，填 0 为永久封禁）">
          <n-input-number v-model:value="banForm.hours" :min="0" :max="87600" style="width: 100%;" />
        </n-form-item>
        <n-form-item label="封禁原因（可选，将返回给客户端）">
          <n-input v-model:value="banForm.reason" placeholder="如：违规共享卡密" :maxlength="200" />
        </n-form-item>
        <div v-if="allowFreeze" class="soft-panel flex-between">
          <div>
            <div style="font-size: 13px; font-weight: 500;">封禁期间暂停倒计时</div>
            <div class="muted" style="font-size: 12px;">解封时自动补回封禁期间消耗的时长</div>
          </div>
          <n-switch v-model:value="banForm.freeze" />
        </div>
      </n-form>
      <template #footer>
        <div style="display: flex; justify-content: flex-end; gap: 8px;">
          <n-button secondary @click="banModal = false">取消</n-button>
          <n-button type="error" :loading="banSaving" @click="submitBan">确认封禁</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 修改备注弹窗 -->
    <n-modal v-model:show="noteModal" preset="card" :title="`修改备注 · ${noteTarget?.card_key || ''}`" style="width: 400px; max-width: 92vw;">
      <n-form label-placement="top" size="small">
        <n-form-item label="卡密备注" :show-feedback="false">
          <n-input v-model:value="noteValue" placeholder="填写客户昵称、订单号或售后备注" :maxlength="200" @keyup.enter="submitNote" />
        </n-form-item>
      </n-form>
      <template #footer>
        <div style="display: flex; justify-content: flex-end; gap: 8px;">
          <n-button secondary @click="noteModal = false">取消</n-button>
          <n-button type="primary" :loading="noteSaving" @click="submitNote">保存备注</n-button>
        </div>
      </template>
    </n-modal>
  </div>
</template>

<style scoped>
.acp-wrap {
  display: flex;
  flex-direction: column;
  flex: 1;
  min-height: 0;
  overflow: hidden;
}

.acp-toolbar {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 8px;
  padding: 9px 16px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.acp-toolbar-group {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 8px;
}

@media (max-width: 1560px) {
  .acp-sep {
    display: none;
  }
}

.acp-stats-strip {
  display: flex;
  align-items: center;
  padding: 8px 16px;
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

.acp-table {
  flex: 1;
  min-height: 0;
}

.acp-table :deep(.n-data-table-th),
.acp-table :deep(.n-data-table-td) {
  padding-left: 12px;
  padding-right: 12px;
}

@media (max-width: 768px) {
  .acp-toolbar {
    padding: 10px 12px;
  }
  .acp-stats-strip {
    padding: 8px 12px;
  }
}
</style>

<script setup lang="ts">
import type { DataTableColumns, TabsInst, TreeOption } from 'naive-ui'
import {
  ChevronsUpDown,
  Download,
  Megaphone,
  Network,
  Pencil,
  Plus,
  Search,
  Send,
  Shield,
  Sparkles,
  Trash2,
  UserCheck,
  UserPlus,
  Wallet,
} from 'lucide-vue-next'
import { NButton, NIcon, NPopconfirm, NTag } from 'naive-ui'
import AgentCardsPanel from '@/components/AgentCardsPanel.vue'
import { AGENT_CAP_LABELS, fmtTime, fmtYuan } from '@/lib/format'
import { consoleApi } from '@/service'
import { useAuthStore } from '@/store'
import { confirmAction, notify } from '@/ui/toast'

interface AgentPermItem {
  card_type_id: number
  price: number | null
  app_id: string
  app_name: string
  name: string
  duration_seconds: number | null
  base_price: number
  effective_price: number
  points: number
  max_devices: number
  agent_allowed: number
  enabled: number
}

interface AgentItem {
  id: number
  username: string
  nickname: string
  status: 'enabled' | 'frozen'
  parent_id: number | null
  parent_username?: string | null
  level: number
  balance: number
  max_sub_agents: number
  expire_at?: number | null
  note: string
  caps: string[]
  perms: AgentPermItem[]
  card_count: number
  sub_agent_count: number
  created_at?: number
}

type TreeKey = 'admin' | 'root' | 'self' | number

const router = useRouter()
const authStore = useAuthStore()

const isAdmin = computed(() => authStore.isAdmin)
const isAgent = computed(() => authStore.isAgent)
const canManageAgents = computed(() => authStore.hasPerm('agents:manage'))
const canDeleteAgents = computed(() => authStore.hasPerm('agents:delete'))
const canAdjustBalance = computed(() => authStore.hasPerm('agents:balance_adjust'))
const canTransfer = computed(() => authStore.hasPerm('agents:transfer'))
const canReadNotices = computed(() => authStore.hasPerm('agents:notices:read'))
const canWriteNotices = computed(() => authStore.hasPerm('agents:notices:write'))

const showTree = computed(() => isAdmin.value || canManageAgents.value)

const agents = ref<AgentItem[]>([])
const selfNode = ref<AgentItem | null>(null)
const agentTotal = ref(0)
const adminCardCount = ref(0)
const myCardCount = ref(0)
const agentSearch = ref('')
const selectedKey = ref<TreeKey>(isAdmin.value ? 'root' : 'self')
const expandedKeys = ref<Array<string | number>>(isAdmin.value ? ['root'] : ['self'])
const detailTab = ref<'cards' | 'ledger'>('cards')
const detailTabsRef = ref<TabsInst | null>(null)
const cardsPanelRef = ref<InstanceType<typeof AgentCardsPanel> | null>(null)

// 授权可用卡种池（管理员为全站支持代理的卡种；代理为本人已授权的卡种）
const allCardTypes = ref<Array<{ id: number, app_id: string, name: string, price: number }>>([])
const allPlatformCardTypes = ref<Array<{ id: number, app_id: string, name: string, price: number }>>([])

// 余额流水（管理员在代理工作台内切换查看）
const ledger = ref<any[]>([])
const ledgerTotal = ref(0)
const ledgerPage = ref(1)
const ledgerLoading = ref(false)

// 代理公告抽屉（管理员）
const notices = ref<any[]>([])
const noticeDrawerOpen = ref(false)
const noticeFormOpen = ref(false)
const noticeForm = reactive({
  id: 0,
  title: '',
  content: '',
  type: 'info' as 'info' | 'warning' | 'popup',
  enabled: true,
  sort: 0,
})

const agentMap = computed(() => {
  const m = new Map<number, AgentItem>()
  for (const a of agents.value)
    m.set(a.id, a)
  return m
})

const rootAgents = computed(() =>
  agents.value.filter(a => !a.parent_id || !agentMap.value.has(a.parent_id)),
)

const totalAgentCards = computed(() => agents.value.reduce((acc, a) => acc + (a.card_count || 0), 0))

const selectedAgent = computed<AgentItem | null>(() => {
  if (selectedKey.value === 'self')
    return selfNode.value
  if (typeof selectedKey.value === 'number')
    return agentMap.value.get(selectedKey.value) ?? null
  return null
})

const isSelfSelected = computed(() => selectedKey.value === 'self')
const isAdminDirectSelected = computed(() => selectedKey.value === 'admin')
const isAllAgentsSelected = computed(() => selectedKey.value === 'root')

const isDirectSubOfMe = computed(() =>
  isAgent.value && selectedAgent.value !== null && !isSelfSelected.value && selectedAgent.value.parent_id === authStore.userInfo?.id,
)

const canCreateSubUnderSelf = computed(() => {
  if (!isAgent.value || !canManageAgents.value || !selfNode.value)
    return false
  return selfNode.value.max_sub_agents > 0 && selfNode.value.sub_agent_count < selfNode.value.max_sub_agents
})

const parentAgent = computed<AgentItem | null>(() => {
  const pid = selectedAgent.value?.parent_id
  if (!pid)
    return null
  if (selfNode.value && pid === selfNode.value.id)
    return selfNode.value
  return agentMap.value.get(pid) ?? null
})

const treeData = computed<TreeOption[]>(() => {
  const childrenMap = new Map<number, AgentItem[]>()
  for (const a of agents.value) {
    if (a.parent_id && agentMap.value.has(a.parent_id)) {
      const list = childrenMap.get(a.parent_id) ?? []
      list.push(a)
      childrenMap.set(a.parent_id, list)
    }
  }
  const toOption = (a: AgentItem): TreeOption => {
    const kids = childrenMap.get(a.id) ?? []
    return {
      key: a.id,
      label: a.username,
      agent: a,
      children: kids.length > 0 ? kids.map(toOption) : undefined,
    }
  }

  if (isAdmin.value) {
    return [
      { key: 'admin', label: '管理员直属', isAdminNode: true },
      {
        key: 'root',
        label: '全部代理',
        isRootNode: true,
        children: rootAgents.value.map(toOption),
      },
    ]
  }

  return [
    {
      key: 'self',
      label: selfNode.value?.username || authStore.userInfo?.username || '本人',
      isSelfNode: true,
      children: rootAgents.value.map(toOption),
    },
  ]
})

const allExpandableKeys = computed<Array<string | number>>(() => {
  const rootKey = isAdmin.value ? 'root' : 'self'
  const keys: Array<string | number> = [rootKey]
  const parentIds = new Set<number>()
  for (const a of agents.value) {
    if (a.parent_id && agentMap.value.has(a.parent_id))
      parentIds.add(a.parent_id)
  }
  for (const id of parentIds)
    keys.push(id)
  return keys
})

const isAllExpanded = computed(
  () => allExpandableKeys.value.length > 1 && allExpandableKeys.value.every(k => expandedKeys.value.includes(k)),
)

function toggleExpandAll() {
  const rootKey = isAdmin.value ? 'root' : 'self'
  expandedKeys.value = isAllExpanded.value ? [rootKey] : [...allExpandableKeys.value]
}

function selectNode(key: TreeKey) {
  selectedKey.value = key
  if (typeof key === 'number') {
    const ag = agentMap.value.get(key)
    if (ag) {
      const next = new Set(expandedKeys.value)
      next.add(isAdmin.value ? 'root' : 'self')
      let pid = ag.parent_id
      while (pid && agentMap.value.has(pid)) {
        next.add(pid)
        pid = agentMap.value.get(pid)!.parent_id
      }
      expandedKeys.value = [...next]
    }
  }
}

function handleCardOwnerClick(agentId: number) {
  if (isAgent.value && agentId === authStore.userInfo?.id) {
    selectNode('self')
    return
  }
  if (agentMap.value.has(agentId))
    selectNode(agentId)
}

function filterTreeNode(pattern: string, option: TreeOption): boolean {
  const q = pattern.trim().toLowerCase()
  if (!q)
    return true
  if (option.isRootNode)
    return false
  if (option.isAdminNode)
    return '管理员直属'.includes(q)
  if (option.isSelfNode)
    return (selfNode.value?.username || '').toLowerCase().includes(q) || '本人'.includes(q)
  const ag = option.agent as AgentItem | undefined
  if (!ag)
    return false
  return (
    ag.username.toLowerCase().includes(q)
    || (ag.nickname || '').toLowerCase().includes(q)
    || (ag.note || '').toLowerCase().includes(q)
  )
}

function renderTreePrefix({ option }: { option: TreeOption }) {
  if (option.isAdminNode)
    return h(NIcon, { size: 15, class: 'text-primary' }, { default: () => h(Shield) })
  if (option.isRootNode)
    return h(NIcon, { size: 15, class: 'text-primary' }, { default: () => h(Network) })
  if (option.isSelfNode)
    return h(NIcon, { size: 15, class: 'text-primary' }, { default: () => h(UserCheck) })
  const ag = option.agent as AgentItem | undefined
  if (!ag)
    return null
  return h('span', {
    class: 'agent-node-dot',
    style: { backgroundColor: ag.status === 'enabled' ? 'var(--yq-success)' : 'var(--yq-danger)' },
  })
}

function renderTreeLabel({ option }: { option: TreeOption }) {
  if (option.isAdminNode)
    return h('span', { style: 'font-weight: 600;' }, '管理员直属')
  if (option.isRootNode)
    return h('span', { style: 'font-weight: 600;' }, '全部代理')
  if (option.isSelfNode) {
    return h('span', { class: 'agent-node-label' }, [
      h('span', { style: 'font-weight: 600;' }, selfNode.value?.username || authStore.userInfo?.username || '本人'),
      h(NTag, { size: 'tiny', bordered: false, type: 'primary' }, () => '本人'),
    ])
  }
  const ag = option.agent as AgentItem | undefined
  if (!ag)
    return String(option.label ?? '')
  const showNick = Boolean(ag.nickname && ag.nickname !== ag.username)
  return h('span', { class: 'agent-node-label' }, [
    h('span', { class: 'agent-node-name' }, ag.username),
    showNick ? h('span', { class: 'agent-node-nick muted' }, ag.nickname) : null,
  ])
}

function renderTreeSuffix({ option }: { option: TreeOption }) {
  if (option.isAdminNode)
    return h('span', { class: 'mono muted', style: 'font-size: 11.5px; white-space: nowrap; flex-shrink: 0;' }, `${adminCardCount.value}张`)
  if (option.isRootNode)
    return h('span', { class: 'mono muted', style: 'font-size: 11.5px; white-space: nowrap; flex-shrink: 0;' }, String(agentTotal.value))
  if (option.isSelfNode)
    return h('span', { class: 'mono muted', style: 'font-size: 11.5px; white-space: nowrap; flex-shrink: 0;' }, `${myCardCount.value}张`)
  const ag = option.agent as AgentItem | undefined
  if (!ag)
    return null
  return h('span', { class: 'mono muted', style: 'font-size: 11px; white-space: nowrap; flex-shrink: 0;' }, `L${ag.level}`)
}

const activeCardTypesForPanel = computed(() => {
  if (isAdminDirectSelected.value)
    return allPlatformCardTypes.value
  if (isAllAgentsSelected.value)
    return allCardTypes.value
  return selectedAgent.value?.perms.map(p => ({ card_type_id: p.card_type_id, app_id: p.app_id, name: p.name })) ?? allCardTypes.value
})

const activePanelAgentId = computed<number | undefined>(() => {
  if (isAdminDirectSelected.value || isAllAgentsSelected.value)
    return undefined
  if (isSelfSelected.value)
    return authStore.userInfo?.id
  return selectedAgent.value?.id
})

const activePanelAgentName = computed<string | undefined>(() => {
  if (isAdminDirectSelected.value || isAllAgentsSelected.value)
    return undefined
  return selectedAgent.value?.username
})

const activePanelHasSub = computed<boolean>(() => {
  if (isAdminDirectSelected.value || isAllAgentsSelected.value)
    return false
  return (selectedAgent.value?.sub_agent_count ?? 0) > 0
})

async function loadCardTypes() {
  try {
    const list = await consoleApi.get<any[]>('/card-types')
    if (isAdmin.value) {
      allPlatformCardTypes.value = list.map(ct => ({ id: ct.id, app_id: ct.app_id, name: ct.name, price: ct.price ?? 0 }))
      allCardTypes.value = list
        .filter(ct => ct.agent_allowed && ct.enabled)
        .map(ct => ({ id: ct.id, app_id: ct.app_id, name: ct.name, price: ct.price ?? 0 }))
    }
    else {
      allCardTypes.value = list.map(ct => ({
        id: ct.card_type_id,
        app_id: ct.app_id,
        name: ct.name,
        price: ct.effective_price ?? ct.base_price ?? 0,
      }))
    }
  }
  catch {
    allCardTypes.value = []
  }
}

async function loadAgents() {
  try {
    const r = await consoleApi.get<{
      kind: 'admin' | 'agent'
      total: number
      items: AgentItem[]
      admin_card_count?: number
      my_card_count?: number
      self?: AgentItem
    }>('/agents?pageSize=1000')
    agents.value = r.items
    agentTotal.value = r.total
    adminCardCount.value = r.admin_card_count ?? 0
    myCardCount.value = r.my_card_count ?? 0
    if (r.self) {
      selfNode.value = r.self
      authStore.syncAgentBalance(r.self.balance)
    }
    if (typeof selectedKey.value === 'number' && !r.items.some(a => a.id === selectedKey.value)) {
      selectedKey.value = isAdmin.value ? 'root' : 'self'
    }
  }
  catch (e: any) {
    notify.error(e.message)
  }
}

async function loadLedger() {
  if (!isAdmin.value || isAdminDirectSelected.value)
    return
  ledgerLoading.value = true
  try {
    const qs = new URLSearchParams({ page: String(ledgerPage.value), pageSize: '20' })
    if (typeof selectedKey.value === 'number')
      qs.set('agent_id', String(selectedKey.value))
    const r = await consoleApi.get<{ total: number, items: any[] }>(`/balance-logs?${qs}`)
    ledgerTotal.value = r.total
    ledger.value = r.items
  }
  catch (e: any) {
    notify.error(e.message)
  }
  finally {
    ledgerLoading.value = false
  }
}

async function loadNotices() {
  if (!canReadNotices.value)
    return
  try {
    notices.value = await consoleApi.get('/agent-notices')
  }
  catch {
    /* ignore */
  }
}

const mountedReady = ref(false)

watch(selectedKey, () => {
  detailTab.value = 'cards'
  ledgerPage.value = 1
  if (mountedReady.value && isAdmin.value && !isAdminDirectSelected.value) {
    loadLedger()
  }
  nextTick(() => detailTabsRef.value?.syncBarPosition())
})

watch(agentSearch, (val) => {
  if (val.trim())
    expandedKeys.value = [...allExpandableKeys.value]
})

onMounted(async () => {
  await Promise.all([loadCardTypes(), loadAgents(), loadNotices()])
  mountedReady.value = true
  if (isAdmin.value)
    await loadLedger()
})

// ==================== 创建 / 编辑代理（含调价与权限） ====================
const agentModal = ref(false)
const agentEditingId = ref<number | null>(null)
const agentSaving = ref(false)
const agentForm = reactive({
  username: '',
  password: '',
  nickname: '',
  parent_id: null as number | null,
  balance_yuan: 0,
  max_sub_agents: 0,
  status: 'enabled' as 'enabled' | 'frozen',
  note: '',
  caps: ['ban', 'unbind', 'freeze'] as string[],
  perms: {} as Record<number, { enabled: boolean, price_yuan: number }>,
})

const availableCaps = computed(() => {
  const all = Object.entries(AGENT_CAP_LABELS).map(([value, label]) => ({ value, label }))
  if (isAdmin.value) {
    if (agentForm.parent_id) {
      const p = agentMap.value.get(agentForm.parent_id)
      if (p)
        return all.filter(c => p.caps.includes(c.value))
    }
    return all
  }
  const myCaps = new Set(selfNode.value?.caps ?? [])
  return all.filter(c => myCaps.has(c.value))
})

const floorPriceMap = computed(() => {
  const m = new Map<number, number>()
  if (isAgent.value && selfNode.value) {
    for (const p of selfNode.value.perms)
      m.set(p.card_type_id, p.effective_price)
    return m
  }
  const pid = agentForm.parent_id
  if (pid) {
    const p = agentMap.value.get(pid)
    if (p) {
      for (const perm of p.perms)
        m.set(perm.card_type_id, perm.effective_price)
    }
  }
  return m
})

const modalCardTypes = computed(() => {
  if (isAgent.value)
    return allCardTypes.value
  if (agentForm.parent_id) {
    const p = agentMap.value.get(agentForm.parent_id)
    if (p)
      return allCardTypes.value.filter(ct => p.perms.some(pm => pm.card_type_id === ct.id))
  }
  return allCardTypes.value
})

const parentOptions = computed(() => [
  { label: '顶级一级代理（平台直属）', value: null as any },
  ...agents.value
    .filter(a => a.level < 3 && a.id !== agentEditingId.value)
    .map(a => ({ label: `L${a.level} · ${a.username}`, value: a.id })),
])

function openCreateAgent(parentId: number | null = null) {
  agentEditingId.value = null
  agentForm.username = ''
  agentForm.password = ''
  agentForm.nickname = ''
  agentForm.parent_id = isAdmin.value ? parentId : (authStore.userInfo?.id ?? null)
  agentForm.balance_yuan = 0
  agentForm.max_sub_agents = isAdmin.value && !parentId ? 10 : 0
  agentForm.status = 'enabled'
  agentForm.note = ''
  const defaultCaps = ['ban', 'unbind', 'freeze']
  const allowedCapVals = new Set(availableCaps.value.map(c => c.value))
  agentForm.caps = defaultCaps.filter(c => allowedCapVals.has(c))
  agentForm.perms = {}
  for (const ct of allCardTypes.value) {
    const floor = floorPriceMap.value.get(ct.id) ?? ct.price
    agentForm.perms[ct.id] = { enabled: true, price_yuan: floor / 100 }
  }
  agentModal.value = true
}

function openEditAgent(ag: AgentItem) {
  agentEditingId.value = ag.id
  agentForm.username = ag.username
  agentForm.password = ''
  agentForm.nickname = ag.nickname
  agentForm.parent_id = ag.parent_id
  agentForm.balance_yuan = ag.balance / 100
  agentForm.max_sub_agents = ag.max_sub_agents
  agentForm.status = ag.status
  agentForm.note = ag.note || ''
  agentForm.caps = [...ag.caps]
  agentForm.perms = {}
  const existing = new Map(ag.perms.map(p => [p.card_type_id, p.effective_price]))
  for (const ct of allCardTypes.value) {
    const floor = floorPriceMap.value.get(ct.id) ?? ct.price
    agentForm.perms[ct.id] = {
      enabled: existing.has(ct.id),
      price_yuan: (existing.get(ct.id) ?? floor) / 100,
    }
  }
  agentModal.value = true
}

watch(() => agentForm.parent_id, () => {
  if (!agentModal.value)
    return
  // 切换上级代理时自动裁剪上级不具备的权限，并把低于上级拿货底价的单价自动抬升至底价
  const allowedCapVals = new Set(availableCaps.value.map(c => c.value))
  agentForm.caps = agentForm.caps.filter(c => allowedCapVals.has(c))
  for (const ct of allCardTypes.value) {
    const floorYuan = (floorPriceMap.value.get(ct.id) ?? ct.price) / 100
    const cur = agentForm.perms[ct.id]
    if (!cur) {
      agentForm.perms[ct.id] = { enabled: false, price_yuan: floorYuan }
    }
    else if ((cur.price_yuan ?? 0) < floorYuan) {
      cur.price_yuan = floorYuan
    }
  }
})

async function saveAgent() {
  agentSaving.value = true
  try {
    const allowedCapVals = new Set(availableCaps.value.map(c => c.value))
    const cleanCaps = agentForm.caps.filter(c => allowedCapVals.has(c))
    const perms = modalCardTypes.value
      .filter(ct => agentForm.perms[ct.id]?.enabled)
      .map((ct) => {
        const floor = floorPriceMap.value.get(ct.id) ?? ct.price
        const raw = agentForm.perms[ct.id]?.price_yuan
        const priceFen = raw === null || raw === undefined ? floor : Math.max(0, Math.round(raw * 100))
        return { card_type_id: ct.id, price: priceFen }
      })
    if (agentEditingId.value) {
      await consoleApi.put(`/agents/${agentEditingId.value}`, {
        nickname: agentForm.nickname.trim(),
        password: agentForm.password || undefined,
        status: agentForm.status,
        max_sub_agents: isAdmin.value ? Math.max(0, Math.floor(agentForm.max_sub_agents ?? 0)) : undefined,
        note: agentForm.note,
        caps: cleanCaps,
        perms,
      })
      notify.success('代理资料与拿货价已更新')
    }
    else {
      if (!agentForm.username.trim() || agentForm.password.length < 6) {
        agentSaving.value = false
        return notify.error('请填写用户名及至少 6 位初始密码')
      }
      const created = await consoleApi.post<{ id: number }>('/agents', {
        username: agentForm.username.trim(),
        password: agentForm.password,
        nickname: agentForm.nickname.trim(),
        parent_id: isAdmin.value ? agentForm.parent_id : undefined,
        balance: Math.max(0, Math.round((agentForm.balance_yuan ?? 0) * 100)),
        max_sub_agents: isAdmin.value ? Math.max(0, Math.floor(agentForm.max_sub_agents ?? 0)) : 0,
        note: agentForm.note,
        caps: cleanCaps,
        perms,
      })
      notify.success('代理创建成功')
      await loadAgents()
      selectNode(created.id)
      agentModal.value = false
      agentSaving.value = false
      return
    }
    agentModal.value = false
    await loadAgents()
  }
  catch (e: any) {
    notify.error(e.message)
  }
  finally {
    agentSaving.value = false
  }
}

async function removeAgent(ag: AgentItem) {
  if (
    !(await confirmAction({
      title: `删除代理 ${ag.username}`,
      message: '删除后该代理无法登录，其历史制卡与流水保留备查。',
      confirmText: '确认删除',
      danger: true,
    }))
  ) {
    return
  }
  try {
    await consoleApi.del(`/agents/${ag.id}`)
    notify.success('代理已删除')
    await loadAgents()
  }
  catch (e: any) {
    notify.error(e.message)
  }
}

// ==================== 资金：管理员加扣款 / 代理下级划转 ====================
const fundModal = ref(false)
const fundMode = ref<'adjust' | 'transfer'>('adjust')
const fundTarget = ref<AgentItem | null>(null)
const fundForm = reactive({ amount_yuan: 100, note: '' })
const fundBusy = ref(false)

function openFundModal(ag: AgentItem, mode: 'adjust' | 'transfer') {
  fundTarget.value = ag
  fundMode.value = mode
  fundForm.amount_yuan = 100
  fundForm.note = ''
  fundModal.value = true
}

async function submitFund() {
  if (!fundTarget.value)
    return
  fundBusy.value = true
  try {
    const fen = Math.round((fundForm.amount_yuan || 0) * 100)
    if (fundMode.value === 'adjust') {
      if (fen === 0) {
        fundBusy.value = false
        return notify.error('调整金额不能为 0')
      }
      await consoleApi.post(`/agents/${fundTarget.value.id}/balance`, { delta: fen, note: fundForm.note })
      notify.success('余额调整已入账')
    }
    else {
      if (fen <= 0) {
        fundBusy.value = false
        return notify.error('划转金额必须大于 0')
      }
      const res = await consoleApi.post<{ balance: number, child_balance: number }>(`/agents/${fundTarget.value.id}/transfer`, {
        amount: fen,
        note: fundForm.note,
      })
      authStore.syncAgentBalance(res.balance)
      notify.success(`已向 ${fundTarget.value.username} 划转 ${fmtYuan(fen)}`)
    }
    fundModal.value = false
    await loadAgents()
    if (isAdmin.value)
      await loadLedger()
  }
  catch (e: any) {
    notify.error(e.message)
  }
  finally {
    fundBusy.value = false
  }
}

// ==================== 代理公告（管理员抽屉） ====================
function openNoticeEditor(n?: any) {
  noticeForm.id = n?.id ?? 0
  noticeForm.title = n?.title ?? ''
  noticeForm.content = n?.content ?? ''
  noticeForm.type = n?.type ?? 'info'
  noticeForm.enabled = n ? Boolean(n.enabled) : true
  noticeForm.sort = n?.sort ?? 0
  noticeFormOpen.value = true
}

async function saveNotice() {
  if (!noticeForm.title.trim())
    return notify.error('请输入公告标题')
  try {
    if (noticeForm.id) {
      await consoleApi.put(`/agent-notices/${noticeForm.id}`, noticeForm)
    }
    else {
      await consoleApi.post('/agent-notices', noticeForm)
    }
    notify.success('公告已保存')
    noticeFormOpen.value = false
    await loadNotices()
  }
  catch (e: any) {
    notify.error(e.message)
  }
}

async function delNotice(id: number) {
  try {
    await consoleApi.del(`/agent-notices/${id}`)
    notify.success('已删除公告')
    await loadNotices()
  }
  catch (e: any) {
    notify.error(e.message)
  }
}

const REASON_LABEL: Record<string, { label: string, type: 'success' | 'info' | 'warning' | 'error' | 'default' }> = {
  recharge: { label: '管理员充值', type: 'success' },
  deduct: { label: '管理员扣款', type: 'error' },
  make_cards: { label: '制卡扣费', type: 'warning' },
  transfer_in: { label: '上级划入', type: 'success' },
  transfer_out: { label: '划转下级', type: 'info' },
}

const ledgerColumns = computed<DataTableColumns<any>>(() => [
  {
    title: '时间',
    key: 'created_at',
    width: 148,
    render: l => h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, fmtTime(l.created_at)),
  },
  ...(isAllAgentsSelected.value
    ? [{
        title: '代理账号',
        key: 'username',
        width: 112,
        render: (l: any) => h('span', { class: 'mono', style: 'font-size:12px;' }, l.username || `#${l.agent_id}`),
      }]
    : []),
  {
    title: '类型',
    key: 'reason',
    width: 102,
    render: (l) => {
      const m = REASON_LABEL[l.reason] ?? { label: l.reason, type: 'default' as const }
      return h(NTag, { size: 'small', bordered: false, type: m.type }, () => m.label)
    },
  },
  {
    title: '变动金额',
    key: 'delta',
    width: 110,
    render: l =>
      h(
        'span',
        { class: `mono ${l.delta >= 0 ? 'text-success' : 'text-danger'}`, style: 'font-weight:600;font-size:12.5px;' },
        `${l.delta >= 0 ? '+' : ''}${fmtYuan(l.delta)}`,
      ),
  },
  {
    title: '变动后余额',
    key: 'balance_after',
    width: 110,
    render: l => h('span', { class: 'mono', style: 'font-size:12px;' }, fmtYuan(l.balance_after)),
  },
  {
    title: '说明',
    key: 'note',
    minWidth: 160,
    ellipsis: { tooltip: true },
    render: l => h('span', { class: 'text-secondary', style: 'font-size:12px;' }, l.note || '—'),
  },
])

function exportCurrentCards(format: 'csv' | 'txt') {
  cardsPanelRef.value?.exportCards(format)
}
</script>

<template>
  <div class="page-frame">
    <!-- 顶部标题与全局动作 -->
    <div class="page-head">
      <div>
        <h1 class="page-head-title">代理与卡密</h1>
        <p class="page-head-sub">
          {{ isAdmin ? '统一管理多级代理树、管理员直属卡密、实时销量对账与余额流水' : '查看本人及名下代理的卡密销量、管理下级授权价与划转余额' }}
        </p>
      </div>
      <div class="toolbar-group">
        <n-button v-if="isAgent" type="primary" @click="router.push('/make-cards')">
          <template #icon><n-icon :size="14"><Sparkles /></n-icon></template>
          自助制卡
        </n-button>
        <n-button v-if="canReadNotices" secondary @click="noticeDrawerOpen = true">
          <template #icon><n-icon :size="14"><Megaphone /></n-icon></template>
          代理公告
        </n-button>
        <n-button v-if="isAdmin && canManageAgents" type="primary" @click="openCreateAgent(null)">
          <template #icon><n-icon :size="14"><Plus /></n-icon></template>
          新增代理
        </n-button>
        <n-button v-if="canCreateSubUnderSelf" secondary @click="openCreateAgent(authStore.userInfo?.id ?? null)">
          <template #icon><n-icon :size="14"><UserPlus /></n-icon></template>
          新增下级
        </n-button>
      </div>
    </div>

    <!-- 主体双栏工作台（无下级权限的底层代理自动铺满右侧） -->
    <div class="aw-grid" :class="{ 'aw-grid-single': !showTree }">
      <!-- 左侧代理树 -->
      <n-card v-if="showTree" bordered class="table-card-fill aw-tree-card">
        <template #header>
          <div class="flex-row" style="gap: 6px;">
            <span style="font-size: 14px; font-weight: 600;">代理列表</span>
            <span class="mono muted" style="font-size: 12px; font-weight: 400;">{{ isAdmin ? agentTotal : agentTotal + 1 }}</span>
          </div>
        </template>
        <template #header-extra>
          <n-button text size="tiny" type="primary" @click="toggleExpandAll">
            <template #icon><n-icon :size="13"><ChevronsUpDown /></n-icon></template>
            {{ isAllExpanded ? '收起' : '展开' }}
          </n-button>
        </template>

        <div class="aw-tree-head">
          <n-input v-model:value="agentSearch" size="small" clearable placeholder="搜索账号 / 昵称 / 备注">
            <template #prefix>
              <n-icon :size="13" class="muted"><Search /></n-icon>
            </template>
          </n-input>
        </div>

        <n-scrollbar style="flex: 1; min-height: 0;" content-style="padding: 8px 10px;">
          <n-tree
            class="aw-org-tree"
            block-line
            show-line
            :data="treeData"
            :pattern="agentSearch"
            :filter="filterTreeNode"
            :selected-keys="[selectedKey]"
            :expanded-keys="expandedKeys"
            :render-prefix="renderTreePrefix"
            :render-label="renderTreeLabel"
            :render-suffix="renderTreeSuffix"
            @update:expanded-keys="(keys: Array<string | number>) => { expandedKeys = keys }"
            @update:selected-keys="(keys: Array<string | number>) => { if (keys[0] !== undefined) selectNode(keys[0] as TreeKey) }"
          />
        </n-scrollbar>

        <div class="aw-tree-foot mono muted">
          <span v-if="isAdmin">直属 {{ adminCardCount }} 张 · 代理 {{ agentTotal }} 名 ({{ totalAgentCards }} 张)</span>
          <span v-else>本人 {{ myCardCount }} 张 · 下级 {{ agentTotal }} 名</span>
        </div>
      </n-card>

      <!-- 右侧：上方独立节点档案卡 + 下方独立卡密与流水卡 -->
      <div class="aw-detail-col">
        <!-- 1. 节点档案独立卡片 -->
        <n-card bordered size="small" class="aw-profile-card">
          <!-- 管理员直属 -->
          <template v-if="isAdminDirectSelected">
            <div class="aw-profile-head">
              <div class="aw-profile-title">
                <span>管理员直属卡密</span>
                <n-tag size="small" :bordered="false" type="info">无归属代理</n-tag>
              </div>
              <span class="muted" style="font-size: 12.5px;">后台直接生成或导入的卡密，不计入代理拿货成本</span>
            </div>
          </template>

          <!-- 全部代理 -->
          <template v-else-if="isAllAgentsSelected">
            <div class="aw-profile-head">
              <div class="aw-profile-title">
                <span>全部代理汇总</span>
                <n-tag size="small" :bordered="false" type="primary">{{ agentTotal }} 名代理</n-tag>
              </div>
              <span class="mono muted" style="font-size: 12.5px;">累计制卡 {{ totalAgentCards }} 张</span>
            </div>
          </template>

          <!-- 具体代理节点（或代理本人） -->
          <template v-else-if="selectedAgent">
            <div class="aw-profile-head">
              <div class="aw-profile-title">
                <span class="mono" style="font-size: 16px;">{{ selectedAgent.username }}</span>
                <span v-if="selectedAgent.nickname && selectedAgent.nickname !== selectedAgent.username" class="muted" style="font-weight: 400; font-size: 13px;">
                  ({{ selectedAgent.nickname }})
                </span>
                <n-tag size="small" :bordered="false" :type="selectedAgent.status === 'enabled' ? 'success' : 'error'">
                  {{ selectedAgent.status === 'enabled' ? '正常' : '已冻结' }}
                </n-tag>
                <n-tag size="small" :bordered="false" type="info">
                  {{ selectedAgent.level === 1 ? '一级代理' : selectedAgent.level === 2 ? '二级代理' : selectedAgent.level === 3 ? '三级代理' : `L${selectedAgent.level}` }}
                </n-tag>
                <n-tag v-if="isSelfSelected" size="small" :bordered="false" type="primary">本人</n-tag>
              </div>

              <div class="aw-profile-actions">
                <n-button v-if="isAdmin && canAdjustBalance" size="small" type="primary" secondary @click="openFundModal(selectedAgent, 'adjust')">
                  <template #icon><n-icon :size="13"><Wallet /></n-icon></template>
                  充扣余额
                </n-button>
                <n-button v-if="isDirectSubOfMe && canTransfer" size="small" type="primary" secondary @click="openFundModal(selectedAgent, 'transfer')">
                  <template #icon><n-icon :size="13"><Send /></n-icon></template>
                  划转余额
                </n-button>
                <n-button
                  v-if="isAdmin && canManageAgents && selectedAgent.level < 3"
                  size="small"
                  secondary
                  @click="openCreateAgent(selectedAgent.id)"
                >
                  <template #icon><n-icon :size="13"><UserPlus /></n-icon></template>
                  新增下级
                </n-button>
                <n-button
                  v-if="isAdmin ? canManageAgents : isDirectSubOfMe"
                  size="small"
                  secondary
                  @click="openEditAgent(selectedAgent)"
                >
                  <template #icon><n-icon :size="13"><Pencil /></n-icon></template>
                  编辑
                </n-button>
                <n-button v-if="isAdmin && canDeleteAgents" size="small" type="error" quaternary @click="removeAgent(selectedAgent)">
                  <template #icon><n-icon :size="13"><Trash2 /></n-icon></template>
                  删除
                </n-button>
              </div>
            </div>

            <!-- 浅青灰指标汇总条 -->
            <div class="aw-profile-summary">
              <div class="aw-summary-metrics">
                <div class="aw-summary-item">
                  <span class="aw-summary-label">可用余额</span>
                  <span class="aw-summary-val mono" :class="isSelfSelected ? 'text-success' : ''">{{ fmtYuan(selectedAgent.balance) }}</span>
                </div>
                <span class="aw-meta-sep" />
                <div class="aw-summary-item">
                  <span class="aw-summary-label">授权卡种</span>
                  <span class="aw-summary-val mono">{{ selectedAgent.perms.length }} 种</span>
                  <button
                    v-if="isAdmin ? canManageAgents : isDirectSubOfMe"
                    type="button"
                    class="aw-price-link"
                    @click="openEditAgent(selectedAgent)"
                  >
                    调价
                  </button>
                </div>
                <span class="aw-meta-sep" />
                <div class="aw-summary-item">
                  <span class="aw-summary-label">下级名额</span>
                  <span class="aw-summary-val mono">{{ selectedAgent.sub_agent_count }} / {{ selectedAgent.max_sub_agents }}</span>
                </div>
                <template v-if="parentAgent">
                  <span class="aw-meta-sep" />
                  <div class="aw-summary-item">
                    <span class="aw-summary-label">上级</span>
                    <button type="button" class="aw-price-link mono" @click="selectNode(parentAgent.id)">
                      {{ parentAgent.username }}
                    </button>
                  </div>
                </template>
              </div>
              <span v-if="selectedAgent.created_at" class="mono muted" style="font-size: 11.5px;">
                创建于 {{ fmtTime(selectedAgent.created_at) }}
              </span>
            </div>

            <!-- 功能权限标签行 -->
            <div class="aw-meta-row">
              <span class="muted" style="font-size: 12px;">权限：</span>
              <n-tag v-for="cap in selectedAgent.caps" :key="cap" size="tiny" :bordered="false">
                {{ AGENT_CAP_LABELS[cap] || cap }}
              </n-tag>
              <span v-if="selectedAgent.caps.length === 0" class="muted" style="font-size: 12px;">仅基础制卡</span>
            </div>
          </template>
        </n-card>

        <!-- 2. 下方独立卡密与流水卡片 -->
        <n-card bordered class="table-card-fill aw-main-card">
          <div class="aw-subcard-bar">
            <div class="aw-subcard-left">
              <n-tabs
                v-if="isAdmin && !isAdminDirectSelected"
                ref="detailTabsRef"
                v-model:value="detailTab"
                type="line"
                size="small"
                class="aw-inline-tabs"
              >
                <n-tab name="cards">卡密与销量</n-tab>
                <n-tab name="ledger">余额流水</n-tab>
              </n-tabs>
              <div v-else class="flex-row" style="gap: 8px;">
                <span style="font-size: 14.5px; font-weight: 600; color: var(--yq-ink);">卡密与销量</span>
              </div>
            </div>

            <div v-if="!isAdmin || isAdminDirectSelected || detailTab === 'cards'" class="aw-profile-actions">
              <n-button size="small" secondary @click="exportCurrentCards('csv')">
                <template #icon><n-icon :size="13"><Download /></n-icon></template>
                导出 CSV
              </n-button>
              <n-button size="small" secondary @click="exportCurrentCards('txt')">
                <template #icon><n-icon :size="13"><Download /></n-icon></template>
                导出 TXT
              </n-button>
            </div>
          </div>

          <!-- 3. 主内容区 -->
          <AgentCardsPanel
            v-show="!isAdmin || isAdminDirectSelected || detailTab === 'cards'"
            ref="cardsPanelRef"
            :admin-only="isAdminDirectSelected"
            :agent-id="activePanelAgentId"
            :agent-name="activePanelAgentName"
            :has-sub="activePanelHasSub"
            :card-types="activeCardTypesForPanel"
            @select-agent="handleCardOwnerClick"
            @cards-changed="loadAgents"
          />

          <div v-if="isAdmin && !isAdminDirectSelected && detailTab === 'ledger'" class="aw-ledger-wrap">
            <n-data-table
              :columns="ledgerColumns"
              :data="ledger"
              :loading="ledgerLoading"
              :row-key="(r: any) => r.id"
              :bordered="false"
              :scroll-x="680"
              flex-height
              remote
            />
            <div v-if="ledgerTotal > 20" class="table-card-footer" style="min-height: 40px; padding: 6px 14px;">
              <span class="muted" style="font-size: 12px;">共 {{ ledgerTotal }} 条流水</span>
              <n-pagination
                :page="ledgerPage"
                :page-size="20"
                :item-count="ledgerTotal"
                size="small"
                @update:page="(p: number) => { ledgerPage = p; loadLedger(); }"
              />
            </div>
          </div>
        </n-card>
      </div>
    </div>

    <!-- 新增 / 编辑代理与卡种调价弹窗 -->
    <n-modal v-model:show="agentModal" preset="card" :title="agentEditingId ? `编辑代理 · ${agentForm.username}` : '新增代理'" style="width: 680px; max-width: 94vw;">
      <n-form label-placement="top" size="small">
        <div class="grid-2-col">
          <n-form-item label="登录账号">
            <n-input v-model:value="agentForm.username" :disabled="Boolean(agentEditingId)" placeholder="3-32位字母/数字/_.-" />
          </n-form-item>
          <n-form-item :label="agentEditingId ? '重置密码（留空不修改）' : '初始密码（至少6位）'">
            <n-input v-model:value="agentForm.password" type="password" show-password-on="click" placeholder="输入密码" />
          </n-form-item>
          <n-form-item label="显示昵称">
            <n-input v-model:value="agentForm.nickname" placeholder="可选备注名称" />
          </n-form-item>
          <n-form-item v-if="isAdmin && !agentEditingId" label="上级代理">
            <n-select v-model:value="agentForm.parent_id" :options="parentOptions" />
          </n-form-item>
          <n-form-item v-if="agentEditingId" label="账号状态">
            <n-select v-model:value="agentForm.status" :options="[{ label: '正常启用', value: 'enabled' }, { label: '冻结禁用', value: 'frozen' }]" />
          </n-form-item>
          <n-form-item v-if="!agentEditingId" :label="isAdmin ? '初始余额（元）' : '初始划转余额（元，从本人扣除）'">
            <n-input-number v-model:value="agentForm.balance_yuan" :min="0" :precision="2" style="width: 100%;" />
          </n-form-item>
          <n-form-item v-if="isAdmin" label="下级代理名额上限">
            <n-input-number v-model:value="agentForm.max_sub_agents" :min="0" :max="1000" style="width: 100%;" />
          </n-form-item>
        </div>

        <n-form-item label="备注">
          <n-input v-model:value="agentForm.note" placeholder="内部备注信息" />
        </n-form-item>

        <n-form-item label="功能权限（不可超过上级权限）">
          <n-checkbox-group v-model:value="agentForm.caps">
            <div style="display: flex; flex-wrap: wrap; gap: 8px 16px;">
              <n-checkbox v-for="c in availableCaps" :key="c.value" :value="c.value" :label="c.label" />
            </div>
          </n-checkbox-group>
        </n-form-item>

        <n-form-item label="授权卡种与拿货单价（元，防倒挂不得低于上级底价）">
          <div class="aw-perm-list">
            <div v-for="ct in modalCardTypes" :key="ct.id" class="aw-perm-row">
              <n-checkbox
                :checked="Boolean(agentForm.perms[ct.id]?.enabled)"
                @update:checked="(v: boolean) => { if (!agentForm.perms[ct.id]) agentForm.perms[ct.id] = { enabled: v, price_yuan: (floorPriceMap.get(ct.id) ?? ct.price) / 100 }; else agentForm.perms[ct.id].enabled = v; }"
              >
                <span class="mono muted" style="font-size: 11.5px; margin-right: 4px;">[{{ ct.app_id }}]</span>
                <span>{{ ct.name }}</span>
                <span class="mono muted" style="font-size: 11px; margin-left: 6px;">底价 {{ fmtYuan(floorPriceMap.get(ct.id) ?? ct.price) }}</span>
              </n-checkbox>
              <n-input-number
                v-if="agentForm.perms[ct.id]?.enabled"
                v-model:value="agentForm.perms[ct.id].price_yuan"
                :min="(floorPriceMap.get(ct.id) ?? 0) / 100"
                :precision="2"
                size="small"
                style="width: 116px;"
              >
                <template #prefix>¥</template>
              </n-input-number>
            </div>
            <n-empty v-if="modalCardTypes.length === 0" size="small" description="暂无可授权卡种" />
          </div>
        </n-form-item>
      </n-form>

      <template #footer>
        <div style="display: flex; justify-content: flex-end; gap: 8px;">
          <n-button @click="agentModal = false">取消</n-button>
          <n-button type="primary" :loading="agentSaving" @click="saveAgent">保存</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 资金加扣款 / 下级划转弹窗 -->
    <n-modal
      v-model:show="fundModal"
      preset="card"
      :title="fundMode === 'adjust' ? `余额加扣款 · ${fundTarget?.username}` : `划转余额给 · ${fundTarget?.username}`"
      style="width: 420px; max-width: 92vw;"
    >
      <n-form label-placement="top" size="small">
        <div class="soft-panel" style="margin-bottom: 14px; font-size: 12.5px;">
          <div>目标当前余额：<strong class="mono text-primary">{{ fmtYuan(fundTarget?.balance) }}</strong></div>
          <div v-if="fundMode === 'transfer'" style="margin-top: 4px;">
            本人可用余额：<strong class="mono">{{ fmtYuan(selfNode?.balance) }}</strong>
          </div>
        </div>
        <n-form-item :label="fundMode === 'adjust' ? '变动金额（元，正数充值 / 负数扣款）' : '划转金额（元）'">
          <n-input-number
            v-model:value="fundForm.amount_yuan"
            :min="fundMode === 'transfer' ? 0.01 : -10000000"
            :precision="2"
            style="width: 100%;"
          />
        </n-form-item>
        <n-form-item label="流水备注">
          <n-input v-model:value="fundForm.note" placeholder="如：线下打款充值 / 结算划拨" />
        </n-form-item>
      </n-form>
      <template #footer>
        <div style="display: flex; justify-content: flex-end; gap: 8px;">
          <n-button @click="fundModal = false">取消</n-button>
          <n-button type="primary" :loading="fundBusy" @click="submitFund">确认</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 代理公告管理抽屉（管理员） -->
    <n-drawer v-model:show="noticeDrawerOpen" :width="480">
      <n-drawer-content title="代理公告管理" closable>
        <template #header>
          <div class="flex-between" style="width: 100%;">
            <span>代理公告管理</span>
            <n-button v-if="canWriteNotices" size="small" type="primary" @click="openNoticeEditor()">发布公告</n-button>
          </div>
        </template>
        <div class="flex-col" style="gap: 10px;">
          <n-card v-for="n in notices" :key="n.id" size="small" bordered>
            <div class="flex-between">
              <div class="flex-row">
                <n-tag size="tiny" :bordered="false" :type="n.type === 'warning' ? 'warning' : n.type === 'popup' ? 'error' : 'info'">
                  {{ n.type === 'warning' ? '警告' : n.type === 'popup' ? '弹窗' : '通知' }}
                </n-tag>
                <strong style="font-size: 13.5px;">{{ n.title }}</strong>
                <n-tag v-if="!n.enabled" size="tiny" :bordered="false">已停用</n-tag>
              </div>
              <div v-if="canWriteNotices" class="flex-row" style="gap: 4px;">
                <n-button text size="tiny" type="primary" @click="openNoticeEditor(n)">编辑</n-button>
                <NPopconfirm @positive-click="delNotice(n.id)">
                  <template #trigger>
                    <n-button text size="tiny" type="error">删除</n-button>
                  </template>
                  确认删除此公告？
                </NPopconfirm>
              </div>
            </div>
            <div v-if="n.content" class="text-secondary" style="font-size: 12.5px; margin-top: 6px; white-space: pre-wrap;">
              {{ n.content }}
            </div>
          </n-card>
          <n-empty v-if="notices.length === 0" description="暂无代理公告" />
        </div>
      </n-drawer-content>
    </n-drawer>

    <!-- 编辑/发布公告弹窗 -->
    <n-modal v-model:show="noticeFormOpen" preset="card" :title="noticeForm.id ? '编辑代理公告' : '发布代理公告'" style="width: 480px; max-width: 92vw;">
      <n-form label-placement="top" size="small">
        <n-form-item label="标题">
          <n-input v-model:value="noticeForm.title" placeholder="公告标题" />
        </n-form-item>
        <div class="grid-2-col">
          <n-form-item label="级别">
            <n-select
              v-model:value="noticeForm.type"
              :options="[
                { label: '普通通知', value: 'info' },
                { label: '重要提醒', value: 'warning' },
                { label: '强提示', value: 'popup' },
              ]"
            />
          </n-form-item>
          <n-form-item label="启用状态">
            <n-switch v-model:value="noticeForm.enabled" />
          </n-form-item>
        </div>
        <n-form-item label="正文内容">
          <n-input v-model:value="noticeForm.content" type="textarea" :rows="5" placeholder="输入面向代理展示的公告正文" />
        </n-form-item>
      </n-form>
      <template #footer>
        <div style="display: flex; justify-content: flex-end; gap: 8px;">
          <n-button @click="noticeFormOpen = false">取消</n-button>
          <n-button type="primary" @click="saveNotice">保存</n-button>
        </div>
      </template>
    </n-modal>
  </div>
</template>

<style scoped>
.aw-grid {
  flex: 1;
  min-height: 0;
  display: grid;
  grid-template-columns: 272px minmax(0, 1fr);
  gap: 14px;
}

.aw-grid-single {
  grid-template-columns: minmax(0, 1fr);
}

.aw-tree-card {
  height: 100%;
  min-height: 0;
  overflow: hidden;
}

.aw-tree-card :deep(> .n-card-header) {
  padding: 11px 14px !important;
  border-bottom: 1px solid var(--yq-divider);
}

.aw-tree-head {
  padding: 10px 12px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.aw-tree-foot {
  padding: 8px 12px;
  border-top: 1px solid var(--yq-divider);
  font-size: 11.5px;
  background-color: var(--yq-surface-subtle);
  flex-shrink: 0;
}

.aw-org-tree :deep(.n-tree-node-content) {
  padding-top: 3px;
  padding-bottom: 3px;
}

:deep(.agent-node-dot) {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  display: inline-block;
  flex-shrink: 0;
}

:deep(.agent-node-label) {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  max-width: 100%;
  min-width: 0;
  overflow: hidden;
  white-space: nowrap;
}

:deep(.agent-node-name) {
  font-size: 13px;
  font-weight: 500;
  flex-shrink: 0;
}

:deep(.agent-node-nick) {
  font-size: 11.5px;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.aw-tree-card :deep(.n-tree-node-content__text) {
  min-width: 0;
  overflow: hidden;
}

.aw-tree-card :deep(.n-tree-node-content__suffix) {
  flex-shrink: 0;
  margin-left: 6px;
}

.aw-detail-col {
  display: flex;
  flex-direction: column;
  gap: 14px;
  min-width: 0;
  min-height: 0;
  overflow: hidden;
}

.aw-profile-card {
  flex-shrink: 0;
}

.aw-profile-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 10px;
}

.aw-profile-title {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 7px;
  font-size: 15px;
  font-weight: 600;
  color: var(--yq-ink);
}

.aw-profile-summary {
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-wrap: wrap;
  gap: 10px 14px;
  margin-top: 10px;
  padding: 8px 12px;
  background-color: var(--yq-surface-soft);
  border: 1px solid var(--yq-divider);
  border-radius: 6px;
}

.aw-summary-metrics {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 8px 14px;
}

.aw-summary-item {
  display: inline-flex;
  align-items: baseline;
  gap: 6px;
}

.aw-summary-label {
  font-size: 12px;
  color: var(--yq-ink-3);
}

.aw-summary-val {
  font-size: 14.5px;
  font-weight: 600;
  color: var(--yq-ink);
  line-height: 1.3;
}

.aw-meta-sep {
  width: 1px;
  height: 12px;
  background-color: var(--yq-border);
}

.aw-meta-row {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 6px;
  margin-top: 8px;
}

.aw-price-link {
  border: none;
  background: transparent;
  padding: 0;
  font-size: 12px;
  color: var(--yq-primary);
  cursor: pointer;
}

.aw-price-link:hover {
  text-decoration: underline;
}

.aw-profile-actions {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 6px;
}

.aw-main-card {
  flex: 1;
  min-height: 0;
  overflow: hidden;
}

.aw-subcard-bar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 0 16px;
  min-height: 46px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.aw-subcard-left {
  display: flex;
  align-items: center;
  min-width: 0;
}

.aw-inline-tabs :deep(.n-tabs-nav) {
  margin-bottom: -1px;
}

.aw-inline-tabs :deep(.n-tabs-nav--line-type .n-tabs-nav-scroll-content) {
  border-bottom: none !important;
}

.aw-ledger-wrap {
  flex: 1;
  min-height: 0;
  display: flex;
  flex-direction: column;
  overflow: hidden;
}

.aw-ledger-wrap :deep(.n-data-table) {
  flex: 1;
  min-height: 0;
}

.aw-perm-list {
  width: 100%;
  max-height: 220px;
  overflow-y: auto;
  border: 1px solid var(--yq-border);
  border-radius: 6px;
  padding: 6px 10px;
  display: flex;
  flex-direction: column;
  gap: 6px;
}

.aw-perm-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  min-height: 30px;
}

@media (max-width: 960px) {
  .aw-grid {
    grid-template-columns: 1fr;
    overflow-y: auto;
  }
  .aw-tree-card {
    max-height: 260px;
  }
}
</style>

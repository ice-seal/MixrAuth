<script setup lang="ts">
import { computed, h, nextTick, onMounted, reactive, ref, watch } from 'vue';
import {
  NCard,
  NTabs,
  NTab,
  NTree,
  NBreadcrumb,
  NBreadcrumbItem,
  NButton,
  NIcon,
  NDataTable,
  NTag,
  NPagination,
  NModal,
  NForm,
  NFormItem,
  NInput,
  NInputNumber,
  NSelect,
  NRadioGroup,
  NRadioButton,
  NCheckbox,
  NCheckboxGroup,
  NPopconfirm,
  NScrollbar,
  NEmpty,
  NTooltip,
  type DataTableColumns,
  type TabsInst,
  type TreeOption,
} from 'naive-ui';
import { Plus, Search, ChevronsUpDown, Network, Wallet, UserPlus, Pencil, Trash2, Download } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { AGENT_CAP_LABELS, fmtDuration, fmtTime, fmtYuan } from '@/lib/format';
import { CARD_STATUS_TAG } from '@/theme/yingqing';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';
import AgentSalesPanel from '@/components/AgentSalesPanel.vue';

interface AgentPermItem {
  card_type_id: number;
  price: number | null;
  app_id: string;
  app_name: string;
  name: string;
  duration_seconds: number | null;
  base_price: number;
  effective_price: number;
  points: number;
  max_devices: number;
  agent_allowed: number;
  enabled: number;
}

interface AgentItem {
  id: number;
  username: string;
  nickname: string;
  status: 'enabled' | 'frozen';
  parent_id: number | null;
  parent_username?: string | null;
  level: number;
  balance: number;
  max_sub_agents: number;
  note: string;
  caps: string[];
  perms: AgentPermItem[];
  card_count: number;
  sub_agent_count: number;
  created_at: number;
}

type TreeKey = 'root' | number;

const store = useAppStore();
const tab = ref<'agents' | 'sales' | 'ledger' | 'notices'>('agents');
const detailTab = ref<'children' | 'perms' | 'cards' | 'sales'>('children');
const detailTabsRef = ref<TabsInst | null>(null);

// 选中代理的名下卡密状态
const agentCards = ref<any[]>([]);
const agentCardsTotal = ref(0);
const agentCardsLoading = ref(false);
const agentCardsPage = ref(1);
const agentCardsScope = ref<'mine' | 'subtree'>('mine');
const agentCardsStatus = ref('');
const agentCardsQuery = ref('');

const cardStatusOptions = [
  { label: '全部状态', value: '' },
  { label: '使用中', value: 'active' },
  { label: '未使用', value: 'unused' },
  { label: '已冻结', value: 'frozen' },
  { label: '已封禁', value: 'banned' },
  { label: '已到期', value: 'expired' },
];

const agents = ref<AgentItem[]>([]);
const agentTotal = ref(0);
const agentSearch = ref('');
const selectedKey = ref<TreeKey>('root');
const expandedKeys = ref<Array<string | number>>(['root']);
const allCardTypes = ref<Array<{ id: number; app_id: string; name: string; price: number }>>([]);

const ledger = ref<any[]>([]);
const ledgerTotal = ref(0);
const ledgerPage = ref(1);

const notices = ref<any[]>([]);

const agentMap = computed(() => {
  const m = new Map<number, AgentItem>();
  for (const a of agents.value) m.set(a.id, a);
  return m;
});

const rootAgents = computed(() =>
  agents.value.filter((a) => !a.parent_id || !agentMap.value.has(a.parent_id)),
);

const selectedAgent = computed<AgentItem | null>(() =>
  typeof selectedKey.value === 'number' ? agentMap.value.get(selectedKey.value) ?? null : null,
);

const directChildren = computed<AgentItem[]>(() => {
  const cur = selectedAgent.value;
  if (!cur) return rootAgents.value;
  return agents.value.filter((a) => a.parent_id === cur.id);
});

const ancestorChain = computed<AgentItem[]>(() => {
  const cur = selectedAgent.value;
  if (!cur) return [];
  const chain: AgentItem[] = [];
  const seen = new Set<number>();
  let p: AgentItem | undefined = cur;
  while (p && !seen.has(p.id)) {
    seen.add(p.id);
    chain.unshift(p);
    p = p.parent_id ? agentMap.value.get(p.parent_id) : undefined;
  }
  return chain;
});

const treeData = computed<TreeOption[]>(() => {
  const childrenMap = new Map<number, AgentItem[]>();
  for (const a of agents.value) {
    if (a.parent_id && agentMap.value.has(a.parent_id)) {
      const list = childrenMap.get(a.parent_id) ?? [];
      list.push(a);
      childrenMap.set(a.parent_id, list);
    }
  }
  const toOption = (a: AgentItem): TreeOption => {
    const kids = childrenMap.get(a.id) ?? [];
    return {
      key: a.id,
      label: a.username,
      agent: a,
      children: kids.length > 0 ? kids.map(toOption) : undefined,
    };
  };
  return [
    {
      key: 'root',
      label: '全部代理',
      isRoot: true,
      children: rootAgents.value.map(toOption),
    },
  ];
});

const allExpandableKeys = computed<Array<string | number>>(() => {
  const keys: Array<string | number> = ['root'];
  const parentIds = new Set<number>();
  for (const a of agents.value) {
    if (a.parent_id && agentMap.value.has(a.parent_id)) parentIds.add(a.parent_id);
  }
  for (const id of parentIds) keys.push(id);
  return keys;
});

const isAllExpanded = computed(
  () => allExpandableKeys.value.length > 1 && allExpandableKeys.value.every((k) => expandedKeys.value.includes(k)),
);

function toggleExpandAll() {
  expandedKeys.value = isAllExpanded.value ? ['root'] : [...allExpandableKeys.value];
}

function selectNode(key: TreeKey) {
  selectedKey.value = key;
  if (typeof key === 'number') {
    const ag = agentMap.value.get(key);
    if (ag) {
      // 确保所有祖先节点展开，且当三级代理无下级时自动切到授权价视图
      const next = new Set(expandedKeys.value);
      next.add('root');
      let pid = ag.parent_id;
      while (pid && agentMap.value.has(pid)) {
        next.add(pid);
        pid = agentMap.value.get(pid)!.parent_id;
      }
      expandedKeys.value = [...next];
      if (detailTab.value !== 'cards' && detailTab.value !== 'sales') {
        if (ag.level >= 3 && ag.sub_agent_count === 0) {
          detailTab.value = 'perms';
        } else if (detailTab.value === 'perms' && ag.sub_agent_count > 0) {
          detailTab.value = 'children';
        }
      }
    }
  }
}

function jumpToAgentSales(agentId: number) {
  tab.value = 'agents';
  detailTab.value = 'sales';
  selectNode(agentId);
}

async function loadAgentCards() {
  const ag = selectedAgent.value;
  if (!ag) {
    agentCards.value = [];
    agentCardsTotal.value = 0;
    return;
  }
  agentCardsLoading.value = true;
  try {
    const qs = new URLSearchParams({
      owner_agent_id: String(ag.id),
      page: String(agentCardsPage.value),
      pageSize: '20',
    });
    if (agentCardsScope.value === 'subtree' && ag.sub_agent_count > 0) qs.set('include_sub', '1');
    if (agentCardsStatus.value) qs.set('status', agentCardsStatus.value);
    if (agentCardsQuery.value.trim()) qs.set('q', agentCardsQuery.value.trim());
    const r = await adminApi.get<{ total: number; items: any[] }>(`/cards?${qs}`);
    agentCards.value = r.items;
    agentCardsTotal.value = r.total;
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    agentCardsLoading.value = false;
  }
}

async function exportAgentCards() {
  const ag = selectedAgent.value;
  if (!ag) return;
  const qs = new URLSearchParams({ format: 'txt', owner_agent_id: String(ag.id) });
  if (agentCardsScope.value === 'subtree' && ag.sub_agent_count > 0) qs.set('include_sub', '1');
  if (agentCardsStatus.value) qs.set('status', agentCardsStatus.value);
  if (agentCardsQuery.value.trim()) qs.set('q', agentCardsQuery.value.trim());
  try {
    await adminApi.download('GET', `/cards/export?${qs}`, `${ag.username}-cards.txt`);
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function execAgentCardAction(card: any, action: 'freeze' | 'unfreeze' | 'ban' | 'unban' | 'unbind_all' | 'delete') {
  try {
    await adminApi.post('/cards/batch', { ids: [card.id], action });
    notify.success('操作已生效');
    const keepId = selectedAgent.value?.id;
    await Promise.all([loadAgentCards(), loadAgents(keepId)]);
  } catch (e: any) {
    notify.error(e.message);
  }
}

function filterTreeNode(pattern: string, option: TreeOption): boolean {
  const q = pattern.trim().toLowerCase();
  if (!q) return true;
  if (option.isRoot) return false;
  const ag = option.agent as AgentItem | undefined;
  if (!ag) return false;
  return (
    ag.username.toLowerCase().includes(q) ||
    (ag.nickname || '').toLowerCase().includes(q) ||
    (ag.note || '').toLowerCase().includes(q)
  );
}

watch(selectedKey, () => {
  agentCardsPage.value = 1;
  agentCardsScope.value = 'mine';
  agentCardsStatus.value = '';
  agentCardsQuery.value = '';
  if (detailTab.value === 'cards' && selectedAgent.value) {
    loadAgentCards();
  }
  nextTick(() => detailTabsRef.value?.syncBarPosition());
});

watch(detailTab, (val) => {
  if (val === 'cards' && selectedAgent.value) {
    agentCardsPage.value = 1;
    loadAgentCards();
  }
  nextTick(() => detailTabsRef.value?.syncBarPosition());
});

watch(agentSearch, (val) => {
  if (val.trim()) {
    expandedKeys.value = [...allExpandableKeys.value];
  }
});

const levelStats = computed(() => {
  const counts: Record<number, number> = { 1: 0, 2: 0, 3: 0 };
  for (const a of agents.value) {
    const lv = Math.min(3, Math.max(1, a.level || 1));
    counts[lv] = (counts[lv] ?? 0) + 1;
  }
  return counts;
});

function renderTreePrefix({ option }: { option: TreeOption }) {
  if (option.isRoot) {
    return h(NIcon, { size: 15, class: 'text-primary' }, { default: () => h(Network) });
  }
  const ag = option.agent as AgentItem | undefined;
  if (!ag) return null;
  return h('span', {
    class: 'agent-node-dot',
    style: { backgroundColor: ag.status === 'enabled' ? 'var(--yq-success)' : 'var(--yq-danger)' },
  });
}

function renderTreeLabel({ option }: { option: TreeOption }) {
  if (option.isRoot) {
    return h('span', { style: 'font-weight: 600;' }, '总平台（全部代理）');
  }
  const ag = option.agent as AgentItem | undefined;
  if (!ag) return String(option.label ?? '');
  return h('span', { class: 'agent-node-label' }, [
    h('span', { class: 'agent-node-name' }, ag.username),
    ag.nickname ? h('span', { class: 'agent-node-nick muted' }, ag.nickname) : null,
  ]);
}

function renderTreeSuffix({ option }: { option: TreeOption }) {
  if (option.isRoot) {
    return h('span', { class: 'mono muted', style: 'font-size: 11.5px;' }, String(agentTotal.value));
  }
  const ag = option.agent as AgentItem | undefined;
  if (!ag) return null;
  return h('span', { class: 'mono muted', style: 'font-size: 11px;' }, `L${ag.level}`);
}

async function loadAllCardTypes() {
  const res: any[] = [];
  for (const a of store.apps) {
    const cts = await adminApi.get<any[]>(`/apps/${encodeURIComponent(a.app_id)}/card-types`);
    for (const ct of cts) if (ct.agent_allowed && ct.enabled) res.push(ct);
  }
  allCardTypes.value = res;
}

async function loadAgents(preferredId?: number) {
  const r = await adminApi.get<{ total: number; items: AgentItem[] }>('/agents?page=1&pageSize=1000');
  agents.value = r.items;
  agentTotal.value = r.total;
  expandedKeys.value = [...allExpandableKeys.value];

  if (preferredId && agentMap.value.has(preferredId)) {
    selectNode(preferredId);
  } else if (typeof selectedKey.value === 'number' && !agentMap.value.has(selectedKey.value)) {
    selectedKey.value = rootAgents.value[0]?.id ?? 'root';
  } else if (selectedKey.value === 'root' && rootAgents.value.length > 0 && preferredId === undefined) {
    // 首次加载时若未手动点总平台，默认聚焦首位一级代理，直接展示完整工作台
    if (!initializedOnce.value) {
      selectedKey.value = rootAgents.value[0]!.id;
    }
  }
  initializedOnce.value = true;
}

const initializedOnce = ref(false);

async function loadLedger() {
  const r = await adminApi.get<{ total: number; items: any[] }>(`/agent-balance-logs?page=${ledgerPage.value}&pageSize=20`);
  ledger.value = r.items;
  ledgerTotal.value = r.total;
}

async function loadNotices() {
  notices.value = await adminApi.get('/agent-notices');
}

onMounted(async () => {
  await Promise.all([loadAllCardTypes(), loadAgents(), loadLedger(), loadNotices()]);
});

// 创建/编辑代理
const modalOpen = ref(false);
const saving = ref(false);
const editingId = ref<number | null>(null);
const agForm = reactive({
  parent_id: null as number | null,
  username: '',
  password: '',
  nickname: '',
  balance_yuan: 0,
  max_sub_agents: 3,
  status: 'enabled' as 'enabled' | 'frozen',
  note: '',
  caps: ['unbind', 'sub_agent'] as string[],
  permMap: {} as Record<number, { enabled: boolean; price_yuan: number }>,
});

const parentOptions = computed(() => [
  { label: '直属（一级代理）', value: 0 },
  ...agents.value
    .filter((a) => a.level < 3 && a.status === 'enabled')
    .map((a) => ({
      label: `${'　'.repeat(Math.max(0, a.level - 1))}${a.level > 1 ? '└ ' : ''}${a.username}${a.nickname ? ` (${a.nickname})` : ''} · L${a.level}`,
      value: a.id,
    })),
]);

const selectedParent = computed(() =>
  agForm.parent_id ? agents.value.find((a) => a.id === agForm.parent_id) ?? null : null,
);

const modalCardTypes = computed(() => {
  const p = selectedParent.value;
  if (!editingId.value && p) {
    const allowed = new Map<number, number>(p.perms.map((x) => [x.card_type_id, x.effective_price]));
    return allCardTypes.value
      .filter((ct) => allowed.has(ct.id))
      .map((ct) => ({ ...ct, min_yuan: (allowed.get(ct.id) ?? ct.price) / 100 }));
  }
  return allCardTypes.value.map((ct) => ({ ...ct, min_yuan: 0 }));
});

const modalCapsEntries = computed(() => {
  const p = selectedParent.value;
  if (!editingId.value && p) {
    const allowed = new Set(p.caps);
    return Object.entries(AGENT_CAP_LABELS).filter(([k]) => allowed.has(k));
  }
  return Object.entries(AGENT_CAP_LABELS);
});

function applyParentDefaults(parentId: number | null) {
  agForm.parent_id = parentId;
  const p = parentId ? agents.value.find((a) => a.id === parentId) ?? null : null;
  const pm: Record<number, { enabled: boolean; price_yuan: number }> = {};
  if (p) {
    const parentPriceMap = new Map<number, number>(p.perms.map((x) => [x.card_type_id, x.effective_price]));
    for (const ct of allCardTypes.value) {
      const floor = parentPriceMap.get(ct.id);
      pm[ct.id] = { enabled: floor !== undefined, price_yuan: (floor !== undefined ? floor : ct.price) / 100 };
    }
    agForm.caps = [...p.caps.filter((c) => p.level < 2 || c !== 'sub_agent')];
    agForm.max_sub_agents = p.level >= 2 ? 0 : 3;
  } else {
    for (const ct of allCardTypes.value) pm[ct.id] = { enabled: false, price_yuan: ct.price / 100 };
    agForm.caps = ['unbind', 'sub_agent'];
    agForm.max_sub_agents = 3;
  }
  agForm.permMap = pm;
}

function openCreate(parent?: AgentItem | null) {
  editingId.value = null;
  Object.assign(agForm, {
    parent_id: parent?.id ?? null,
    username: '',
    password: '',
    nickname: '',
    balance_yuan: 0,
    max_sub_agents: parent && parent.level >= 2 ? 0 : 3,
    status: 'enabled',
    note: '',
    caps: ['unbind', 'sub_agent'],
    permMap: {},
  });
  applyParentDefaults(parent?.id ?? null);
  modalOpen.value = true;
}

function openEdit(ag: AgentItem) {
  editingId.value = ag.id;
  const existing = new Map<number, number>(ag.perms.map((p) => [p.card_type_id, p.effective_price]));
  const pm: Record<number, { enabled: boolean; price_yuan: number }> = {};
  for (const ct of allCardTypes.value) {
    const p = existing.get(ct.id);
    pm[ct.id] = { enabled: p !== undefined, price_yuan: (p !== undefined ? p : ct.price) / 100 };
  }
  Object.assign(agForm, {
    parent_id: ag.parent_id ?? null,
    username: ag.username,
    password: '',
    nickname: ag.nickname,
    balance_yuan: 0,
    max_sub_agents: ag.max_sub_agents,
    status: ag.status,
    note: ag.note,
    caps: [...ag.caps],
    permMap: pm,
  });
  modalOpen.value = true;
}

async function saveAgent() {
  const allowedIds = new Set(modalCardTypes.value.map((ct) => ct.id));
  const perms = Object.entries(agForm.permMap)
    .filter(([id, v]) => v.enabled && allowedIds.has(Number(id)))
    .map(([id, v]) => ({ card_type_id: Number(id), price: Math.max(0, Math.round(v.price_yuan * 100)) }));
  saving.value = true;
  try {
    let targetId: number | undefined;
    if (editingId.value) {
      await adminApi.put(`/agents/${editingId.value}`, {
        nickname: agForm.nickname,
        ...(agForm.password ? { password: agForm.password } : {}),
        status: agForm.status,
        max_sub_agents: agForm.max_sub_agents,
        note: agForm.note,
        caps: agForm.caps,
        perms,
      });
      targetId = editingId.value;
      notify.success('代理信息已更新');
    } else {
      const created = await adminApi.post<{ id: number }>('/agents', {
        parent_id: agForm.parent_id || null,
        username: agForm.username.trim(),
        password: agForm.password,
        nickname: agForm.nickname,
        balance: Math.max(0, Math.round(agForm.balance_yuan * 100)),
        max_sub_agents: agForm.max_sub_agents,
        note: agForm.note,
        caps: agForm.caps,
        perms,
      });
      targetId = created.id;
      notify.success('代理创建成功');
    }
    modalOpen.value = false;
    await Promise.all([loadAgents(targetId), loadLedger()]);
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

async function removeAgent(ag: AgentItem) {
  if (!(await confirmAction({ title: `删除代理「${ag.username}」`, message: '删除后该代理无法登录，已生成的卡密保持不受影响。', danger: true }))) return;
  try {
    const fallbackParent = ag.parent_id ?? undefined;
    await adminApi.del(`/agents/${ag.id}`);
    notify.success('代理已删除');
    await loadAgents(fallbackParent);
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 充值/扣款弹窗（420px）
const balAgent = ref<AgentItem | null>(null);
const balOpen = computed({
  get: () => Boolean(balAgent.value),
  set: (v: boolean) => {
    if (!v) balAgent.value = null;
  },
});
const balYuan = ref(100);
const balNote = ref('');

function openBalance(ag: AgentItem) {
  balAgent.value = ag;
  balYuan.value = 100;
  balNote.value = '';
}

async function submitBalance() {
  if (!balAgent.value) return;
  const keepId = typeof selectedKey.value === 'number' ? selectedKey.value : undefined;
  try {
    await adminApi.post(`/agents/${balAgent.value.id}/balance`, {
      delta: Math.round(balYuan.value * 100),
      note: balNote.value.trim(),
    });
    notify.success('余额已变动');
    balAgent.value = null;
    balNote.value = '';
    await Promise.all([loadAgents(keepId), loadLedger()]);
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 代理公告
const noticeModal = ref(false);
const noticeForm = reactive({ title: '', content: '', type: 'info' as 'info' | 'warning' | 'popup', enabled: true });

async function saveNotice() {
  if (!noticeForm.title.trim()) return notify.error('请输入公告标题');
  try {
    await adminApi.post('/agent-notices', noticeForm);
    notify.success('代理公告已发布');
    noticeModal.value = false;
    Object.assign(noticeForm, { title: '', content: '', type: 'info', enabled: true });
    await loadNotices();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delNotice(id: number) {
  await adminApi.del(`/agent-notices/${id}`);
  notify.success('公告已删除');
  await loadNotices();
}

function levelLabel(level: number): string {
  if (level <= 1) return '一级代理';
  if (level === 2) return '二级代理';
  return `${level}级代理`;
}

// 右侧「直属下级 / 全部一级」纯平铺表（全列左对齐）
const subAgentColumns = computed<DataTableColumns<AgentItem>>(() => [
  {
    title: '代理账号',
    key: 'username',
    width: 190,
    ellipsis: { tooltip: true },
    render: (ag) =>
      h('div', { style: 'line-height: 1.4;' }, [
        h('div', { style: 'font-weight: 500;' }, [
          ag.username,
          ag.nickname ? h('span', { class: 'muted', style: 'margin-left: 6px; font-weight: 400; font-size: 12px;' }, `(${ag.nickname})`) : null,
        ]),
        h('div', { class: 'muted', style: 'font-size: 11.5px;' }, ag.note || fmtTime(ag.created_at)),
      ]),
  },
  {
    title: '下级数',
    key: 'sub_agent_count',
    width: 84,
    render: (ag) => h('span', { class: 'mono text-secondary', style: 'font-size: 12.5px;' }, `${ag.sub_agent_count} 人`),
  },
  {
    title: '可用余额',
    key: 'balance',
    width: 114,
    render: (ag) => h('span', { class: 'mono text-success', style: 'font-weight: 600;' }, fmtYuan(ag.balance)),
  },
  {
    title: '授权卡种',
    key: 'perms',
    width: 86,
    render: (ag) => h('span', { class: 'mono text-secondary', style: 'font-size: 12.5px;' }, `${ag.perms.length} 种`),
  },
  {
    title: '累计制卡',
    key: 'card_count',
    width: 86,
    render: (ag) => h('span', { class: 'mono text-secondary', style: 'font-size: 12.5px;' }, `${ag.card_count} 张`),
  },
  {
    title: '状态',
    key: 'status',
    width: 76,
    render: (ag) =>
      h(NTag, { size: 'small', bordered: false, type: ag.status === 'enabled' ? 'success' : 'error' }, () =>
        ag.status === 'enabled' ? '正常' : '冻结',
      ),
  },
  {
    title: '操作',
    key: 'actions',
    width: 162,
    fixed: 'right',
    render: (ag) =>
      h('div', { style: 'display: inline-flex; gap: 10px; white-space: nowrap;' }, [
        h(
          NButton,
          {
            text: true,
            size: 'small',
            type: 'primary',
            onClick: (e: MouseEvent) => {
              e.stopPropagation();
              selectNode(ag.id);
            },
          },
          () => '查看',
        ),
        ...(store.canWrite
          ? [
              h(
                NButton,
                {
                  text: true,
                  size: 'small',
                  type: 'primary',
                  onClick: (e: MouseEvent) => {
                    e.stopPropagation();
                    openBalance(ag);
                  },
                },
                () => '充扣',
              ),
              h(
                NButton,
                {
                  text: true,
                  size: 'small',
                  onClick: (e: MouseEvent) => {
                    e.stopPropagation();
                    openEdit(ag);
                  },
                },
                () => '编辑',
              ),
              h(
                NButton,
                {
                  text: true,
                  size: 'small',
                  type: 'error',
                  onClick: (e: MouseEvent) => {
                    e.stopPropagation();
                    removeAgent(ag);
                  },
                },
                () => '删除',
              ),
            ]
          : []),
      ]),
  },
]);

// 右侧「授权卡种与拿货价」表（全列左对齐）
const permColumns: DataTableColumns<AgentPermItem> = [
  {
    title: '所属应用',
    key: 'app_id',
    width: 128,
    render: (p) => h(NTag, { size: 'small', bordered: false, class: 'mono' }, () => p.app_id),
  },
  {
    title: '卡种名称',
    key: 'name',
    minWidth: 150,
    ellipsis: { tooltip: true },
    render: (p) => h('span', { style: 'font-weight: 500;' }, p.name),
  },
  {
    title: '系统基准价',
    key: 'base_price',
    width: 112,
    render: (p) => h('span', { class: 'mono text-secondary' }, fmtYuan(p.base_price)),
  },
  {
    title: '代理拿货价',
    key: 'effective_price',
    width: 112,
    render: (p) => h('span', { class: 'mono text-primary', style: 'font-weight: 600;' }, fmtYuan(p.effective_price)),
  },
  {
    title: '相对基准价',
    key: 'diff',
    width: 108,
    render: (p) => {
      const diff = p.effective_price - p.base_price;
      if (diff === 0) return h('span', { class: 'mono muted' }, '平价');
      return h(
        'span',
        { class: `mono ${diff > 0 ? 'text-warning' : 'text-success'}` },
        `${diff > 0 ? '+' : ''}${fmtYuan(diff)}`,
      );
    },
  },
  {
    title: '状态',
    key: 'enabled',
    width: 82,
    render: (p) =>
      h(NTag, { size: 'small', bordered: false, type: p.enabled && p.agent_allowed ? 'success' : 'default' }, () =>
        p.enabled && p.agent_allowed ? '可用' : '已停用',
      ),
  },
];

// 右侧「名下卡密」表（全列左对齐，紧凑适配 1440px 零横向滚动）
const agentCardColumns = computed<DataTableColumns<any>>(() => [
  {
    title: '卡密凭证',
    key: 'card_key',
    width: 196,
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
        h('span', { class: 'mono muted', style: 'font-size:11px;' }, fmtTime(c.created_at)),
      ]),
  },
  {
    title: '所属应用',
    key: 'app_id',
    width: 78,
    render: (c) => h(NTag, { size: 'small', bordered: false, class: 'mono' }, () => c.app_id),
  },
  {
    title: '卡种',
    key: 'card_type',
    width: 76,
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
  ...(agentCardsScope.value === 'subtree'
    ? [
        {
          title: '归属代理',
          key: 'owner_name',
          width: 86,
          ellipsis: { tooltip: true },
          render: (c: any) => h(NTag, { size: 'small', bordered: false }, () => c.owner_name || '—'),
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
                    onClick: () => execAgentCardAction(c, c.frozen_by ? 'unfreeze' : 'freeze'),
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
                onClick: () => execAgentCardAction(c, c.status === 'banned' ? 'unban' : 'ban'),
              },
              () => (c.status === 'banned' ? '解封' : '封禁'),
            ),
            c.bound_devices > 0
              ? h(
                  NButton,
                  { text: true, size: 'small', type: 'primary', onClick: () => execAgentCardAction(c, 'unbind_all') },
                  () => '解绑',
                )
              : null,
            h(
              NPopconfirm,
              { onPositiveClick: () => execAgentCardAction(c, 'delete') },
              {
                trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '删除'),
                default: () => `确认删除卡密「${c.card_key}」？`,
              },
            ),
          ])
        : h('span', { class: 'muted' }, '只读'),
  },
]);

const ledgerColumns: DataTableColumns<any> = [
  { title: '时间', key: 'created_at', width: 156, render: (l) => h('span', { class: 'mono muted', style: 'font-size:12px;' }, fmtTime(l.created_at)) },
  { title: '代理账号', key: 'username', width: 140, render: (l) => h('span', { style: 'font-weight:500;' }, l.username) },
  {
    title: '变动金额',
    key: 'delta',
    width: 126,
    render: (l) =>
      h('span', { class: `mono ${l.delta >= 0 ? 'text-success' : 'text-danger'}`, style: 'font-weight:600;' }, `${l.delta >= 0 ? '+' : ''}${fmtYuan(l.delta)}`),
  },
  {
    title: '变动后余额',
    key: 'balance_after',
    width: 126,
    render: (l) => h('span', { class: 'mono' }, fmtYuan(l.balance_after)),
  },
  { title: '备注说明', key: 'note', minWidth: 200, ellipsis: { tooltip: true }, render: (l) => l.note || l.reason },
];

const subRowProps = (row: AgentItem) => ({
  style: 'cursor: pointer;',
  onClick: () => selectNode(row.id),
});
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">代理分销</h1>
        <p class="page-head-sub">多级代理树、防价格倒挂校验、1:1 余额划转与代理独立工作台</p>
      </div>
      <div>
        <NTooltip v-if="tab === 'agents'" :disabled="store.canWrite">
          <template #trigger>
            <NButton type="primary" :disabled="!store.canWrite" @click="openCreate(null)">
              <template #icon><NIcon :size="15"><Plus /></NIcon></template>
              新增代理
            </NButton>
          </template>
          只读观察者无权新增代理
        </NTooltip>
        <NTooltip v-else-if="tab === 'notices'" :disabled="store.canWrite">
          <template #trigger>
            <NButton type="primary" :disabled="!store.canWrite" @click="noticeModal = true">
              <template #icon><NIcon :size="15"><Plus /></NIcon></template>
              发布公告
            </NButton>
          </template>
          只读观察者无权发布公告
        </NTooltip>
      </div>
    </div>

    <NTabs v-model:value="tab" type="line" style="flex-shrink: 0;">
      <NTab name="agents">代理架构 ({{ agentTotal }})</NTab>
      <NTab name="sales">销量统计</NTab>
      <NTab name="ledger">余额流水 ({{ ledgerTotal }})</NTab>
      <NTab name="notices">代理公告 ({{ notices.length }})</NTab>
    </NTabs>

    <!-- 左侧 NTree 带引导线组织树 + 右侧代理工作台 -->
    <div v-if="tab === 'agents'" class="agent-org-grid">
      <!-- 左侧组织树 -->
      <NCard bordered class="table-card-fill agent-tree-card">
        <template #header>
          <div class="flex-row" style="gap: 6px;">
            <span style="font-size: 14px; font-weight: 600;">代理组织树</span>
            <span class="mono muted" style="font-size: 12px; font-weight: 400;">{{ agentTotal }}</span>
          </div>
        </template>
        <template #header-extra>
          <NButton
            v-if="allExpandableKeys.length > 1"
            text
            size="tiny"
            type="primary"
            @click="toggleExpandAll"
          >
            <template #icon><NIcon :size="13"><ChevronsUpDown /></NIcon></template>
            {{ isAllExpanded ? '收起' : '展开' }}
          </NButton>
        </template>

        <div class="agent-tree-search">
          <NInput
            v-model:value="agentSearch"
            size="small"
            clearable
            placeholder="搜索账号 / 昵称 / 备注"
          >
            <template #prefix>
              <NIcon :size="13" class="muted"><Search /></NIcon>
            </template>
          </NInput>
        </div>

        <NScrollbar style="flex: 1; min-height: 0;" content-style="padding: 8px 10px;">
          <NTree
            v-if="agentTotal > 0"
            class="agent-org-tree"
            show-line
            block-line
            :data="treeData"
            :selected-keys="[selectedKey]"
            v-model:expanded-keys="expandedKeys"
            :pattern="agentSearch"
            :filter="filterTreeNode"
            :show-irrelevant-nodes="false"
            :render-prefix="renderTreePrefix"
            :render-label="renderTreeLabel"
            :render-suffix="renderTreeSuffix"
            @update:selected-keys="(keys: Array<string | number>) => { if (keys.length) selectNode(keys[0] as TreeKey); }"
          />
          <NEmpty v-else size="small" description="暂无代理商" style="padding: 40px 0;">
            <template #extra>
              <NButton v-if="store.canWrite" size="small" type="primary" @click="openCreate(null)">新增一级代理</NButton>
            </template>
          </NEmpty>
        </NScrollbar>

        <div class="table-card-footer" style="padding: 8px 12px; min-height: 40px;">
          <span class="mono muted" style="font-size: 11.5px;">
            L1 {{ levelStats[1] }} · L2 {{ levelStats[2] }} · L3 {{ levelStats[3] }}
          </span>
        </div>
      </NCard>

      <!-- 右侧：选中具体代理的详情与下级工作台 -->
      <div v-if="selectedAgent" class="agent-detail-col">
        <NCard bordered size="small" class="agent-profile-card">
          <div class="agent-profile-head">
            <div style="min-width: 0;">
              <NBreadcrumb style="margin-bottom: 4px;">
                <NBreadcrumbItem @click="selectNode('root')">总平台</NBreadcrumbItem>
                <NBreadcrumbItem
                  v-for="anc in ancestorChain"
                  :key="anc.id"
                  @click="selectNode(anc.id)"
                >
                  {{ anc.username }}
                </NBreadcrumbItem>
              </NBreadcrumb>
              <div class="flex-row" style="gap: 8px; flex-wrap: wrap;">
                <span style="font-size: 17px; font-weight: 600;">{{ selectedAgent.username }}</span>
                <span v-if="selectedAgent.nickname" class="muted" style="font-size: 13px;">({{ selectedAgent.nickname }})</span>
                <NTag size="small" :bordered="false" :type="selectedAgent.status === 'enabled' ? 'success' : 'error'">
                  {{ selectedAgent.status === 'enabled' ? '正常' : '已冻结' }}
                </NTag>
                <NTag size="small" :bordered="false" type="info" class="mono">
                  {{ levelLabel(selectedAgent.level) }} · L{{ selectedAgent.level }}
                </NTag>
              </div>
            </div>

            <div v-if="store.canWrite" class="toolbar-group" style="flex-shrink: 0;">
              <NButton size="small" type="primary" secondary @click="openBalance(selectedAgent)">
                <template #icon><NIcon :size="14"><Wallet /></NIcon></template>
                充扣余额
              </NButton>
              <NButton v-if="selectedAgent.level < 3" size="small" secondary @click="openCreate(selectedAgent)">
                <template #icon><NIcon :size="14"><UserPlus /></NIcon></template>
                新增下级
              </NButton>
              <NButton size="small" secondary @click="openEdit(selectedAgent)">
                <template #icon><NIcon :size="14"><Pencil /></NIcon></template>
                编辑
              </NButton>
              <NTooltip :disabled="selectedAgent.sub_agent_count === 0">
                <template #trigger>
                  <span style="display: inline-flex;">
                    <NButton
                      size="small"
                      type="error"
                      quaternary
                      :disabled="selectedAgent.sub_agent_count > 0"
                      @click="removeAgent(selectedAgent)"
                    >
                      <template #icon><NIcon :size="14"><Trash2 /></NIcon></template>
                      删除
                    </NButton>
                  </span>
                </template>
                该代理名下仍有 {{ selectedAgent.sub_agent_count }} 位下级，请先处理下级代理
              </NTooltip>
            </div>
          </div>

          <!-- 4 列核心指标条 -->
          <div class="agent-spec-bar">
            <div class="agent-spec-item">
              <div class="agent-spec-label">可用余额</div>
              <div class="agent-spec-val mono text-success">{{ fmtYuan(selectedAgent.balance) }}</div>
            </div>
            <div class="agent-spec-item">
              <div class="agent-spec-label">直属下级 / 上限</div>
              <div class="agent-spec-val mono">{{ selectedAgent.sub_agent_count }} / {{ selectedAgent.max_sub_agents }}</div>
            </div>
            <div class="agent-spec-item">
              <div class="agent-spec-label">授权卡种</div>
              <div class="agent-spec-val mono">{{ selectedAgent.perms.length }} 种</div>
            </div>
            <div class="agent-spec-item agent-spec-clickable" @click="detailTab = 'cards'">
              <div class="agent-spec-label">累计制卡（点击查看）</div>
              <div class="agent-spec-val mono text-primary">{{ selectedAgent.card_count }} 张</div>
            </div>
          </div>

          <!-- 权限与备注元信息 -->
          <div class="agent-meta-row">
            <div class="flex-row" style="gap: 6px; flex-wrap: wrap;">
              <span class="muted" style="font-size: 12px;">权限：</span>
              <NTag v-for="cap in selectedAgent.caps" :key="cap" size="tiny" :bordered="false">
                {{ AGENT_CAP_LABELS[cap] || cap }}
              </NTag>
              <span v-if="selectedAgent.caps.length === 0" class="muted" style="font-size: 12px;">仅基础制卡</span>
            </div>
            <div class="muted mono" style="font-size: 11.5px;">
              创建于 {{ fmtTime(selectedAgent.created_at) }}
              <template v-if="selectedAgent.note"> · {{ selectedAgent.note }}</template>
            </div>
          </div>
        </NCard>

        <!-- 下方 Tab 表格卡片：直属下级 + 授权卡种与拿货价 + 名下卡密 + 销量统计 -->
        <NCard bordered class="table-card-fill">
          <div class="agent-subcard-bar">
            <NTabs ref="detailTabsRef" v-model:value="detailTab" type="line" size="small" style="flex: 1;">
              <NTab name="children">直属下级 ({{ directChildren.length }})</NTab>
              <NTab name="perms">授权卡种与拿货价 ({{ selectedAgent.perms.length }})</NTab>
              <NTab name="cards">名下卡密 ({{ selectedAgent.card_count }})</NTab>
              <NTab name="sales">销量统计</NTab>
            </NTabs>
            <NButton
              v-if="detailTab === 'children' && store.canWrite && selectedAgent.level < 3"
              size="tiny"
              type="primary"
              secondary
              style="flex-shrink: 0;"
              @click="openCreate(selectedAgent)"
            >
              <template #icon><NIcon :size="12"><Plus /></NIcon></template>
              新增下级
            </NButton>
            <NButton
              v-else-if="detailTab === 'cards'"
              size="tiny"
              secondary
              style="flex-shrink: 0;"
              @click="exportAgentCards"
            >
              <template #icon><NIcon :size="12"><Download /></NIcon></template>
              导出 TXT
            </NButton>
          </div>

          <template v-if="detailTab === 'children'">
            <NDataTable
              v-if="directChildren.length > 0"
              :columns="subAgentColumns"
              :data="directChildren"
              :row-key="(r: AgentItem) => r.id"
              :row-props="subRowProps"
              :bordered="false"
              :scroll-x="800"
              flex-height
            />
            <div v-else class="agent-empty-center">
              <NEmpty
                :description="selectedAgent.level >= 3 ? '当前为三级代理，已达系统最大层级深度' : '暂无直属下级代理'"
              >
                <template v-if="store.canWrite && selectedAgent.level < 3" #extra>
                  <NButton size="small" type="primary" secondary @click="openCreate(selectedAgent)">
                    为 {{ selectedAgent.username }} 新增下级
                  </NButton>
                </template>
              </NEmpty>
            </div>
          </template>

          <NDataTable
            v-else-if="detailTab === 'perms'"
            :columns="permColumns"
            :data="selectedAgent.perms"
            :row-key="(r: AgentPermItem) => r.card_type_id"
            :bordered="false"
            :scroll-x="680"
            flex-height
          />

          <AgentSalesPanel
            v-else-if="detailTab === 'sales'"
            mode="agent"
            :agent-id="selectedAgent.id"
            :agent-name="selectedAgent.username"
            :has-sub="selectedAgent.sub_agent_count > 0"
            @select-agent="selectNode"
          />

          <template v-else>
            <div class="agent-cards-toolbar">
              <NRadioGroup
                v-if="selectedAgent.sub_agent_count > 0"
                :value="agentCardsScope"
                size="small"
                @update:value="(v: 'mine' | 'subtree') => { agentCardsScope = v; agentCardsPage = 1; loadAgentCards(); }"
              >
                <NRadioButton value="mine">仅本人</NRadioButton>
                <NRadioButton value="subtree">含下级</NRadioButton>
              </NRadioGroup>
              <NSelect
                :value="agentCardsStatus"
                :options="cardStatusOptions"
                size="small"
                style="width: 108px;"
                @update:value="(v: string) => { agentCardsStatus = v; agentCardsPage = 1; loadAgentCards(); }"
              />
              <NInput
                v-model:value="agentCardsQuery"
                size="small"
                clearable
                placeholder="搜卡密 / 备注 / 批次"
                style="width: 190px;"
                @keyup.enter="() => { agentCardsPage = 1; loadAgentCards(); }"
                @clear="() => { agentCardsPage = 1; loadAgentCards(); }"
              >
                <template #prefix>
                  <NIcon :size="13" class="muted"><Search /></NIcon>
                </template>
              </NInput>
              <NButton size="small" secondary @click="() => { agentCardsPage = 1; loadAgentCards(); }">查询</NButton>
            </div>
            <NDataTable
              class="agent-cards-table"
              :columns="agentCardColumns"
              :data="agentCards"
              :loading="agentCardsLoading"
              :row-key="(r: any) => r.id"
              :bordered="false"
              :scroll-x="agentCardsScope === 'subtree' ? 836 : 750"
              flex-height
              remote
            />
            <div class="table-card-footer" style="min-height: 42px; padding: 6px 14px;">
              <span class="muted" style="font-size: 12px;">
                共 {{ agentCardsTotal }} 张卡密{{ agentCardsScope === 'subtree' ? '（含全部下级）' : '（仅该代理本人制作）' }}
              </span>
              <NPagination
                v-if="agentCardsTotal > 20"
                :page="agentCardsPage"
                :page-size="20"
                :item-count="agentCardsTotal"
                size="small"
                @update:page="(p: number) => { agentCardsPage = p; loadAgentCards(); }"
              />
            </div>
          </template>
        </NCard>
      </div>

      <!-- 右侧：选中虚拟根「总平台（全部代理）」时展示全部一级直属代理 -->
      <NCard v-else bordered class="table-card-fill">
        <template #header>
          <div class="flex-row" style="gap: 8px;">
            <span style="font-size: 14px; font-weight: 600;">直属一级代理</span>
            <NTag size="small" :bordered="false" type="info" class="mono">{{ rootAgents.length }} 位</NTag>
          </div>
        </template>
        <template #header-extra>
          <NButton v-if="store.canWrite" size="small" type="primary" secondary @click="openCreate(null)">
            <template #icon><NIcon :size="14"><Plus /></NIcon></template>
            新增一级代理
          </NButton>
        </template>
        <NDataTable
          :columns="subAgentColumns"
          :data="rootAgents"
          :row-key="(r: AgentItem) => r.id"
          :row-props="subRowProps"
          :bordered="false"
          :scroll-x="800"
          flex-height
        />
        <div class="table-card-footer">
          <span class="muted" style="font-size: 12.5px;">点击任意行或左侧组织树节点即可进入该代理工作台，查看下级与拿货价</span>
        </div>
      </NCard>
    </div>

    <AgentSalesPanel v-else-if="tab === 'sales'" mode="global" @select-agent="jumpToAgentSales" />

    <NCard v-else-if="tab === 'ledger'" bordered class="table-card-fill">
      <NDataTable :columns="ledgerColumns" :data="ledger" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="820" flex-height remote />
      <div class="table-card-footer">
        <span class="muted" style="font-size: 12.5px;">共 {{ ledgerTotal }} 条流水</span>
        <NPagination :page="ledgerPage" :page-size="20" :item-count="ledgerTotal" size="small" @update:page="(p: number) => { ledgerPage = p; loadLedger(); }" />
      </div>
    </NCard>

    <NCard v-else bordered class="table-card-fill">
      <NScrollbar style="flex: 1; min-height: 0;" content-style="padding: 16px 20px;">
        <NEmpty v-if="notices.length === 0" description="暂无代理公告" style="padding: 48px 0;" />
        <div v-else class="flex-col" style="gap: 12px;">
          <div v-for="n in notices" :key="n.id" class="soft-panel flex-between" style="align-items: flex-start;">
            <div style="flex: 1; min-width: 0;">
              <strong style="font-size: 14px;">{{ n.title }}</strong>
              <p class="text-secondary" style="margin: 6px 0 0; font-size: 13px; white-space: pre-line;">{{ n.content }}</p>
              <div v-if="n.created_at" class="mono muted" style="font-size: 11.5px; margin-top: 6px;">{{ fmtTime(n.created_at) }}</div>
            </div>
            <NPopconfirm v-if="store.canWrite" @positive-click="delNotice(n.id)">
              <template #trigger>
                <NButton text size="small" type="error">删除</NButton>
              </template>
              确认删除此代理公告？
            </NPopconfirm>
          </div>
        </div>
      </NScrollbar>
    </NCard>

    <!-- 新增/编辑代理 Modal（680px） -->
    <NModal
      v-model:show="modalOpen"
      preset="card"
      :title="editingId ? `编辑代理 · ${agForm.username}` : selectedParent ? `新增下级代理（上级：${selectedParent.username}）` : '新增一级代理'"
      style="width: 680px;"
    >
      <NForm label-placement="top">
        <NFormItem v-if="!editingId" label="所属上级代理">
          <NSelect
            :value="agForm.parent_id ?? 0"
            :options="parentOptions"
            @update:value="(v: number) => applyParentDefaults(v || null)"
          />
        </NFormItem>
        <div style="display: grid; grid-template-columns: 1fr 1fr; gap: 0 14px;">
          <NFormItem label="代理用户名">
            <NInput v-model:value="agForm.username" :disabled="!!editingId" class="mono" />
          </NFormItem>
          <NFormItem :label="editingId ? '重置密码（留空不改）' : '登录密码'">
            <NInput v-model:value="agForm.password" type="password" show-password-on="click" />
          </NFormItem>
          <NFormItem label="昵称">
            <NInput v-model:value="agForm.nickname" />
          </NFormItem>
          <NFormItem v-if="!editingId" label="初始余额（元）">
            <NInputNumber v-model:value="agForm.balance_yuan" :min="0" :precision="2" style="width: 100%;" />
          </NFormItem>
          <NFormItem v-else label="账号状态">
            <NSelect v-model:value="agForm.status" :options="[{ label: '正常', value: 'enabled' }, { label: '冻结', value: 'frozen' }]" />
          </NFormItem>
          <NFormItem label="最多发展下级代理数">
            <NInputNumber v-model:value="agForm.max_sub_agents" :min="0" style="width: 100%;" />
          </NFormItem>
          <NFormItem label="备注">
            <NInput v-model:value="agForm.note" />
          </NFormItem>
        </div>

        <div class="soft-panel" style="margin-bottom: 16px;">
          <div style="font-size: 13px; font-weight: 500; margin-bottom: 10px;">代理能力权限</div>
          <NCheckboxGroup v-model:value="agForm.caps">
            <div style="display: grid; grid-template-columns: repeat(3, 1fr); gap: 10px;">
              <NCheckbox v-for="[key, label] in modalCapsEntries" :key="key" :value="key" :label="label" />
            </div>
          </NCheckboxGroup>
        </div>

        <div>
          <div style="font-size: 13px; font-weight: 500; margin-bottom: 8px;">
            授权卡种与拿货价（元）
            <span v-if="!editingId && selectedParent" class="muted" style="font-weight: 400; font-size: 12px; margin-left: 6px;">
              不能低于上级「{{ selectedParent.username }}」的拿货价
            </span>
          </div>
          <div class="soft-panel" style="max-height: 200px; overflow-y: auto; padding: 8px 12px;">
            <div
              v-for="ct in modalCardTypes"
              :key="ct.id"
              class="flex-between"
              style="padding: 6px 0; border-bottom: 1px solid var(--yq-divider);"
            >
              <NCheckbox v-model:checked="agForm.permMap[ct.id]!.enabled">
                <NTag size="small" :bordered="false" class="mono" style="margin-right: 6px;">{{ ct.app_id }}</NTag>
                <span>{{ ct.name }}</span>
                <span v-if="!editingId && selectedParent" class="mono muted" style="margin-left: 6px; font-size: 11.5px;">
                  (底价 ¥{{ ct.min_yuan.toFixed(2) }})
                </span>
              </NCheckbox>
              <NInputNumber
                v-if="agForm.permMap[ct.id]?.enabled"
                v-model:value="agForm.permMap[ct.id]!.price_yuan"
                size="small"
                :min="ct.min_yuan"
                :precision="2"
                style="width: 116px;"
              />
            </div>
            <NEmpty v-if="modalCardTypes.length === 0" size="small" description="暂无允许授权的卡种" />
          </div>
        </div>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="modalOpen = false">取消</NButton>
          <NButton type="primary" :loading="saving" @click="saveAgent">保存代理</NButton>
        </div>
      </template>
    </NModal>

    <!-- 充扣 Modal（420px） -->
    <NModal v-model:show="balOpen" preset="card" :title="`代理余额调整 · ${balAgent?.username}`" style="width: 420px;">
      <NForm label-placement="top">
        <NFormItem label="变动金额（元，正数充值 / 负数扣款）">
          <NInputNumber v-model:value="balYuan" :precision="2" style="width: 100%;" />
        </NFormItem>
        <NFormItem label="备注说明" :show-feedback="false">
          <NInput v-model:value="balNote" placeholder="如：线下转账充值" />
        </NFormItem>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="balAgent = null">取消</NButton>
          <NButton type="primary" @click="submitBalance">确认调整</NButton>
        </div>
      </template>
    </NModal>

    <!-- 发布公告 Modal（520px） -->
    <NModal v-model:show="noticeModal" preset="card" title="发布代理公告" style="width: 520px;">
      <NForm label-placement="top">
        <NFormItem label="公告标题">
          <NInput v-model:value="noticeForm.title" placeholder="简明标题" />
        </NFormItem>
        <NFormItem label="公告正文" :show-feedback="false">
          <NInput v-model:value="noticeForm.content" type="textarea" :rows="4" placeholder="向全部代理工作台展示的公告内容…" />
        </NFormItem>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="noticeModal = false">取消</NButton>
          <NButton type="primary" @click="saveNotice">发布公告</NButton>
        </div>
      </template>
    </NModal>
  </div>
</template>

<style scoped>
.agent-org-grid {
  display: grid;
  grid-template-columns: 300px minmax(0, 1fr);
  gap: 14px;
  flex: 1;
  min-height: 0;
}

@media (max-width: 960px) {
  .agent-org-grid {
    grid-template-columns: 1fr;
  }
}

.agent-tree-search {
  padding: 10px 12px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.agent-org-tree :deep(.n-tree-node-content) {
  padding-top: 3px;
  padding-bottom: 3px;
}

.agent-org-tree :deep(.agent-node-dot) {
  display: inline-block;
  width: 7px;
  height: 7px;
  border-radius: 50%;
  flex-shrink: 0;
}

.agent-org-tree :deep(.agent-node-label) {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  min-width: 0;
  max-width: 100%;
}

.agent-org-tree :deep(.agent-node-name) {
  font-weight: 500;
  white-space: nowrap;
}

.agent-org-tree :deep(.agent-node-nick) {
  font-size: 12px;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.agent-detail-col {
  display: flex;
  flex-direction: column;
  gap: 14px;
  min-width: 0;
  min-height: 0;
}

.agent-profile-card {
  flex-shrink: 0;
}

.agent-profile-head {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  gap: 12px;
  flex-wrap: wrap;
}

.agent-spec-bar {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 10px;
  margin-top: 12px;
  padding: 10px 12px;
  background-color: var(--yq-surface-soft);
  border: 1px solid var(--yq-divider);
  border-radius: 6px;
}

.agent-spec-label {
  font-size: 11.5px;
  color: var(--yq-ink-3);
  margin-bottom: 2px;
}

.agent-spec-val {
  font-size: 16px;
  font-weight: 600;
  color: var(--yq-ink);
  line-height: 1.3;
}

.agent-meta-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  flex-wrap: wrap;
  margin-top: 10px;
  padding-top: 10px;
  border-top: 1px solid var(--yq-divider);
}

.agent-subcard-bar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 6px 16px 0;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.agent-subcard-bar :deep(.n-tabs-nav) {
  line-height: 1.4;
}

.agent-subcard-bar :deep(.n-tabs-nav-scroll-wrapper),
.agent-subcard-bar :deep(.n-tabs-nav--line-type .n-tabs-nav-scroll-content) {
  border-bottom: none !important;
}

.agent-spec-clickable {
  cursor: pointer;
  border-radius: 4px;
  padding: 2px 6px;
  margin: -2px -6px;
  transition: background-color 0.15s;
}

.agent-spec-clickable:hover {
  background-color: var(--yq-primary-wash);
}

.agent-cards-toolbar {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 8px;
  padding: 10px 16px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.agent-cards-table :deep(.n-data-table-th),
.agent-cards-table :deep(.n-data-table-td) {
  padding-left: 10px;
  padding-right: 10px;
}

.agent-empty-center {
  flex: 1;
  display: flex;
  align-items: center;
  justify-content: center;
  padding: 32px 16px;
}
</style>

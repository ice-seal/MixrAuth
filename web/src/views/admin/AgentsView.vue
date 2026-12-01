<script setup lang="ts">
import { computed, h, onMounted, reactive, ref, watch } from 'vue';
import {
  NCard,
  NTabs,
  NTab,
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
  NCheckbox,
  NCheckboxGroup,
  NPopconfirm,
  NScrollbar,
  NEmpty,
  NTooltip,
  type DataTableColumns,
  type DataTableRowKey,
} from 'naive-ui';
import { Plus, Search, ChevronsUpDown } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { AGENT_CAP_LABELS, fmtTime, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';

interface AgentTreeNode {
  id: number;
  username: string;
  nickname: string;
  status: string;
  parent_id: number | null;
  parent_username?: string | null;
  level: number;
  balance: number;
  max_sub_agents: number;
  note: string;
  caps: string[];
  perms: any[];
  card_count: number;
  sub_agent_count: number;
  created_at: number;
  children?: AgentTreeNode[];
}

const store = useAppStore();
const tab = ref<'agents' | 'ledger' | 'notices'>('agents');

const agents = ref<AgentTreeNode[]>([]);
const agentTotal = ref(0);
const agentSearch = ref('');
const expandedKeys = ref<DataTableRowKey[]>([]);
const allCardTypes = ref<Array<{ id: number; app_id: string; name: string; price: number }>>([]);

const ledger = ref<any[]>([]);
const ledgerTotal = ref(0);
const ledgerPage = ref(1);

const notices = ref<any[]>([]);

async function loadAllCardTypes() {
  const res: any[] = [];
  for (const a of store.apps) {
    const cts = await adminApi.get<any[]>(`/apps/${encodeURIComponent(a.app_id)}/card-types`);
    for (const ct of cts) if (ct.agent_allowed && ct.enabled) res.push(ct);
  }
  allCardTypes.value = res;
}

function collectParentKeys(nodes: AgentTreeNode[], out: DataTableRowKey[] = []): DataTableRowKey[] {
  for (const n of nodes) {
    if (n.children && n.children.length > 0) {
      out.push(n.id);
      collectParentKeys(n.children, out);
    }
  }
  return out;
}

const agentTree = computed<AgentTreeNode[]>(() => {
  const map = new Map<number, AgentTreeNode>();
  for (const a of agents.value) {
    map.set(a.id, { ...a });
  }
  const roots: AgentTreeNode[] = [];
  for (const a of agents.value) {
    const node = map.get(a.id)!;
    if (node.parent_id && map.has(node.parent_id)) {
      const parent = map.get(node.parent_id)!;
      if (!parent.children) parent.children = [];
      parent.children.push(node);
    } else {
      roots.push(node);
    }
  }
  return roots;
});

const filteredAgentTree = computed<AgentTreeNode[]>(() => {
  const q = agentSearch.value.trim().toLowerCase();
  if (!q) return agentTree.value;
  function filterNodes(nodes: AgentTreeNode[]): AgentTreeNode[] {
    const out: AgentTreeNode[] = [];
    for (const n of nodes) {
      const selfHit =
        n.username.toLowerCase().includes(q) ||
        (n.nickname || '').toLowerCase().includes(q) ||
        (n.note || '').toLowerCase().includes(q) ||
        (n.parent_username || '').toLowerCase().includes(q);
      const childHits = n.children ? filterNodes(n.children) : [];
      if (selfHit || childHits.length > 0) {
        out.push(childHits.length > 0 ? { ...n, children: childHits } : { ...n, children: undefined });
      }
    }
    return out;
  }
  return filterNodes(agentTree.value);
});

const allParentKeys = computed(() => collectParentKeys(filteredAgentTree.value));
const isAllExpanded = computed(
  () => allParentKeys.value.length > 0 && allParentKeys.value.every((k) => expandedKeys.value.includes(k)),
);

function toggleExpandAll() {
  expandedKeys.value = isAllExpanded.value ? [] : [...allParentKeys.value];
}

watch(agentSearch, () => {
  if (agentSearch.value.trim()) {
    expandedKeys.value = [...allParentKeys.value];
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

async function loadAgents() {
  const r = await adminApi.get<{ total: number; items: AgentTreeNode[] }>('/agents?page=1&pageSize=1000');
  agents.value = r.items;
  agentTotal.value = r.total;
  expandedKeys.value = collectParentKeys(agentTree.value);
}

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
    const allowed = new Map<number, number>(p.perms.map((x: any) => [x.card_type_id, x.effective_price]));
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
    const parentPriceMap = new Map<number, number>(p.perms.map((x: any) => [x.card_type_id, x.effective_price]));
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

function openCreate(parent?: AgentTreeNode) {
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

function openEdit(ag: any) {
  editingId.value = ag.id;
  const existing = new Map<number, number>(ag.perms.map((p: any) => [p.card_type_id, p.effective_price]));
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
      notify.success('代理信息已更新');
    } else {
      await adminApi.post('/agents', {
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
      notify.success('代理创建成功');
    }
    modalOpen.value = false;
    await Promise.all([loadAgents(), loadLedger()]);
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

async function removeAgent(ag: any) {
  if (!(await confirmAction({ title: `删除代理「${ag.username}」`, message: '删除后该代理无法登录，已生成的卡密保持不受影响。', danger: true }))) return;
  try {
    await adminApi.del(`/agents/${ag.id}`);
    notify.success('代理已删除');
    await loadAgents();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 充值/扣款弹窗（420px）
const balAgent = ref<any | null>(null);
const balOpen = computed({
  get: () => Boolean(balAgent.value),
  set: (v: boolean) => {
    if (!v) balAgent.value = null;
  },
});
const balYuan = ref(100);
const balNote = ref('');

async function submitBalance() {
  if (!balAgent.value) return;
  try {
    await adminApi.post(`/agents/${balAgent.value.id}/balance`, {
      delta: Math.round(balYuan.value * 100),
      note: balNote.value.trim(),
    });
    notify.success('余额已变动');
    balAgent.value = null;
    balNote.value = '';
    await Promise.all([loadAgents(), loadLedger()]);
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

function levelTagMeta(level: number): { label: string; type: 'info' | 'warning' | 'default' } {
  if (level <= 1) return { label: '一级 · L1', type: 'info' };
  if (level === 2) return { label: '二级 · L2', type: 'warning' };
  return { label: `三级 · L${level}`, type: 'default' };
}

function agentRowClass(row: AgentTreeNode): string {
  if (row.level === 2) return 'agent-row-l2';
  if (row.level >= 3) return 'agent-row-l3';
  return '';
}

const agentColumns = computed<DataTableColumns<AgentTreeNode>>(() => [
  {
    title: '代理账号',
    key: 'username',
    width: 320,
    render: (ag) =>
      h('div', { class: 'agent-tree-cell' }, [
        ag.level > 1 ? h('span', { class: 'agent-tree-branch', 'aria-hidden': 'true' }) : null,
        h('div', { style: 'min-width: 0;' }, [
          h('div', { style: 'display:inline-flex;align-items:center;gap:6px;flex-wrap:wrap;font-weight:500;' }, [
            h('span', null, ag.username),
            ag.nickname ? h('span', { class: 'muted', style: 'font-weight:400;font-size:12px;' }, `(${ag.nickname})`) : null,
            ag.sub_agent_count > 0
              ? h(NTag, { size: 'tiny', bordered: false, type: 'info', class: 'mono' }, () => `${ag.sub_agent_count} 下级`)
              : null,
          ]),
          h('div', { class: 'muted', style: 'font-size:11.5px;' }, ag.note || fmtTime(ag.created_at)),
        ]),
      ]),
  },
  {
    title: '层级',
    key: 'level',
    width: 96,
    render: (ag) => {
      const m = levelTagMeta(ag.level);
      return h(NTag, { size: 'small', bordered: false, type: m.type, class: 'mono' }, () => m.label);
    },
  },
  {
    title: '上级代理',
    key: 'parent_username',
    width: 120,
    ellipsis: { tooltip: true },
    render: (ag) =>
      ag.parent_username
        ? h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, ag.parent_username)
        : h('span', { class: 'muted', style: 'font-size:12.5px;' }, '直属'),
  },
  {
    title: '可用余额',
    key: 'balance',
    width: 118,
    render: (ag) => h('span', { class: 'mono text-success', style: 'font-weight:600;' }, fmtYuan(ag.balance)),
  },
  {
    title: '授权卡种',
    key: 'perms',
    width: 88,
    render: (ag) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, `${ag.perms.length} 种`),
  },
  {
    title: '累计制卡',
    key: 'card_count',
    width: 88,
    render: (ag) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, `${ag.card_count} 张`),
  },
  {
    title: '状态',
    key: 'status',
    width: 80,
    render: (ag) => h(NTag, { size: 'small', bordered: false, type: ag.status === 'enabled' ? 'success' : 'error' }, () => (ag.status === 'enabled' ? '正常' : '冻结')),
  },
  {
    title: '操作',
    key: 'actions',
    width: 196,
    fixed: 'right',
    render: (ag) =>
      store.canWrite
        ? h('div', { style: 'display:inline-flex;gap:12px;white-space:nowrap;' }, [
            h(
              NButton,
              {
                text: true,
                size: 'small',
                type: 'primary',
                onClick: () => {
                  balAgent.value = ag;
                  balYuan.value = 100;
                },
              },
              () => '充扣',
            ),
            ag.level < 3
              ? h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => openCreate(ag) }, () => '加下级')
              : null,
            h(NButton, { text: true, size: 'small', onClick: () => openEdit(ag) }, () => '编辑'),
            h(NButton, { text: true, size: 'small', type: 'error', onClick: () => removeAgent(ag) }, () => '删除'),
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
            <NButton type="primary" :disabled="!store.canWrite" @click="openCreate()">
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
      <NTab name="agents">代理列表 ({{ agentTotal }})</NTab>
      <NTab name="ledger">余额流水 ({{ ledgerTotal }})</NTab>
      <NTab name="notices">代理公告 ({{ notices.length }})</NTab>
    </NTabs>

    <NCard v-if="tab === 'agents'" bordered class="table-card-fill">
      <div class="agent-tree-toolbar">
        <NInput
          v-model:value="agentSearch"
          clearable
          placeholder="搜索代理账号 / 昵称 / 备注"
          style="width: 260px;"
        >
          <template #prefix>
            <NIcon :size="14" class="muted"><Search /></NIcon>
          </template>
        </NInput>
        <NButton v-if="allParentKeys.length > 0" secondary size="small" @click="toggleExpandAll">
          <template #icon><NIcon :size="14"><ChevronsUpDown /></NIcon></template>
          {{ isAllExpanded ? '全部折叠' : '全部展开' }}
        </NButton>
      </div>
      <NDataTable
        v-model:expanded-row-keys="expandedKeys"
        class="agent-tree-table"
        :columns="agentColumns"
        :data="filteredAgentTree"
        :row-key="(r: AgentTreeNode) => r.id"
        :row-class-name="agentRowClass"
        :indent="24"
        :bordered="false"
        :scroll-x="1100"
        flex-height
      />
      <div class="table-card-footer">
        <span class="muted" style="font-size: 12.5px;">
          共 {{ agentTotal }} 位代理商（一级 {{ levelStats[1] }} · 二级 {{ levelStats[2] }} · 三级 {{ levelStats[3] }}）
        </span>
        <span class="muted" style="font-size: 12px;">树形层级展示，点击账号左侧箭头可折叠或展开下级分支</span>
      </div>
    </NCard>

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
.agent-tree-toolbar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  padding: 12px 16px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.agent-tree-table :deep(.n-data-table-td:first-child) {
  white-space: nowrap;
}

.agent-tree-table :deep(.n-data-table-expand-trigger),
.agent-tree-table :deep(.n-data-table-expand-placeholder) {
  vertical-align: middle;
}

.agent-tree-table :deep(.agent-tree-cell) {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  vertical-align: middle;
  white-space: normal;
}

.agent-tree-table :deep(.agent-tree-branch) {
  display: inline-block;
  width: 14px;
  height: 16px;
  margin-top: -8px;
  border-left: 1.5px solid var(--yq-primary);
  border-bottom: 1.5px solid var(--yq-primary);
  border-bottom-left-radius: 4px;
  opacity: 0.5;
  flex-shrink: 0;
}

.agent-tree-table :deep(.n-data-table-tr.agent-row-l2:not(:hover) td) {
  background-color: rgba(43, 122, 140, 0.032);
}

.agent-tree-table :deep(.n-data-table-tr.agent-row-l3:not(:hover) td) {
  background-color: rgba(43, 122, 140, 0.068);
}

:global(.dark) .agent-tree-table :deep(.n-data-table-tr.agent-row-l2:not(:hover) td) {
  background-color: rgba(91, 184, 201, 0.05);
}

:global(.dark) .agent-tree-table :deep(.n-data-table-tr.agent-row-l3:not(:hover) td) {
  background-color: rgba(91, 184, 201, 0.095);
}
</style>

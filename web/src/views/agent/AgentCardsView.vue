<script setup lang="ts">
import { computed, h, onMounted, reactive, ref, watch } from 'vue';
import { useRouter } from 'vue-router';
import {
  NButton,
  NCard,
  NCheckbox,
  NEmpty,
  NForm,
  NFormItem,
  NIcon,
  NInput,
  NInputNumber,
  NModal,
  NScrollbar,
  NSelect,
  NTag,
  NTree,
  type TreeOption,
} from 'naive-ui';
import {
  ChevronsUpDown,
  Download,
  Pencil,
  Plus,
  PlusCircle,
  Search,
  Wallet,
} from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { AGENT_CAP_LABELS, fmtTime, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import AgentCardsPanel from '@/components/AgentCardsPanel.vue';

interface SubAgentItem {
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
  perms: Array<{ card_type_id: number; effective_price: number; name: string; app_id: string }>;
  card_count: number;
  sub_agent_count: number;
  created_at: number;
}

type TreeKey = 'self' | number;

const router = useRouter();
const store = useAppStore();
const caps = computed(() => new Set(store.agent?.caps ?? []));
const canSubAgent = computed(() => caps.value.has('sub_agent') && (store.agent?.level ?? 1) < 3);

const subAgents = ref<SubAgentItem[]>([]);
const myCardCount = ref(0);
const myCardTypes = ref<Array<{ card_type_id: number; app_id: string; app_name: string; name: string; effective_price: number }>>([]);
const searchTree = ref('');
const selectedKey = ref<TreeKey>('self');
const expandedKeys = ref<Array<string | number>>(['self']);
const cardsPanelRef = ref<InstanceType<typeof AgentCardsPanel> | null>(null);

const subMap = computed(() => {
  const m = new Map<number, SubAgentItem>();
  for (const s of subAgents.value) m.set(s.id, s);
  return m;
});

const directChildrenCount = computed(
  () => subAgents.value.filter((s) => s.parent_id === store.agent?.id).length,
);

const selectedSub = computed<SubAgentItem | null>(() =>
  typeof selectedKey.value === 'number' ? subMap.value.get(selectedKey.value) ?? null : null,
);

const isSelectedDirect = computed(
  () => Boolean(selectedSub.value && selectedSub.value.parent_id === store.agent?.id),
);

const parentLabelForSelected = computed<{ key: TreeKey; name: string } | null>(() => {
  const sub = selectedSub.value;
  if (!sub || !sub.parent_id) return null;
  if (sub.parent_id === store.agent?.id) {
    return { key: 'self', name: store.agent?.username || '本人' };
  }
  const p = subMap.value.get(sub.parent_id);
  return p ? { key: p.id, name: p.username } : null;
});

const treeData = computed<TreeOption[]>(() => {
  const myId = store.agent?.id;
  const childrenMap = new Map<number, SubAgentItem[]>();
  const directSubs: SubAgentItem[] = [];
  for (const s of subAgents.value) {
    if (s.parent_id === myId || !s.parent_id || !subMap.value.has(s.parent_id)) {
      directSubs.push(s);
    } else {
      const list = childrenMap.get(s.parent_id) ?? [];
      list.push(s);
      childrenMap.set(s.parent_id, list);
    }
  }
  const toOption = (s: SubAgentItem): TreeOption => {
    const kids = childrenMap.get(s.id) ?? [];
    return {
      key: s.id,
      label: s.username,
      agent: s,
      children: kids.length > 0 ? kids.map(toOption) : undefined,
    };
  };
  return [
    {
      key: 'self',
      label: store.agent?.username || '本人',
      isSelf: true,
      children: directSubs.map(toOption),
    },
  ];
});

const allExpandableKeys = computed<Array<string | number>>(() => {
  const keys: Array<string | number> = ['self'];
  const parentIds = new Set<number>();
  for (const s of subAgents.value) {
    if (s.parent_id && subMap.value.has(s.parent_id)) parentIds.add(s.parent_id);
  }
  for (const id of parentIds) keys.push(id);
  return keys;
});

const isAllExpanded = computed(
  () => allExpandableKeys.value.length > 1 && allExpandableKeys.value.every((k) => expandedKeys.value.includes(k)),
);

function toggleExpandAll() {
  expandedKeys.value = isAllExpanded.value ? ['self'] : [...allExpandableKeys.value];
}

function selectNode(key: TreeKey) {
  if (typeof key === 'number' && key === store.agent?.id) {
    selectedKey.value = 'self';
    return;
  }
  if (typeof key === 'number' && !subMap.value.has(key)) {
    selectedKey.value = 'self';
    return;
  }
  selectedKey.value = key;
  if (typeof key === 'number') {
    const sub = subMap.value.get(key);
    if (sub) {
      const next = new Set(expandedKeys.value);
      next.add('self');
      let pid = sub.parent_id;
      while (pid && subMap.value.has(pid)) {
        next.add(pid);
        pid = subMap.value.get(pid)!.parent_id;
      }
      expandedKeys.value = [...next];
    }
  }
}

function filterTreeNode(pattern: string, option: TreeOption): boolean {
  const q = pattern.trim().toLowerCase();
  if (!q) return true;
  if (option.isSelf) {
    const me = store.agent;
    return Boolean(
      me &&
        (me.username.toLowerCase().includes(q) ||
          (me.nickname || '').toLowerCase().includes(q) ||
          '本人'.includes(q)),
    );
  }
  const ag = option.agent as SubAgentItem | undefined;
  if (!ag) return false;
  return (
    ag.username.toLowerCase().includes(q) ||
    (ag.nickname || '').toLowerCase().includes(q) ||
    (ag.note || '').toLowerCase().includes(q)
  );
}

watch(searchTree, (val) => {
  if (val.trim()) expandedKeys.value = [...allExpandableKeys.value];
});

function renderTreePrefix({ option }: { option: TreeOption }) {
  if (option.isSelf) {
    return h('span', { class: 'agent-node-dot', style: { backgroundColor: 'var(--yq-primary)' } });
  }
  const ag = option.agent as SubAgentItem | undefined;
  if (!ag) return null;
  return h('span', {
    class: 'agent-node-dot',
    style: { backgroundColor: ag.status === 'enabled' ? 'var(--yq-success)' : 'var(--yq-danger)' },
  });
}

function renderTreeLabel({ option }: { option: TreeOption }) {
  if (option.isSelf) {
    const me = store.agent;
    const showNick = Boolean(me?.nickname && me.nickname !== me.username);
    return h('span', { class: 'agent-node-label' }, [
      h('span', { class: 'agent-node-name', style: 'font-weight: 600;' }, me?.username || '本人'),
      showNick ? h('span', { class: 'agent-node-nick muted' }, me!.nickname) : null,
      h(NTag, { size: 'tiny', bordered: false, type: 'info', style: 'padding: 0 5px;' }, () => '本人'),
    ]);
  }
  const ag = option.agent as SubAgentItem | undefined;
  if (!ag) return String(option.label ?? '');
  const showNick = Boolean(ag.nickname && ag.nickname !== ag.username);
  return h('span', { class: 'agent-node-label' }, [
    h('span', { class: 'agent-node-name' }, ag.username),
    showNick ? h('span', { class: 'agent-node-nick muted' }, ag.nickname) : null,
  ]);
}

function renderTreeSuffix({ option }: { option: TreeOption }) {
  if (option.isSelf) {
    return h('span', { class: 'mono muted', style: 'font-size: 11px;' }, `L${store.agent?.level ?? 1}`);
  }
  const ag = option.agent as SubAgentItem | undefined;
  if (!ag) return null;
  return h('span', { class: 'mono muted', style: 'font-size: 11px;' }, `L${ag.level}`);
}

function levelLabel(level: number): string {
  if (level <= 1) return '一级代理';
  if (level === 2) return '二级代理';
  if (level === 3) return '三级代理';
  return `${level}级代理`;
}

async function loadAll(preferredId?: number) {
  const reqs: Promise<any>[] = [agentApi.get<any[]>('/card-types')];
  if (canSubAgent.value) {
    reqs.push(agentApi.get<{ items: SubAgentItem[]; my_card_count?: number }>('/sub-agents?pageSize=1000'));
  }
  const [cts, subsRes] = await Promise.all(reqs);
  myCardTypes.value = cts ?? [];
  if (subsRes) {
    subAgents.value = subsRes.items ?? [];
    myCardCount.value = Number(subsRes.my_card_count ?? 0);
    expandedKeys.value = [...allExpandableKeys.value];
    if (preferredId && subMap.value.has(preferredId)) {
      selectNode(preferredId);
    } else if (typeof selectedKey.value === 'number' && !subMap.value.has(selectedKey.value)) {
      selectedKey.value = 'self';
    }
  }
}

onMounted(async () => {
  await loadAll();
});

// 开设 / 编辑直属下级代理
const modalOpen = ref(false);
const editingSub = ref<SubAgentItem | null>(null);
const saving = ref(false);
const form = reactive({
  username: '',
  password: '',
  nickname: '',
  status: 'enabled' as 'enabled' | 'frozen',
  balance_yuan: 0,
  permMap: {} as Record<number, { enabled: boolean; price_yuan: number; min_yuan: number }>,
});

function openCreate() {
  editingSub.value = null;
  const pm: Record<number, { enabled: boolean; price_yuan: number; min_yuan: number }> = {};
  for (const ct of myCardTypes.value) {
    const min = ct.effective_price / 100;
    pm[ct.card_type_id] = { enabled: false, price_yuan: min, min_yuan: min };
  }
  Object.assign(form, { username: '', password: '', nickname: '', status: 'enabled', balance_yuan: 0, permMap: pm });
  modalOpen.value = true;
}

function openEdit(s: SubAgentItem) {
  editingSub.value = s;
  const existing = new Map<number, number>((s.perms ?? []).map((p) => [p.card_type_id, p.effective_price]));
  const pm: Record<number, { enabled: boolean; price_yuan: number; min_yuan: number }> = {};
  for (const ct of myCardTypes.value) {
    const min = ct.effective_price / 100;
    const cur = existing.get(ct.card_type_id);
    pm[ct.card_type_id] = {
      enabled: cur !== undefined,
      price_yuan: cur !== undefined ? Math.max(min, cur / 100) : min,
      min_yuan: min,
    };
  }
  Object.assign(form, {
    username: s.username,
    password: '',
    nickname: s.nickname || '',
    status: s.status === 'frozen' ? 'frozen' : 'enabled',
    balance_yuan: 0,
    permMap: pm,
  });
  modalOpen.value = true;
}

async function saveSub() {
  const perms = Object.entries(form.permMap)
    .filter(([, v]) => v.enabled)
    .map(([id, v]) => ({ card_type_id: Number(id), price: Math.round(v.price_yuan * 100) }));
  saving.value = true;
  try {
    let targetId: number | undefined;
    if (editingSub.value) {
      await agentApi.put(`/sub-agents/${editingSub.value.id}`, {
        nickname: form.nickname,
        ...(form.password ? { password: form.password } : {}),
        status: form.status,
        perms,
      });
      targetId = editingSub.value.id;
      notify.success('下级代理已更新');
    } else {
      const created = await agentApi.post<{ id: number }>('/sub-agents', {
        username: form.username.trim(),
        password: form.password,
        nickname: form.nickname,
        balance: Math.max(0, Math.round(form.balance_yuan * 100)),
        perms,
      });
      targetId = created.id;
      notify.success('下级代理创建成功');
    }
    modalOpen.value = false;
    await Promise.all([loadAll(targetId), store.loadAgentSession()]);
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

// 1:1 余额划转
const transferTarget = ref<SubAgentItem | null>(null);
const transferOpen = computed({
  get: () => Boolean(transferTarget.value),
  set: (v: boolean) => {
    if (!v) transferTarget.value = null;
  },
});
const transferYuan = ref(50);

function openTransfer(s: SubAgentItem) {
  transferTarget.value = s;
  transferYuan.value = 50;
}

async function doTransfer() {
  if (!transferTarget.value) return;
  const keepId = transferTarget.value.id;
  try {
    const res = await agentApi.post<{ balance: number }>(`/sub-agents/${transferTarget.value.id}/transfer`, {
      amount: Math.round(transferYuan.value * 100),
    });
    if (store.agent) store.agent.balance = res.balance;
    notify.success('余额划转成功');
    transferTarget.value = null;
    await loadAll(keepId);
  } catch (e: any) {
    notify.error(e.message);
  }
}

const showAppTagInModal = computed(() => {
  const apps = new Set(myCardTypes.value.map((c) => c.app_id));
  return apps.size > 1;
});
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">{{ canSubAgent ? '代理与卡密' : '卡密与销量' }}</h1>
        <p class="page-head-sub">
          {{
            canSubAgent
              ? '管理下级代理、定价授权与 1:1 余额划转，按代理查看卡密与销量'
              : '按时间区间、激活状态与卡类型查看本人制卡与核销销量'
          }}
        </p>
      </div>
      <div class="toolbar-group" style="gap: 8px;">
        <NButton v-if="canSubAgent" type="primary" @click="openCreate">
          <template #icon><NIcon :size="15"><Plus /></NIcon></template>
          开设下级代理
        </NButton>
        <template v-else>
          <NButton secondary @click="cardsPanelRef?.exportCards('csv')">
            <template #icon><NIcon :size="14"><Download /></NIcon></template>
            导出 CSV
          </NButton>
          <NButton secondary @click="cardsPanelRef?.exportCards('txt')">
            <template #icon><NIcon :size="14"><Download /></NIcon></template>
            导出 TXT
          </NButton>
        </template>
      </div>
    </div>

    <!-- 有下级权限：与管理端完全一致的「左树 + 右工作台」 -->
    <div v-if="canSubAgent" class="agent-org-grid">
      <!-- 左侧代理树 -->
      <NCard bordered class="table-card-fill">
        <template #header>
          <div class="flex-row" style="gap: 6px;">
            <span style="font-size: 14px; font-weight: 600;">代理列表</span>
            <span class="mono muted" style="font-size: 12px; font-weight: 400;">{{ subAgents.length + 1 }}</span>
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
            v-model:value="searchTree"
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
            class="agent-org-tree"
            show-line
            block-line
            :data="treeData"
            :selected-keys="[selectedKey]"
            v-model:expanded-keys="expandedKeys"
            :pattern="searchTree"
            :filter="filterTreeNode"
            :show-irrelevant-nodes="false"
            :render-prefix="renderTreePrefix"
            :render-label="renderTreeLabel"
            :render-suffix="renderTreeSuffix"
            @update:selected-keys="(keys: Array<string | number>) => { if (keys.length) selectNode(keys[0] as TreeKey); }"
          />
        </NScrollbar>

        <div class="table-card-footer" style="padding: 8px 12px; min-height: 40px;">
          <span class="mono muted" style="font-size: 11.5px;">
            直属下级 {{ directChildrenCount }} / {{ store.agent?.max_sub_agents ?? 0 }} · 团队 {{ subAgents.length + 1 }} 人
          </span>
        </div>
      </NCard>

      <!-- 右侧：本人或选中下级的紧凑资料条 + 卡密与销量 -->
      <div class="agent-detail-col">
        <!-- 本人资料条 -->
        <NCard v-if="!selectedSub && store.agent" bordered size="small" class="agent-profile-card">
          <div class="agent-profile-head">
            <div class="flex-row" style="gap: 8px; flex-wrap: wrap; min-width: 0;">
              <span style="font-size: 16.5px; font-weight: 600;">{{ store.agent.username }}</span>
              <span
                v-if="store.agent.nickname && store.agent.nickname !== store.agent.username"
                class="muted"
                style="font-size: 13px;"
              >
                ({{ store.agent.nickname }})
              </span>
              <NTag size="small" :bordered="false" type="info">
                {{ levelLabel(store.agent.level) }}
              </NTag>
              <NTag size="small" :bordered="false" type="success">本人</NTag>
            </div>

            <div class="toolbar-group" style="flex-shrink: 0;">
              <NButton size="small" type="primary" secondary @click="router.push('/agent/make')">
                <template #icon><NIcon :size="14"><PlusCircle /></NIcon></template>
                前往制卡
              </NButton>
            </div>
          </div>

          <div class="agent-profile-summary">
            <div class="agent-summary-metrics">
              <div class="agent-summary-item">
                <span class="agent-summary-label">可用余额</span>
                <span class="agent-summary-val mono text-success">{{ fmtYuan(store.agent.balance) }}</span>
              </div>
              <span class="agent-summary-sep" />
              <div class="agent-summary-item">
                <span class="agent-summary-label">授权卡种</span>
                <span class="agent-summary-val mono">{{ myCardTypes.length }} 种</span>
              </div>
              <span class="agent-summary-sep" />
              <div class="agent-summary-item">
                <span class="agent-summary-label">下级名额</span>
                <span class="agent-summary-val mono">{{ directChildrenCount }} / {{ store.agent.max_sub_agents }}</span>
              </div>
            </div>
          </div>

          <div class="agent-meta-row">
            <div class="flex-row" style="gap: 6px; flex-wrap: wrap;">
              <span class="muted" style="font-size: 12px;">权限：</span>
              <NTag v-for="cap in store.agent.caps" :key="cap" size="tiny" :bordered="false">
                {{ AGENT_CAP_LABELS[cap] || cap }}
              </NTag>
              <span v-if="store.agent.caps.length === 0" class="muted" style="font-size: 12px;">仅基础制卡</span>
            </div>
          </div>
        </NCard>

        <!-- 下级代理资料条 -->
        <NCard v-else-if="selectedSub" bordered size="small" class="agent-profile-card">
          <div class="agent-profile-head">
            <div class="flex-row" style="gap: 8px; flex-wrap: wrap; min-width: 0;">
              <span style="font-size: 16.5px; font-weight: 600;">{{ selectedSub.username }}</span>
              <span
                v-if="selectedSub.nickname && selectedSub.nickname !== selectedSub.username"
                class="muted"
                style="font-size: 13px;"
              >
                ({{ selectedSub.nickname }})
              </span>
              <NTag size="small" :bordered="false" :type="selectedSub.status === 'enabled' ? 'success' : 'error'">
                {{ selectedSub.status === 'enabled' ? '正常' : '已冻结' }}
              </NTag>
              <NTag size="small" :bordered="false" type="info">
                {{ levelLabel(selectedSub.level) }}
              </NTag>
              <span v-if="parentLabelForSelected" class="muted" style="font-size: 12px; display: inline-flex; align-items: center; gap: 3px;">
                上级：
                <NButton text size="tiny" type="primary" @click="selectNode(parentLabelForSelected.key)">
                  {{ parentLabelForSelected.name }}
                </NButton>
              </span>
            </div>

            <div v-if="isSelectedDirect" class="toolbar-group" style="flex-shrink: 0;">
              <NButton size="small" type="primary" secondary @click="openTransfer(selectedSub)">
                <template #icon><NIcon :size="14"><Wallet /></NIcon></template>
                划转余额
              </NButton>
              <NButton size="small" secondary @click="openEdit(selectedSub)">
                <template #icon><NIcon :size="14"><Pencil /></NIcon></template>
                编辑
              </NButton>
            </div>
          </div>

          <div class="agent-profile-summary">
            <div class="agent-summary-metrics">
              <div class="agent-summary-item">
                <span class="agent-summary-label">可用余额</span>
                <span class="agent-summary-val mono text-success">{{ fmtYuan(selectedSub.balance) }}</span>
              </div>
              <span class="agent-summary-sep" />
              <div class="agent-summary-item">
                <span class="agent-summary-label">授权卡种</span>
                <span class="agent-summary-val mono">{{ selectedSub.perms.length }} 种</span>
                <NButton
                  v-if="isSelectedDirect"
                  text
                  size="tiny"
                  type="primary"
                  style="margin-left: 2px; font-size: 12px;"
                  @click="openEdit(selectedSub)"
                >
                  调价
                </NButton>
              </div>
              <template v-if="selectedSub.level < 3">
                <span class="agent-summary-sep" />
                <div class="agent-summary-item">
                  <span class="agent-summary-label">下级名额</span>
                  <span class="agent-summary-val mono">{{ selectedSub.sub_agent_count }} / {{ selectedSub.max_sub_agents }}</span>
                </div>
              </template>
            </div>

            <div class="muted mono" style="font-size: 11.5px;">
              创建于 {{ fmtTime(selectedSub.created_at) }}
              <template v-if="selectedSub.note"> · {{ selectedSub.note }}</template>
            </div>
          </div>

          <div class="agent-meta-row">
            <div class="flex-row" style="gap: 6px; flex-wrap: wrap;">
              <span class="muted" style="font-size: 12px;">权限：</span>
              <NTag v-for="cap in selectedSub.caps" :key="cap" size="tiny" :bordered="false">
                {{ AGENT_CAP_LABELS[cap] || cap }}
              </NTag>
              <span v-if="selectedSub.caps.length === 0" class="muted" style="font-size: 12px;">仅基础制卡</span>
            </div>
          </div>
        </NCard>

        <!-- 下方卡密与销量卡片（复用管理端同款 AgentCardsPanel） -->
        <NCard bordered class="table-card-fill">
          <div class="agent-subcard-bar">
            <div class="flex-row" style="gap: 8px;">
              <span style="font-size: 14px; font-weight: 600;">卡密与销量</span>
              <NTag size="small" :bordered="false" type="info" class="mono">
                {{ selectedSub ? selectedSub.card_count : myCardCount }} 张
              </NTag>
            </div>
            <div class="toolbar-group" style="gap: 6px; flex-shrink: 0;">
              <NButton size="tiny" secondary @click="cardsPanelRef?.exportCards('csv')">
                <template #icon><NIcon :size="12"><Download /></NIcon></template>
                导出 CSV
              </NButton>
              <NButton size="tiny" secondary @click="cardsPanelRef?.exportCards('txt')">
                <template #icon><NIcon :size="12"><Download /></NIcon></template>
                导出 TXT
              </NButton>
            </div>
          </div>

          <AgentCardsPanel
            ref="cardsPanelRef"
            portal="agent"
            :agent-id="selectedSub ? selectedSub.id : store.agent?.id"
            :agent-name="selectedSub ? selectedSub.username : store.agent?.username"
            :has-sub="selectedSub ? selectedSub.sub_agent_count > 0 : subAgents.length > 0"
            :card-types="myCardTypes"
            @select-agent="selectNode"
            @cards-changed="loadAll(selectedSub?.id)"
          />
        </NCard>
      </div>
    </div>

    <!-- 无下级权限（如三级代理）：直接展示全宽卡密与销量工作台 -->
    <NCard v-else bordered class="table-card-fill">
      <AgentCardsPanel
        ref="cardsPanelRef"
        portal="agent"
        :agent-id="store.agent?.id"
        :agent-name="store.agent?.username"
        :has-sub="false"
        :card-types="myCardTypes"
      />
    </NCard>

    <!-- 开设 / 编辑直属下级代理 Modal -->
    <NModal
      v-model:show="modalOpen"
      preset="card"
      :title="editingSub ? `编辑下级代理 · ${form.username}` : '开设下级代理'"
      style="width: 680px;"
    >
      <NForm label-placement="top">
        <div style="display: grid; grid-template-columns: 1fr 1fr; gap: 0 14px;">
          <NFormItem label="用户名">
            <NInput v-model:value="form.username" :disabled="!!editingSub" class="mono" />
          </NFormItem>
          <NFormItem :label="editingSub ? '重置密码（留空不改）' : '登录密码（至少 6 位）'">
            <NInput v-model:value="form.password" type="password" show-password-on="click" />
          </NFormItem>
          <NFormItem label="昵称">
            <NInput v-model:value="form.nickname" />
          </NFormItem>
          <NFormItem v-if="!editingSub" label="初始划转余额（元，从您的余额扣除）">
            <NInputNumber v-model:value="form.balance_yuan" :min="0" :precision="2" style="width: 100%;" />
          </NFormItem>
          <NFormItem v-else label="账号状态">
            <NSelect v-model:value="form.status" :options="[{ label: '正常', value: 'enabled' }, { label: '冻结', value: 'frozen' }]" />
          </NFormItem>
        </div>

        <div style="font-size: 13px; font-weight: 500; margin-bottom: 8px;">分配卡种与下级拿货价（不得低于您的底价）</div>
        <div class="soft-panel" style="max-height: 220px; overflow-y: auto; padding: 8px 12px;">
          <div
            v-for="ct in myCardTypes"
            :key="ct.card_type_id"
            class="flex-between"
            style="padding: 6px 0; border-bottom: 1px solid var(--yq-divider);"
          >
            <NCheckbox v-model:checked="form.permMap[ct.card_type_id]!.enabled">
              <NTag v-if="showAppTagInModal" size="small" :bordered="false" class="mono" style="margin-right: 6px;">{{ ct.app_name }}</NTag>
              <span>{{ ct.name }}</span>
              <span class="mono muted" style="margin-left: 6px; font-size: 11.5px;">(底价 {{ fmtYuan(ct.effective_price) }})</span>
            </NCheckbox>
            <NInputNumber
              v-if="form.permMap[ct.card_type_id]?.enabled"
              v-model:value="form.permMap[ct.card_type_id]!.price_yuan"
              size="small"
              :min="form.permMap[ct.card_type_id]!.min_yuan"
              :precision="2"
              style="width: 116px;"
            />
          </div>
          <NEmpty v-if="myCardTypes.length === 0" size="small" description="暂无可分配卡种" />
        </div>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="modalOpen = false">取消</NButton>
          <NButton type="primary" :loading="saving" @click="saveSub">{{ editingSub ? '保存修改' : '创建下级' }}</NButton>
        </div>
      </template>
    </NModal>

    <!-- 1:1 余额划转 Modal -->
    <NModal v-model:show="transferOpen" preset="card" :title="`划转余额给 ${transferTarget?.username}`" style="width: 420px;">
      <NForm label-placement="top">
        <NFormItem label="划转金额（元，1:1 从您的余额划扣）" :show-feedback="false">
          <NInputNumber v-model:value="transferYuan" :min="0.01" :precision="2" style="width: 100%;" />
        </NFormItem>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="transferTarget = null">取消</NButton>
          <NButton type="primary" @click="doTransfer">确认划转</NButton>
        </div>
      </template>
    </NModal>
  </div>
</template>

<style scoped>
.agent-org-grid {
  display: grid;
  grid-template-columns: 280px minmax(0, 1fr);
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
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  flex-wrap: wrap;
}

.agent-profile-summary {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  flex-wrap: wrap;
  margin-top: 10px;
  padding: 8px 12px;
  background-color: var(--yq-surface-soft);
  border: 1px solid var(--yq-divider);
  border-radius: 6px;
}

.agent-summary-metrics {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 10px 14px;
}

.agent-summary-item {
  display: inline-flex;
  align-items: baseline;
  gap: 6px;
}

.agent-summary-label {
  font-size: 12px;
  color: var(--yq-ink-3);
}

.agent-summary-val {
  font-size: 14.5px;
  font-weight: 600;
  color: var(--yq-ink);
  line-height: 1.3;
}

.agent-summary-sep {
  width: 1px;
  height: 12px;
  background-color: var(--yq-border);
}

.agent-meta-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  flex-wrap: wrap;
  margin-top: 8px;
}

.agent-subcard-bar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 10px 16px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}
</style>

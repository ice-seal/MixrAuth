<script setup lang="ts">
import { computed, h, onMounted, reactive, ref } from 'vue';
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
} from 'naive-ui';
import { Plus } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { AGENT_CAP_LABELS, fmtTime, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';

const store = useAppStore();
const tab = ref<'agents' | 'ledger' | 'notices'>('agents');

const agents = ref<any[]>([]);
const agentTotal = ref(0);
const agentPage = ref(1);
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

async function loadAgents() {
  const r = await adminApi.get<{ total: number; items: any[] }>(`/agents?page=${agentPage.value}&pageSize=20`);
  agents.value = r.items;
  agentTotal.value = r.total;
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

function openCreate() {
  editingId.value = null;
  const pm: Record<number, { enabled: boolean; price_yuan: number }> = {};
  for (const ct of allCardTypes.value) pm[ct.id] = { enabled: false, price_yuan: ct.price / 100 };
  Object.assign(agForm, {
    username: '',
    password: '',
    nickname: '',
    balance_yuan: 0,
    max_sub_agents: 3,
    status: 'enabled',
    note: '',
    caps: ['unbind', 'sub_agent'],
    permMap: pm,
  });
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
  const perms = Object.entries(agForm.permMap)
    .filter(([, v]) => v.enabled)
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

const agentColumns = computed<DataTableColumns<any>>(() => [
  {
    title: '代理账号',
    key: 'username',
    width: 210,
    render: (ag) =>
      h('div', null, [
        h('div', { style: 'font-weight:500;' }, [
          ag.username,
          ag.nickname ? h('span', { class: 'muted', style: 'margin-left:6px;font-weight:400;font-size:12px;' }, `(${ag.nickname})`) : null,
        ]),
        h('div', { class: 'muted', style: 'font-size:11.5px;' }, ag.note || fmtTime(ag.created_at)),
      ]),
  },
  {
    title: '层级',
    key: 'level',
    width: 72,
    render: (ag) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, `L${ag.level}`),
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
    width: 92,
    render: (ag) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, `${ag.perms.length} 种`),
  },
  {
    title: '累计制卡',
    key: 'card_count',
    width: 92,
    render: (ag) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, `${ag.card_count} 张`),
  },
  {
    title: '状态',
    key: 'status',
    width: 82,
    render: (ag) => h(NTag, { size: 'small', bordered: false, type: ag.status === 'enabled' ? 'success' : 'error' }, () => (ag.status === 'enabled' ? '正常' : '冻结')),
  },
  {
    title: '操作',
    key: 'actions',
    width: 150,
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
            <NButton type="primary" :disabled="!store.canWrite" @click="openCreate">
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
      <NDataTable :columns="agentColumns" :data="agents" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="960" flex-height remote />
      <div class="table-card-footer">
        <span class="muted" style="font-size: 12.5px;">共 {{ agentTotal }} 位代理商</span>
        <NPagination :page="agentPage" :page-size="20" :item-count="agentTotal" size="small" @update:page="(p: number) => { agentPage = p; loadAgents(); }" />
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
    <NModal v-model:show="modalOpen" preset="card" :title="editingId ? `编辑代理 · ${agForm.username}` : '新增一级代理'" style="width: 680px;">
      <NForm label-placement="top">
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
              <NCheckbox v-for="(label, key) in AGENT_CAP_LABELS" :key="key" :value="key" :label="label" />
            </div>
          </NCheckboxGroup>
        </div>

        <div>
          <div style="font-size: 13px; font-weight: 500; margin-bottom: 8px;">授权卡种与拿货价（元）</div>
          <div class="soft-panel" style="max-height: 200px; overflow-y: auto; padding: 8px 12px;">
            <div
              v-for="ct in allCardTypes"
              :key="ct.id"
              class="flex-between"
              style="padding: 6px 0; border-bottom: 1px solid var(--yq-divider);"
            >
              <NCheckbox v-model:checked="agForm.permMap[ct.id]!.enabled">
                <NTag size="small" :bordered="false" class="mono" style="margin-right: 6px;">{{ ct.app_id }}</NTag>
                <span>{{ ct.name }}</span>
              </NCheckbox>
              <NInputNumber
                v-if="agForm.permMap[ct.id]?.enabled"
                v-model:value="agForm.permMap[ct.id]!.price_yuan"
                size="small"
                :min="0"
                :precision="2"
                style="width: 116px;"
              />
            </div>
            <NEmpty v-if="allCardTypes.length === 0" size="small" description="暂无允许代理制卡的卡种" />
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

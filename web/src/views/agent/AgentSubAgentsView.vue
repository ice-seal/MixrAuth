<script setup lang="ts">
import { computed, h, onMounted, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import {
  NCard,
  NButton,
  NIcon,
  NDataTable,
  NTag,
  NModal,
  NForm,
  NFormItem,
  NInput,
  NInputNumber,
  NSelect,
  NCheckbox,
  NEmpty,
  type DataTableColumns,
} from 'naive-ui';
import { Plus } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { fmtTime, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';

const router = useRouter();
const store = useAppStore();
const subs = ref<any[]>([]);
const myCardTypes = ref<any[]>([]);

const modalOpen = ref(false);
const editingSub = ref<any | null>(null);
const saving = ref(false);
const form = reactive({
  username: '',
  password: '',
  nickname: '',
  status: 'enabled' as 'enabled' | 'frozen',
  balance_yuan: 0,
  permMap: {} as Record<number, { enabled: boolean; price_yuan: number; min_yuan: number }>,
});

const transferTarget = ref<any | null>(null);
const transferOpen = computed({
  get: () => Boolean(transferTarget.value),
  set: (v: boolean) => {
    if (!v) transferTarget.value = null;
  },
});
const transferYuan = ref(50);

async function load() {
  const [s, cts] = await Promise.all([
    agentApi.get<{ items: any[] }>('/sub-agents?pageSize=200'),
    agentApi.get<any[]>('/card-types'),
  ]);
  subs.value = s.items;
  myCardTypes.value = cts;
}
onMounted(load);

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

function openEdit(s: any) {
  editingSub.value = s;
  const existing = new Map<number, number>((s.perms ?? []).map((p: any) => [p.card_type_id, p.effective_price]));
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
    if (editingSub.value) {
      await agentApi.put(`/sub-agents/${editingSub.value.id}`, {
        nickname: form.nickname,
        ...(form.password ? { password: form.password } : {}),
        status: form.status,
        perms,
      });
      notify.success('下级代理已更新');
    } else {
      await agentApi.post('/sub-agents', {
        username: form.username.trim(),
        password: form.password,
        nickname: form.nickname,
        balance: Math.max(0, Math.round(form.balance_yuan * 100)),
        perms,
      });
      notify.success('下级代理创建成功');
    }
    modalOpen.value = false;
    await Promise.all([load(), store.loadAgentSession()]);
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

async function doTransfer() {
  if (!transferTarget.value) return;
  try {
    const res = await agentApi.post<{ balance: number }>(`/sub-agents/${transferTarget.value.id}/transfer`, {
      amount: Math.round(transferYuan.value * 100),
    });
    if (store.agent) store.agent.balance = res.balance;
    notify.success('余额划转成功');
    transferTarget.value = null;
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

const columns = computed<DataTableColumns<any>>(() => [
  {
    title: '代理账号',
    key: 'username',
    width: 220,
    ellipsis: { tooltip: true },
    render: (s) => {
      const showNick = Boolean(s.nickname && s.nickname !== s.username);
      return h('div', { style: 'line-height: 1.4;' }, [
        h('div', { style: 'font-weight: 500;' }, [
          s.username,
          showNick ? h('span', { class: 'muted', style: 'margin-left: 6px; font-weight: 400; font-size: 12px;' }, `(${s.nickname})`) : null,
        ]),
        h('div', { class: 'muted mono', style: 'font-size: 11px;' }, fmtTime(s.created_at)),
      ]);
    },
  },
  {
    title: '层级',
    key: 'level',
    width: 82,
    render: (s) => h(NTag, { size: 'small', bordered: false, type: 'info', class: 'mono' }, () => `L${s.level}`),
  },
  {
    title: '上级代理',
    key: 'parent_username',
    width: 118,
    ellipsis: { tooltip: true },
    render: (s) =>
      h('span', { class: s.parent_id === store.agent?.id ? 'muted' : 'text-secondary', style: 'font-size: 12.5px;' }, s.parent_id === store.agent?.id ? '本人直属' : s.parent_username || '—'),
  },
  {
    title: '当前余额',
    key: 'balance',
    width: 124,
    render: (s) => h('span', { class: 'mono text-success', style: 'font-weight: 600;' }, fmtYuan(s.balance)),
  },
  {
    title: '累计制卡',
    key: 'card_count',
    width: 100,
    render: (s) => h('span', { class: 'mono text-secondary' }, `${s.card_count} 张`),
  },
  {
    title: '状态',
    key: 'status',
    width: 84,
    render: (s) => h(NTag, { size: 'small', bordered: false, type: s.status === 'enabled' ? 'success' : 'error' }, () => (s.status === 'enabled' ? '正常' : '冻结')),
  },
  {
    title: '操作',
    key: 'actions',
    width: 190,
    fixed: 'right',
    render: (s) => {
      const isDirect = s.parent_id === store.agent?.id;
      return h('div', { style: 'display: inline-flex; gap: 10px; white-space: nowrap;' }, [
        h(
          NButton,
          {
            text: true,
            size: 'small',
            type: 'primary',
            onClick: () => router.push({ path: '/agent/cards', query: { owner_agent_id: String(s.id) } }),
          },
          () => '查卡/销量',
        ),
        ...(isDirect
          ? [
              h(
                NButton,
                {
                  text: true,
                  size: 'small',
                  type: 'primary',
                  onClick: () => {
                    transferTarget.value = s;
                    transferYuan.value = 50;
                  },
                },
                () => '划转余额',
              ),
              h(
                NButton,
                {
                  text: true,
                  size: 'small',
                  onClick: () => openEdit(s),
                },
                () => '编辑',
              ),
            ]
          : []),
      ]);
    },
  },
]);
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">下级代理</h1>
        <p class="page-head-sub">下级拿货价自动防倒挂（不得低于您的拿货价），支持 1:1 划转与按代理查卡销量</p>
      </div>
      <NButton type="primary" @click="openCreate">
        <template #icon><NIcon :size="15"><Plus /></NIcon></template>
        开设下级代理
      </NButton>
    </div>

    <NCard bordered class="table-card-fill">
      <NDataTable :columns="columns" :data="subs" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="920" flex-height />
    </NCard>

    <NModal v-model:show="modalOpen" preset="card" :title="editingSub ? `编辑下级代理 · ${form.username}` : '开设下级代理'" style="width: 680px;">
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
              <span>[{{ ct.app_name }}] {{ ct.name }}</span>
              <span class="mono muted" style="margin-left: 6px; font-size: 12px;">(底价 {{ fmtYuan(ct.effective_price) }})</span>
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

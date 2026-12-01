<script setup lang="ts">
import type { DataTableColumns, FormInst, FormRules } from 'naive-ui'
import { NButton, NTag, NPopconfirm } from 'naive-ui'
import { Plus, Search, RotateCcw } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtDuration, fmtTime, fmtYuan } from '@/lib/format';
import { useAppStore, useAuthStore } from '@/store';
import { notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

const store = useAppStore();
const authStore = useAuthStore();
const canWriteCardTypes = computed(() => authStore.hasPerm('card_types:write'));
const list = ref<any[]>([]);
const loading = ref(false);
const modalOpen = ref(false);
const saving = ref(false);
const editingId = ref<number | null>(null);
const formRef = ref<FormInst | null>(null);

const form = reactive({
  name: '',
  is_permanent: false,
  duration_hours: 720,
  points: 0,
  price_yuan: 10,
  max_devices: 1,
  prefix: '',
  free_unbinds: 0,
  free_unbind_period_days: 30,
  hwid_use_limit: 0,
  hwid_use_period_days: 30,
  agent_allowed: true,
  enabled: true,
  sort: 10,
});
const formRules = computed<FormRules>(() => ({
  name: [{ required: true, message: '请输入卡种名称', trigger: ['blur', 'input'] }],
  duration_hours: form.is_permanent
    ? []
    : [{ required: true, type: 'number', min: 0.1, message: '请输入大于 0 的有效时长', trigger: ['blur', 'change'] }],
}));

async function load() {
  if (!store.activeAppId) {
    list.value = [];
    return;
  }
  loading.value = true;
  try {
    list.value = await consoleApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/card-types`);
  } catch (e: any) {
    notify.error(e.message || '加载卡种失败');
  } finally {
    loading.value = false;
  }
}

watch(() => store.activeAppId, load);
onMounted(load);

function openCreate() {
  editingId.value = null;
  Object.assign(form, {
    name: '',
    is_permanent: false,
    duration_hours: 720,
    points: 0,
    price_yuan: 10,
    max_devices: 1,
    prefix: '',
    free_unbinds: 0,
    free_unbind_period_days: 30,
    hwid_use_limit: 0,
    hwid_use_period_days: 30,
    agent_allowed: true,
    enabled: true,
    sort: 10,
  });
  modalOpen.value = true;
  nextTick(() => formRef.value?.restoreValidation());
}

function openEdit(ct: any) {
  editingId.value = ct.id;
  Object.assign(form, {
    name: ct.name,
    is_permanent: ct.duration_seconds === null,
    duration_hours: ct.duration_seconds ? Math.round((ct.duration_seconds / 3600) * 100) / 100 : 720,
    points: ct.points,
    price_yuan: ct.price / 100,
    max_devices: ct.max_devices,
    prefix: ct.prefix,
    free_unbinds: ct.free_unbinds,
    free_unbind_period_days: ct.free_unbind_period_days,
    hwid_use_limit: ct.hwid_use_limit ?? 0,
    hwid_use_period_days: ct.hwid_use_period_days ?? 0,
    agent_allowed: Boolean(ct.agent_allowed),
    enabled: Boolean(ct.enabled),
    sort: ct.sort,
  });
  modalOpen.value = true;
  nextTick(() => formRef.value?.restoreValidation());
}

async function save() {
  if (!editingId.value && !store.activeAppId) return notify.error('请先选择应用');
  try {
    await formRef.value?.validate();
  } catch {
    return;
  }
  saving.value = true;
  const payload = {
    name: form.name.trim(),
    duration_seconds: form.is_permanent ? null : Math.max(60, Math.round((form.duration_hours ?? 1) * 3600)),
    points: Math.max(0, Math.floor(form.points ?? 0)),
    price: Math.max(0, Math.round((form.price_yuan ?? 0) * 100)),
    max_devices: Math.max(1, Math.floor(form.max_devices ?? 1)),
    prefix: form.prefix.trim().toUpperCase(),
    free_unbinds: Math.max(0, Math.floor(form.free_unbinds ?? 0)),
    free_unbind_period_days: Math.max(0, Math.floor(form.free_unbind_period_days ?? 0)),
    hwid_use_limit: Math.max(0, Math.floor(form.hwid_use_limit ?? 0)),
    hwid_use_period_days: Math.max(0, Math.floor(form.hwid_use_period_days ?? 0)),
    agent_allowed: form.agent_allowed,
    enabled: form.enabled,
    sort: Math.floor(form.sort ?? 0),
  };
  try {
    if (editingId.value) {
      await consoleApi.put(`/card-types/${editingId.value}`, payload);
      notify.success('卡种已更新');
    } else {
      await consoleApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/card-types`, payload);
      notify.success('卡种已创建');
    }
    modalOpen.value = false;
    await load();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

async function remove(ct: any) {
  try {
    await consoleApi.del(`/card-types/${ct.id}`);
    notify.success('卡种已删除');
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 单机限用记录与重置抽屉
interface HwidUseItem {
  hwid: string;
  period_used: number;
  total_used: number;
  last_card_key: string;
  last_used_at: number;
  reached_limit: boolean;
  next_available_at: number | null;
}

const usesOpen = ref(false);
const usesCt = ref<any | null>(null);
const usesLoading = ref(false);
const usesList = ref<HwidUseItem[]>([]);
const usesTotal = ref(0);
const usesPage = ref(1);
const usesQuery = ref('');
const resettingHwid = ref<string | null>(null);

async function loadHwidUses() {
  if (!usesCt.value) return;
  usesLoading.value = true;
  try {
    const qs = new URLSearchParams({
      page: String(usesPage.value),
      pageSize: '20',
    });
    if (usesQuery.value.trim()) qs.set('q', usesQuery.value.trim());
    const res = await consoleApi.get<{
      card_type: any;
      total: number;
      items: HwidUseItem[];
    }>(`/card-types/${usesCt.value.id}/hwid-uses?${qs}`);
    usesCt.value = { ...usesCt.value, ...res.card_type };
    usesTotal.value = res.total;
    usesList.value = res.items;
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    usesLoading.value = false;
  }
}

function openHwidUses(ct: any) {
  usesCt.value = ct;
  usesPage.value = 1;
  usesQuery.value = '';
  usesOpen.value = true;
  loadHwidUses();
}

async function resetHwidUse(hwid?: string) {
  if (!usesCt.value) return;
  resettingHwid.value = hwid ?? '__ALL__';
  try {
    const res = await consoleApi.post<{ deleted: number }>(
      `/card-types/${usesCt.value.id}/hwid-uses/reset`,
      hwid ? { hwid } : {},
    );
    notify.success(
      hwid
        ? `已重置设备 ${hwid} 的限用记录（清除 ${res.deleted} 条）`
        : `已清空该卡种全部机器限用记录（清除 ${res.deleted} 条）`,
    );
    await loadHwidUses();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    resettingHwid.value = null;
  }
}

const usesRuleText = computed(() => {
  const ct = usesCt.value;
  if (!ct || !ct.hwid_use_limit) return '未限用（仍记录历史）';
  return ct.hwid_use_period_days > 0
    ? `每 ${ct.hwid_use_period_days} 天限 ${ct.hwid_use_limit} 次`
    : `终身限 ${ct.hwid_use_limit} 次`;
});

const usesColumns = computed<DataTableColumns<HwidUseItem>>(() => {
  const ct = usesCt.value;
  const limit = Number(ct?.hwid_use_limit ?? 0);
  const periodDays = Number(ct?.hwid_use_period_days ?? 0);
  return [
    {
      title: '机器码 (HWID)',
      key: 'hwid',
      width: 200,
      ellipsis: { tooltip: true },
      render: (row) =>
        h('div', { class: 'flex-row', style: 'gap: 4px; min-width: 0;' }, [
          h('span', { class: 'mono', style: 'font-size: 12.5px; overflow: hidden; text-overflow: ellipsis;' }, row.hwid),
          h(CopyBtn, { text: row.hwid, label: '已复制机器码' }),
        ]),
    },
    {
      title: '周期已用',
      key: 'period_used',
      width: 138,
      render: (row) => {
        if (limit > 0) {
          return h(
            NTag,
            { size: 'small', bordered: false, type: row.reached_limit ? 'error' : 'default', class: 'mono' },
            () => (row.reached_limit ? `${row.period_used} / ${limit} 已上限` : `${row.period_used} / ${limit} 次`),
          );
        }
        return h('span', { class: 'mono text-secondary', style: 'font-size: 12.5px;' }, `累计 ${row.total_used} 次`);
      },
    },
    {
      title: '最近卡密',
      key: 'last_card_key',
      width: 170,
      ellipsis: { tooltip: true },
      render: (row) => h('span', { class: 'mono text-secondary', style: 'font-size: 12px;' }, row.last_card_key || '—'),
    },
    {
      title: '最近使用',
      key: 'last_used_at',
      width: 146,
      render: (row) => h('span', { class: 'mono text-secondary', style: 'font-size: 12px;' }, fmtTime(row.last_used_at)),
    },
    {
      title: '周期解锁',
      key: 'next_available_at',
      width: 146,
      render: (row) => {
        if (!row.reached_limit) return h('span', { class: 'mono muted', style: 'font-size: 12px;' }, '—');
        if (row.next_available_at) {
          return h('span', { class: 'mono text-secondary', style: 'font-size: 12px;' }, fmtTime(row.next_available_at));
        }
        return h('span', { class: 'muted', style: 'font-size: 12px;' }, periodDays === 0 ? '终身累计' : '—');
      },
    },
    {
      title: '操作',
      key: 'actions',
      width: 88,
      align: 'right',
      fixed: 'right',
      render: (row) =>
        canWriteCardTypes.value
          ? h(
              NPopconfirm,
              { onPositiveClick: () => resetHwidUse(row.hwid) },
              {
                trigger: () =>
                  h(
                    NButton,
                    {
                      text: true,
                      size: 'small',
                      type: 'warning',
                      loading: resettingHwid.value === row.hwid,
                    },
                    () => '重置限用',
                  ),
                default: () => `确认清空设备「${row.hwid}」在「${ct?.name ?? ''}」下的限用记录？`,
              },
            )
          : h('span', { class: 'muted' }, '只读'),
    },
  ];
});

const columns = computed<DataTableColumns<any>>(() => [
  {
    title: '卡种名称',
    key: 'name',
    minWidth: 160,
    ellipsis: { tooltip: true },
    render: (ct) => h('span', { style: 'font-weight:500;' }, ct.name),
  },
  {
    title: '有效时长',
    key: 'duration_seconds',
    minWidth: 92,
    render: (ct) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, fmtDuration(ct.duration_seconds)),
  },
  {
    title: '附带点数',
    key: 'points',
    minWidth: 90,
    render: (ct) =>
      ct.points > 0
        ? h('span', { class: 'mono text-primary', style: 'font-size:12.5px;' }, `${ct.points} 点`)
        : h('span', { class: 'mono muted' }, '—'),
  },
  {
    title: '代理基准价',
    key: 'price',
    minWidth: 104,
    render: (ct) => h('span', { class: 'mono', style: 'font-size:13px;' }, fmtYuan(ct.price)),
  },
  {
    title: '设备上限',
    key: 'max_devices',
    minWidth: 90,
    render: (ct) => h('span', { class: 'mono text-secondary' }, `${ct.max_devices} 台`),
  },
  {
    title: '免费解绑',
    key: 'free_unbind_group',
    align: 'center',
    children: [
      {
        title: '次数',
        key: 'free_unbinds',
        width: 68,
        render: (ct) =>
          ct.free_unbinds > 0
            ? h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, `${ct.free_unbinds} 次`)
            : h('span', { class: 'mono muted' }, '—'),
      },
      {
        title: '周期',
        key: 'free_unbind_period_days',
        width: 68,
        render: (ct) =>
          ct.free_unbinds > 0
            ? h(
                'span',
                { class: 'mono text-secondary', style: 'font-size:12.5px;' },
                ct.free_unbind_period_days > 0 ? `${ct.free_unbind_period_days} 天` : '总计',
              )
            : h('span', { class: 'mono muted' }, '—'),
      },
    ],
  },
  {
    title: '单机限用',
    key: 'hwid_use_group',
    align: 'center',
    children: [
      {
        title: '次数',
        key: 'hwid_use_limit',
        width: 68,
        render: (ct) =>
          ct.hwid_use_limit > 0
            ? h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, `${ct.hwid_use_limit} 次`)
            : h('span', { class: 'mono muted', style: 'font-size:12.5px;' }, '不限'),
      },
      {
        title: '周期',
        key: 'hwid_use_period_days',
        width: 68,
        render: (ct) =>
          ct.hwid_use_limit > 0
            ? h(
                'span',
                { class: 'mono text-secondary', style: 'font-size:12.5px;' },
                ct.hwid_use_period_days > 0 ? `${ct.hwid_use_period_days} 天` : '终身',
              )
            : h('span', { class: 'mono muted' }, '—'),
      },
    ],
  },
  {
    title: '前缀',
    key: 'prefix',
    width: 78,
    render: (ct) => h('span', { class: 'mono muted' }, ct.prefix || '—'),
  },
  {
    title: '状态',
    key: 'enabled',
    width: 78,
    render: (ct) =>
      h(NTag, { size: 'small', bordered: false, type: ct.enabled ? 'success' : 'default' }, () => (ct.enabled ? '启用' : '停用')),
  },
  {
    title: '代理制卡',
    key: 'agent_allowed',
    width: 88,
    render: (ct) =>
      h(NTag, { size: 'small', bordered: false, type: ct.agent_allowed ? 'info' : 'default' }, () =>
        ct.agent_allowed ? '允许' : '禁止',
      ),
  },
  {
    title: '操作',
    key: 'actions',
    width: 158,
    align: 'right',
    fixed: 'right',
    render: (ct) =>
      h('div', { style: 'display:inline-flex;align-items:center;gap:10px;white-space:nowrap;' }, [
        h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => openHwidUses(ct) }, () => '限用记录'),
        ...(canWriteCardTypes.value
          ? [
              h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => openEdit(ct) }, () => '编辑'),
              h(
                NPopconfirm,
                { onPositiveClick: () => remove(ct) },
                {
                  trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '删除'),
                  default: () => `确认删除卡种「${ct.name}」？（不影响历史卡密）`,
                },
              ),
            ]
          : []),
      ]),
  },
]);
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">卡种规则</h1>
        <p class="page-head-sub">定义卡密时长、点卡点数、设备上限、周期免费解绑、单机周期限用与代理拿货基准价</p>
      </div>
      <n-tooltip :disabled="canWriteCardTypes">
        <template #trigger>
          <n-button type="primary" :disabled="!canWriteCardTypes" @click="openCreate">
            <template #icon><n-icon :size="15"><Plus /></n-icon></template>
            新建卡种
          </n-button>
        </template>
        当前角色无卡种写权限
      </n-tooltip>
    </div>

    <n-card bordered class="table-card-fill">
      <n-data-table
        class="card-types-table"
        :columns="columns"
        :data="list"
        :loading="loading"
        :row-key="(r: any) => r.id"
        :bordered="false"
        :single-line="false"
        :scroll-x="1200"
        flex-height
      />
    </n-card>

    <n-modal v-model:show="modalOpen" preset="card" :title="editingId ? '编辑卡种' : '新建卡种'" style="width: 540px;">
      <n-form ref="formRef" :model="form" :rules="formRules" label-placement="top">
        <n-form-item label="卡种名称" path="name">
          <n-input v-model:value="form.name" placeholder="如：月卡 / 100点卡" />
        </n-form-item>

        <div class="soft-panel flex-between" style="margin-bottom: 16px;">
          <div>
            <div style="font-size: 13px; font-weight: 500;">永久卡 / 纯点卡</div>
            <div class="muted" style="font-size: 12px;">不按时长到期，适合永久授权或纯按次点卡</div>
          </div>
          <n-switch v-model:value="form.is_permanent" />
        </div>

        <div class="form-grid-2">
          <n-form-item :label="form.is_permanent ? '有效时长（永久卡不计时）' : '有效时长（小时，720=30天）'" path="duration_hours">
            <n-input v-if="form.is_permanent" value="永久有效" disabled />
            <n-input-number v-else v-model:value="form.duration_hours" :min="0.1" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="附带点数（0 表示非点卡）">
            <n-input-number v-model:value="form.points" :min="0" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="代理拿货基准价（元）">
            <n-input-number v-model:value="form.price_yuan" :min="0" :precision="2" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="最大同时绑定设备数">
            <n-input-number v-model:value="form.max_devices" :min="1" :max="100" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="周期免费解绑次数">
            <n-input-number v-model:value="form.free_unbinds" :min="0" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="免费解绑周期（天）">
            <n-input-number v-model:value="form.free_unbind_period_days" :min="0" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="单机周期限用次数（0 不限）">
            <n-input-number v-model:value="form.hwid_use_limit" :min="0" :max="10000" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="限用周期（天，0 为终身累计）">
            <n-input-number
              v-model:value="form.hwid_use_period_days"
              :min="0"
              :max="3650"
              :disabled="form.hwid_use_limit <= 0"
              style="width: 100%;"
            />
          </n-form-item>
          <n-form-item label="卡密前缀（可选）">
            <n-input v-model:value="form.prefix" placeholder="如 VIP" class="mono" />
          </n-form-item>
          <n-form-item label="排序值（小靠前）">
            <n-input-number v-model:value="form.sort" style="width: 100%;" />
          </n-form-item>
        </div>

        <div class="flex-row" style="gap: 24px;">
          <div class="flex-row">
            <n-switch v-model:value="form.enabled" size="small" />
            <span style="font-size: 13px;">启用此卡种</span>
          </div>
          <div class="flex-row">
            <n-switch v-model:value="form.agent_allowed" size="small" />
            <span style="font-size: 13px;">允许代理商制卡</span>
          </div>
        </div>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="modalOpen = false">取消</n-button>
          <n-button type="primary" :loading="saving" @click="save">保存规则</n-button>
        </div>
      </template>
    </n-modal>

    <n-drawer v-model:show="usesOpen" :width="920" style="max-width: 96vw;">
      <n-drawer-content v-if="usesCt" closable body-content-style="display:flex;flex-direction:column;gap:12px;height:100%;">
        <template #header>
          <div class="flex-row" style="gap: 8px; flex-wrap: wrap;">
            <span>单机限用记录 · {{ usesCt.name }}</span>
            <n-tag size="small" :bordered="false" :type="usesCt.hwid_use_limit > 0 ? 'warning' : 'default'">
              {{ usesRuleText }}
            </n-tag>
          </div>
        </template>

        <div class="flex-between" style="gap: 10px; flex-wrap: wrap;">
          <div class="toolbar-group" style="flex: 1; min-width: 240px;">
            <n-input
              v-model:value="usesQuery"
              size="small"
              placeholder="搜索机器码 HWID 或卡密"
              clearable
              style="width: 260px;"
              @keyup.enter="() => { usesPage = 1; loadHwidUses(); }"
              @clear="() => { usesPage = 1; loadHwidUses(); }"
            >
              <template #prefix><n-icon :size="13" class="muted"><Search /></n-icon></template>
            </n-input>
            <n-button size="small" secondary @click="() => { usesPage = 1; loadHwidUses(); }">查询</n-button>
          </div>
          <n-popconfirm v-if="canWriteCardTypes && usesTotal > 0" @positive-click="() => resetHwidUse()">
            <template #trigger>
              <n-button type="warning" secondary size="small" :loading="resettingHwid === '__ALL__'">
                <template #icon><n-icon :size="13"><RotateCcw /></n-icon></template>
                重置全部机器
              </n-button>
            </template>
            确认清空「{{ usesCt.name }}」下全部 {{ usesTotal }} 台机器的限用记录？（不影响已激活卡密）
          </n-popconfirm>
        </div>

        <div style="flex: 1; min-height: 0;">
          <n-data-table
            :columns="usesColumns"
            :data="usesList"
            :loading="usesLoading"
            :row-key="(r: HwidUseItem) => r.hwid"
            :bordered="false"
            :scroll-x="860"
            flex-height
            style="height: 100%;"
          />
        </div>

        <div v-if="usesTotal > 0" class="flex-between">
          <span class="muted" style="font-size: 12px;">共 {{ usesTotal }} 台机器记录 · 重置不会影响已激活卡密的正常使用</span>
          <n-pagination
            v-if="usesTotal > 20"
            v-model:page="usesPage"
            :page-count="Math.ceil(usesTotal / 20)"
            size="small"
            @update:page="loadHwidUses"
          />
        </div>
      </n-drawer-content>
    </n-drawer>
  </div>
</template>

<style scoped>
.card-types-table :deep(.n-data-table-th) {
  padding: 8px 10px;
  white-space: nowrap;
}
.card-types-table :deep(.n-data-table-td) {
  padding: 10px 10px;
}
</style>

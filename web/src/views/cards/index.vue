<script setup lang="ts">
import type { DataTableColumns, DataTableRowKey, FormInst, FormRules } from 'naive-ui'
import { NButton, NIcon, NTag, NDropdown } from 'naive-ui'
import { Plus, Upload, Download, Search, MoreHorizontal, Lock, Unlink, Trash2, ChevronDown, RotateCcw } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtDuration, fmtTime } from '@/lib/format';
import { CARD_STATUS_TAG } from '@/theme/yingqing';
import { useAppStore, useAuthStore } from '@/store';
import { confirmAction, notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

const store = useAppStore();
const authStore = useAuthStore();

const canGenerate = computed(() => authStore.hasPerm('cards:generate'));
const canFreeze = computed(() => authStore.hasPerm('cards:freeze'));
const canBan = computed(() => authStore.hasPerm('cards:ban'));
const canUnbind = computed(() => authStore.hasPerm('cards:unbind'));
const canDelete = computed(() => authStore.hasPerm('cards:delete'));
const canManageAdvanced = computed(() => authStore.hasPerm('cards:manage_advanced'));
const hasAnyBatchPerm = computed(
  () => canFreeze.value || canBan.value || canUnbind.value || canDelete.value || canManageAdvanced.value,
);

const items = ref<any[]>([]);
const loading = ref(false);
const total = ref(0);
const page = ref(1);
const pageSize = ref(20);
const filterStatus = ref('');
const filterCardType = ref('');
const search = ref('');
const selected = ref<DataTableRowKey[]>([]);
const cardTypes = ref<any[]>([]);

const selectedIds = computed(() => selected.value.map((k) => Number(k)));

function toggleMobileSelect(id: number, checked: boolean) {
  const next = new Set(selectedIds.value);
  if (checked) next.add(id);
  else next.delete(id);
  selected.value = Array.from(next);
}

async function loadCardTypes() {
  if (!store.activeAppId) {
    cardTypes.value = [];
    return;
  }
  try {
    cardTypes.value = await consoleApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/card-types`);
  } catch (e: any) {
    notify.error(e.message || '加载卡种失败');
  }
}

async function load() {
  loading.value = true;
  try {
    const qs = new URLSearchParams({
      page: String(page.value),
      pageSize: String(pageSize.value),
    });
    if (store.activeAppId) qs.set('app_id', store.activeAppId);
    if (filterStatus.value) qs.set('status', filterStatus.value);
    if (filterCardType.value) qs.set('card_type', filterCardType.value);
    if (search.value.trim()) qs.set('q', search.value.trim());
    const res = await consoleApi.get<{ total: number; items: any[] }>(`/cards?${qs}`);
    total.value = res.total;
    items.value = res.items;
    selected.value = [];
  } catch (e: any) {
    notify.error(e.message || '加载卡密列表失败');
  } finally {
    loading.value = false;
  }
}

watch(
  () => store.activeAppId,
  () => {
    page.value = 1;
    filterCardType.value = '';
    loadCardTypes();
    load();
  },
);
onMounted(() => {
  loadCardTypes();
  load();
});

const cardTypeOptions = computed(() =>
  cardTypes.value.map((ct) => ({
    label: `${ct.name}（${fmtDuration(ct.duration_seconds)}${ct.points > 0 ? ` · ${ct.points}点` : ''}）`,
    value: ct.id,
  })),
);

const cardTypeFilterOptions = computed(() => [
  { label: '全部卡类型', value: '' },
  ...cardTypes.value.map((ct) => ({ label: ct.name, value: ct.name })),
]);

const exportOptions = [
  { label: '导出 TXT 文本（每行一张）', key: 'txt' },
  { label: '导出 CSV 表格（含详情）', key: 'csv' },
];

const hasActiveFilters = computed(() => Boolean(filterStatus.value || filterCardType.value || search.value.trim()));

function resetFilters() {
  filterStatus.value = '';
  filterCardType.value = '';
  search.value = '';
  page.value = 1;
  load();
}

// 批量生成卡密
const genOpen = ref(false);
const genBusy = ref(false);
const genFormRef = ref<FormInst | null>(null);
const genForm = reactive({ card_type_id: 0 as number | null, count: 10, prefix: '', note: '' });
const genFormRules: FormRules = {
  card_type_id: [{ required: true, type: 'number', message: '请选择卡种', trigger: ['blur', 'change'] }],
  count: [{ required: true, type: 'number', min: 1, max: 500, message: '生成数量需在 1 ~ 500 之间', trigger: ['blur', 'change'] }],
};
const generatedKeys = ref<string[]>([]);

function openGenerate() {
  generatedKeys.value = [];
  genForm.card_type_id = cardTypes.value[0]?.id ?? null;
  genForm.count = 10;
  genForm.prefix = '';
  genForm.note = '';
  genOpen.value = true;
  nextTick(() => genFormRef.value?.restoreValidation());
}

async function doGenerate() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  try {
    await genFormRef.value?.validate();
  } catch {
    return;
  }
  const cnt = Math.floor(genForm.count || 0);
  genBusy.value = true;
  try {
    const res = await consoleApi.post<{ batch_id: string; cards: string[] }>('/cards/generate', {
      app_id: store.activeAppId,
      card_type_id: genForm.card_type_id || undefined,
      count: cnt,
      prefix: genForm.prefix.trim() || undefined,
      note: genForm.note.trim(),
    });
    generatedKeys.value = res.cards;
    notify.success(`成功生成 ${res.cards.length} 张卡密`);
    await load();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    genBusy.value = false;
  }
}

// 导入卡密
const impOpen = ref(false);
const impBusy = ref(false);
const impFormRef = ref<FormInst | null>(null);
const impForm = reactive({ card_type_id: 0 as number | null, text: '', note: '' });
const impFormRules: FormRules = {
  card_type_id: [{ required: true, type: 'number', message: '请选择归属卡种', trigger: ['blur', 'change'] }],
  text: [
    {
      required: true,
      validator: (_rule, val: string) =>
        val && val.split(/\r?\n/).some((s) => s.trim()) ? true : new Error('请输入至少一行卡密'),
      trigger: ['blur', 'input'],
    },
  ],
};

function openImport() {
  impForm.card_type_id = cardTypes.value[0]?.id ?? null;
  impForm.text = '';
  impForm.note = '';
  impOpen.value = true;
  nextTick(() => impFormRef.value?.restoreValidation());
}

async function doImport() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  try {
    await impFormRef.value?.validate();
  } catch {
    return;
  }
  const keys = impForm.text
    .split(/\r?\n/)
    .map((s) => s.trim())
    .filter(Boolean);
  impBusy.value = true;
  try {
    const res = await consoleApi.post<{ imported: number; skipped: number }>('/cards/import', {
      app_id: store.activeAppId,
      card_type_id: impForm.card_type_id || undefined,
      note: impForm.note.trim(),
      keys,
    });
    notify.success(`成功导入 ${res.imported} 张（跳过重复/无效 ${res.skipped} 张）`);
    impOpen.value = false;
    await load();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    impBusy.value = false;
  }
}

// 通用单卡 / 批量操作
async function execCardAction(
  ids: number[],
  action: string,
  extra: Record<string, unknown> = {},
  refreshDetailId?: number,
) {
  if (ids.length === 0) return;
  if (action === 'delete') {
    const ok = await confirmAction({
      title: ids.length > 1 ? `删除 ${ids.length} 张卡密` : '删除此卡密',
      message: '删除后不可恢复，关联在线设备将被立即踢下线。',
      confirmText: '确认删除',
      danger: true,
    });
    if (!ok) return;
  }
  try {
    const res = await consoleApi.post<{ affected: number }>('/cards/batch', { ids, action, ...extra });
    const labelMap: Record<string, string> = {
      ban: '已封禁',
      unban: '已解封',
      freeze: '已冻结',
      unfreeze: '已解冻',
      unbind_all: '已解绑设备',
      add_time: '补时/扣时完成',
      add_points: '增减点数完成',
      set_note: '备注已更新',
      extra_unbinds: '额外解绑次数已更新',
      delete: '已删除',
    };
    const label = labelMap[action] || '操作完成';
    if (res.affected === 0) {
      notify.info('没有符合条件的卡密受到影响');
    } else {
      notify.success(ids.length > 1 ? `${label}，影响 ${res.affected} 张卡密` : label);
    }
    if (action === 'delete' && refreshDetailId && detail.value?.id === refreshDetailId) {
      detail.value = null;
    } else if (refreshDetailId && detail.value?.id === refreshDetailId) {
      await openDetail(refreshDetailId);
    }
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 封禁弹窗（420px）
const banModalOpen = ref(false);
const banTargetIds = ref<number[]>([]);
const banTargetDetailId = ref<number | undefined>(undefined);
const banForm = reactive({ hours: 0, reason: '', freeze: false });

function openBanModal(ids: number[], detailId?: number) {
  banTargetIds.value = [...ids];
  banTargetDetailId.value = detailId;
  banForm.hours = 0;
  banForm.reason = '';
  banForm.freeze = false;
  banModalOpen.value = true;
}

async function submitBan() {
  const ids = banTargetIds.value;
  const detailId = banTargetDetailId.value;
  banModalOpen.value = false;
  await execCardAction(
    ids,
    'ban',
    {
      ban_hours: (banForm.hours ?? 0) > 0 ? banForm.hours : 0,
      ban_reason: banForm.reason.trim(),
      ban_freeze: banForm.freeze,
    },
    detailId,
  );
}

// 补时/加点/额外解绑次数弹窗（420px）
const adjustMode = ref<'time' | 'points' | 'unbinds' | null>(null);
const adjustOpen = computed({
  get: () => adjustMode.value !== null,
  set: (v: boolean) => {
    if (!v) adjustMode.value = null;
  },
});
const adjustTargetIds = ref<number[]>([]);
const adjustTargetDetailId = ref<number | undefined>(undefined);
const adjustVal = ref(24);

function openAdjust(mode: 'time' | 'points' | 'unbinds', ids: number[], detailId?: number, initialVal?: number) {
  adjustTargetIds.value = [...ids];
  adjustTargetDetailId.value = detailId;
  adjustVal.value = initialVal ?? (mode === 'time' ? 24 : mode === 'points' ? 50 : 1);
  adjustMode.value = mode;
}

async function submitAdjust() {
  const mode = adjustMode.value;
  const ids = adjustTargetIds.value;
  const detailId = adjustTargetDetailId.value;
  const val = adjustVal.value ?? 0;
  if (mode !== 'unbinds' && val === 0) return notify.error('变动数值不能为 0');
  if (mode === 'unbinds' && val < 0) return notify.error('额外解绑次数不能为负数');
  adjustMode.value = null;
  if (mode === 'time') {
    await execCardAction(ids, 'add_time', { delta_seconds: Math.round(val * 3600) }, detailId);
  } else if (mode === 'points') {
    await execCardAction(ids, 'add_points', { delta_points: Math.round(val) }, detailId);
  } else if (mode === 'unbinds') {
    await execCardAction(ids, 'extra_unbinds', { extra_unbinds: Math.floor(val) }, detailId);
  }
}

// 修改备注弹窗
const noteModalOpen = ref(false);
const noteTargetIds = ref<number[]>([]);
const noteTargetDetailId = ref<number | undefined>(undefined);
const noteVal = ref('');

function openNoteModal(ids: number[], currentNote = '', detailId?: number) {
  noteTargetIds.value = [...ids];
  noteTargetDetailId.value = detailId;
  noteVal.value = currentNote;
  noteModalOpen.value = true;
}

async function submitNote() {
  const ids = noteTargetIds.value;
  const detailId = noteTargetDetailId.value;
  noteModalOpen.value = false;
  await execCardAction(ids, 'set_note', { note: noteVal.value.trim() }, detailId);
}

// 换绑设备弹窗
const rebindModalOpen = ref(false);
const rebindFormRef = ref<FormInst | null>(null);
const rebindForm = reactive({ old_hwid: '', new_hwid: '' });
const rebindFormRules: FormRules = {
  new_hwid: [{ required: true, message: '请填写新设备硬件码', trigger: ['blur', 'input'] }],
};
const rebindBusy = ref(false);

function openRebindModal(oldHwid: string) {
  rebindForm.old_hwid = oldHwid;
  rebindForm.new_hwid = '';
  rebindModalOpen.value = true;
  nextTick(() => rebindFormRef.value?.restoreValidation());
}

async function submitRebind() {
  if (!detail.value) return;
  try {
    await rebindFormRef.value?.validate();
  } catch {
    return;
  }
  rebindBusy.value = true;
  try {
    await consoleApi.post(`/cards/${detail.value.id}/rebind`, {
      old_hwid: rebindForm.old_hwid,
      new_hwid: rebindForm.new_hwid.trim(),
    });
    notify.success('设备换绑成功');
    rebindModalOpen.value = false;
    await openDetail(detail.value.id);
    await load();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    rebindBusy.value = false;
  }
}

// 卡密详情 500px 抽屉
const detail = ref<any | null>(null);
const drawerOpen = computed({
  get: () => Boolean(detail.value),
  set: (v: boolean) => {
    if (!v) detail.value = null;
  },
});
const kvForm = reactive({ key: '', value: '', locked: false });

async function openDetail(id: number) {
  try {
    detail.value = await consoleApi.get(`/cards/${id}`);
    kvForm.key = '';
    kvForm.value = '';
    kvForm.locked = false;
  } catch (e: any) {
    notify.error(e.message || '加载卡密详情失败');
  }
}

async function unbindDevice(hwid?: string) {
  if (!detail.value) return;
  try {
    await consoleApi.post(`/cards/${detail.value.id}/unbind`, hwid ? { hwid } : {});
    notify.success('设备已解绑');
    await openDetail(detail.value.id);
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function saveCardKv() {
  if (!detail.value || !kvForm.key.trim()) return notify.error('请输入键名');
  try {
    await consoleApi.post(`/cards/${detail.value.id}/data`, kvForm);
    notify.success('云端数据已保存');
    await openDetail(detail.value.id);
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delCardKv(key: string) {
  if (!detail.value) return;
  try {
    await consoleApi.del(`/cards/${detail.value.id}/data/${encodeURIComponent(key)}`);
    notify.success('键值已删除');
    await openDetail(detail.value.id);
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function exportCards(format: 'csv' | 'txt') {
  const qs = new URLSearchParams({ format });
  if (store.activeAppId) qs.set('app_id', store.activeAppId);
  if (filterStatus.value) qs.set('status', filterStatus.value);
  if (filterCardType.value) qs.set('card_type', filterCardType.value);
  if (search.value.trim()) qs.set('q', search.value.trim());
  try {
    await consoleApi.download('GET', `/cards/export?${qs}`, `cards.${format}`);
  } catch (e: any) {
    notify.error(e.message);
  }
}

const statusTabs = [
  { v: '', label: '全部' },
  { v: 'active', label: '使用中' },
  { v: 'unused', label: '未使用' },
  { v: 'frozen', label: '已冻结' },
  { v: 'banned', label: '已封禁' },
  { v: 'expired', label: '已到期' },
];

const columns = computed<DataTableColumns<any>>(() => [
  ...(hasAnyBatchPerm.value ? [{ type: 'selection' as const, width: 42 }] : []),
  {
    title: '卡密凭证',
    key: 'card_key',
    width: 220,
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
        h('span', { class: 'mono muted', style: 'font-size:11px;' }, c.batch_id || fmtTime(c.created_at)),
      ]),
  },
  {
    title: '卡种',
    key: 'card_type',
    minWidth: 118,
    ellipsis: { tooltip: true },
  },
  {
    title: '状态',
    key: 'display_status',
    width: 84,
    render: (c) => {
      const m = CARD_STATUS_TAG[c.display_status] ?? { label: c.display_status, type: 'default' as const };
      return h(NTag, { size: 'small', bordered: false, type: m.type }, () => m.label);
    },
  },
  {
    title: '激活时间',
    key: 'activated_at',
    width: 146,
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
    title: '剩余点数',
    key: 'points',
    width: 96,
    render: (c) =>
      c.points !== null
        ? h(
            'span',
            { class: 'mono text-primary', style: 'font-size:12px;white-space:nowrap;' },
            c.points_total && c.points_total > 0 ? `${c.points} / ${c.points_total} 点` : `${c.points} 点`,
          )
        : h('span', { class: 'mono muted' }, '—'),
  },
  {
    title: '已绑设备',
    key: 'bound_devices',
    width: 88,
    render: (c) => h('span', { class: 'mono text-secondary', style: 'font-size:12px;white-space:nowrap;' }, `${c.bound_devices} / ${c.max_devices}`),
  },
  {
    title: '归属代理',
    key: 'owner_name',
    minWidth: 96,
    ellipsis: { tooltip: true },
    render: (c) =>
      c.owner_name
        ? h(NTag, { size: 'small', bordered: false }, () => c.owner_name)
        : h('span', { class: 'muted', style: 'font-size:12px;' }, '直属'),
  },
  {
    title: '备注',
    key: 'note',
    minWidth: 128,
    ellipsis: { tooltip: true },
    render: (c) => h('span', { style: 'font-size:12px;', class: c.note ? 'text-secondary' : 'muted' }, c.note || '—'),
  },
  {
    title: '操作',
    key: 'actions',
    width: 168,
    align: 'right',
    fixed: 'right',
    render: (c) => {
      const moreOptions: any[] = [];
      if (canManageAdvanced.value) {
        moreOptions.push(
          { label: '补时 / 扣时', key: 'time' },
          { label: '增减点数', key: 'points' },
          { label: '调整额外解绑次数', key: 'unbinds' },
          { label: '修改备注', key: 'note' },
        );
      }
      if (canUnbind.value) {
        moreOptions.push({ label: '解绑全部设备', key: 'unbind' });
      }
      if (canDelete.value) {
        if (moreOptions.length > 0) moreOptions.push({ type: 'divider', key: 'd1' });
        moreOptions.push({ label: '删除卡密', key: 'delete' });
      }
      return h('div', { style: 'display:inline-flex;align-items:center;gap:10px;white-space:nowrap;' }, [
        h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => openDetail(c.id) }, () => '详情'),
        canFreeze.value && c.display_status !== 'banned' && c.frozen_by !== 'app'
          ? h(
              NButton,
              {
                text: true,
                size: 'small',
                type: c.frozen_by ? 'warning' : 'default',
                onClick: () => execCardAction([c.id], c.frozen_by ? 'unfreeze' : 'freeze'),
              },
              () => (c.frozen_by ? '解冻' : '冻结'),
            )
          : null,
        canBan.value
          ? h(
              NButton,
              {
                text: true,
                size: 'small',
                type: c.status === 'banned' ? 'success' : 'error',
                onClick: () => (c.status === 'banned' ? execCardAction([c.id], 'unban') : openBanModal([c.id])),
              },
              () => (c.status === 'banned' ? '解封' : '封禁'),
            )
          : null,
        moreOptions.length > 0
          ? h(
              NDropdown,
              {
                trigger: 'click',
                options: moreOptions,
                onSelect: (key: string) => {
                  if (key === 'time') openAdjust('time', [c.id]);
                  else if (key === 'points') openAdjust('points', [c.id]);
                  else if (key === 'unbinds') openAdjust('unbinds', [c.id], undefined, c.extra_unbinds ?? 0);
                  else if (key === 'note') openNoteModal([c.id], c.note || '');
                  else if (key === 'unbind') execCardAction([c.id], 'unbind_all');
                  else if (key === 'delete') execCardAction([c.id], 'delete');
                },
              },
              {
                default: () =>
                  h(
                    NButton,
                    { text: true, size: 'small', ariaLabel: '更多操作' },
                    { icon: () => h(NIcon, { size: 15 }, { default: () => h(MoreHorizontal) }) },
                  ),
              },
            )
          : null,
      ]);
    },
  },
]);
</script>

<template>
  <!-- 严格一屏锁定：顶栏筛选固定 + 中部表格卡片 flex:1 内部滚动 + 底部分页贴底 -->
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">卡密总库</h1>
        <p class="page-head-sub">共 <strong class="mono" style="color: var(--yq-ink);">{{ total }}</strong> 张卡密 · 支持时长卡、永久卡、点卡与多设备绑定</p>
      </div>
      <div class="toolbar-group">
        <n-dropdown trigger="click" :options="exportOptions" @select="(key: 'txt' | 'csv') => exportCards(key)">
          <n-button secondary>
            <template #icon><n-icon :size="14"><Download /></n-icon></template>
            <span class="flex-row" style="gap: 4px;">
              导出
              <n-icon :size="13"><ChevronDown /></n-icon>
            </span>
          </n-button>
        </n-dropdown>
        <n-tooltip :disabled="canGenerate">
          <template #trigger>
            <n-button secondary :disabled="!canGenerate" @click="openImport">
              <template #icon><n-icon :size="14"><Upload /></n-icon></template>
              导入
            </n-button>
          </template>
          当前角色无制卡/导入权限
        </n-tooltip>
        <n-tooltip :disabled="canGenerate">
          <template #trigger>
            <n-button type="primary" :disabled="!canGenerate" @click="openGenerate">
              <template #icon><n-icon :size="14"><Plus /></n-icon></template>
              生成卡密
            </n-button>
          </template>
          当前角色无制卡权限
        </n-tooltip>
      </div>
    </div>

    <!-- 一体化表格工作区：顶部 28px 筛选条 + 内部滚动表格 + 底部分页 -->
    <n-card bordered class="table-card-fill">
      <div class="table-toolbar">
        <n-radio-group
          :value="filterStatus"
          size="small"
          @update:value="(v: string) => { filterStatus = v; page = 1; load(); }"
        >
          <n-radio-button v-for="t in statusTabs" :key="t.v" :value="t.v" :label="t.label" />
        </n-radio-group>

        <span class="toolbar-sep" />

        <n-select
          :value="filterCardType"
          :options="cardTypeFilterOptions"
          size="small"
          filterable
          style="width: 140px;"
          @update:value="(v: string) => { filterCardType = v; page = 1; load(); }"
        />
        <n-input
          v-model:value="search"
          size="small"
          clearable
          placeholder="搜索卡密 / 硬件码 / 备注"
          style="width: 220px;"
          @keyup.enter="page = 1; load()"
          @clear="page = 1; load()"
        >
          <template #prefix>
            <n-icon :size="13" class="muted"><Search /></n-icon>
          </template>
        </n-input>
        <n-button secondary size="small" @click="page = 1; load()">查询</n-button>
        <n-button v-if="hasActiveFilters" quaternary size="small" @click="resetFilters">
          <template #icon><n-icon :size="13"><RotateCcw /></n-icon></template>
          重置
        </n-button>
      </div>

      <div v-if="store.isMobile" class="sf-mobile-list">
        <div v-if="loading && items.length === 0" class="sf-mobile-empty">加载中...</div>
        <div v-else-if="items.length === 0" class="sf-mobile-empty">暂无匹配的卡密记录</div>
        <div
          v-for="row in items"
          :key="row.id"
          class="sf-mobile-item is-tap"
          @click="openDetail(row.id)"
        >
          <div class="sf-mobile-top">
            <div class="flex-row" style="min-width: 0; gap: 8px; flex: 1;">
              <n-checkbox
                v-if="hasAnyBatchPerm"
                :checked="selectedIds.includes(row.id)"
                @click.stop
                @update:checked="(v: boolean) => toggleMobileSelect(row.id, v)"
              />
              <span class="sf-mobile-title mono">{{ row.card_key }}</span>
              <CopyBtn :text="row.card_key" label="已复制卡密" @click.stop />
            </div>
            <n-tag
              size="small"
              :bordered="false"
              :type="CARD_STATUS_TAG[row.display_status]?.type ?? 'default'"
              style="flex-shrink: 0;"
            >
              {{ CARD_STATUS_TAG[row.display_status]?.label ?? row.display_status }}
            </n-tag>
          </div>
          <div class="sf-mobile-meta">
            <span>{{ row.card_type }}</span>
            <span class="mono">
              {{ row.expire_at ? `至 ${fmtTime(row.expire_at)}` : (row.duration_seconds ? fmtDuration(row.duration_seconds) : '永久') }}
            </span>
            <span v-if="row.points !== null" class="mono">{{ row.points }} 点</span>
            <span class="mono">设备 {{ row.device_count ?? 0 }}/{{ row.max_devices ?? 1 }}</span>
            <span v-if="row.note" class="truncate" style="max-width: 180px;">备注: {{ row.note }}</span>
          </div>
          <div class="sf-mobile-actions" @click.stop>
            <span class="mono muted" style="font-size: 11.5px;">{{ fmtTime(row.created_at) }}</span>
            <div class="flex-row" style="gap: 10px;">
              <n-button
                v-if="canFreeze && row.display_status !== 'banned' && row.frozen_by !== 'app'"
                text
                size="small"
                :type="row.frozen_by ? 'success' : 'warning'"
                @click="execCardAction([row.id], row.frozen_by ? 'unfreeze' : 'freeze')"
              >
                {{ row.frozen_by ? '解冻' : '冻结' }}
              </n-button>
              <n-button text size="small" type="primary" @click="openDetail(row.id)">详情与操作 →</n-button>
            </div>
          </div>
        </div>
      </div>

      <n-data-table
        v-else
        v-model:checked-row-keys="selected"
        class="cards-main-table"
        :columns="columns"
        :data="items"
        :loading="loading"
        :row-key="(r: any) => r.id"
        :bordered="false"
        :scroll-x="1280"
        flex-height
        remote
      />

      <div class="table-card-footer">
        <div v-if="selectedIds.length > 0 && hasAnyBatchPerm" class="batch-inline">
          <span>已选 <strong class="mono text-primary">{{ selectedIds.length }}</strong> 项：</span>
          <n-button v-if="canManageAdvanced" text size="small" type="primary" @click="openAdjust('time', selectedIds)">补时</n-button>
          <n-button v-if="canManageAdvanced" text size="small" type="primary" @click="openAdjust('points', selectedIds)">加点</n-button>
          <n-button v-if="canManageAdvanced" text size="small" @click="openAdjust('unbinds', selectedIds, undefined, 1)">额外解绑</n-button>
          <n-button v-if="canManageAdvanced" text size="small" @click="openNoteModal(selectedIds)">备注</n-button>
          <n-button v-if="canUnbind" text size="small" @click="execCardAction(selectedIds, 'unbind_all')">解绑设备</n-button>
          <n-button v-if="canFreeze" text size="small" type="warning" @click="execCardAction(selectedIds, 'freeze')">冻结</n-button>
          <n-button v-if="canFreeze" text size="small" @click="execCardAction(selectedIds, 'unfreeze')">解冻</n-button>
          <n-button v-if="canBan" text size="small" type="error" @click="openBanModal(selectedIds)">封禁</n-button>
          <n-button v-if="canBan" text size="small" type="success" @click="execCardAction(selectedIds, 'unban')">解封</n-button>
          <n-button v-if="canDelete" text size="small" type="error" @click="execCardAction(selectedIds, 'delete')">删除</n-button>
          <n-button text size="small" @click="selected = []">取消</n-button>
        </div>
        <span v-else class="muted" style="font-size: 12.5px;">共 {{ total }} 条记录</span>

        <n-pagination
          :page="page"
          :page-size="pageSize"
          :item-count="total"
          size="small"
          :show-quick-jumper="!store.isMobile"
          :page-slot="store.isMobile ? 5 : 7"
          @update:page="(p: number) => { page = p; load(); }"
        />
      </div>
    </n-card>

    <!-- 右侧 / 手机底部卡密详情 Sheet -->
    <n-drawer
      v-model:show="drawerOpen"
      :placement="store.isMobile ? 'bottom' : 'right'"
      :width="store.isMobile ? undefined : 500"
      :height="store.isMobile ? '86vh' : undefined"
      style="max-width: 100vw;"
    >
      <n-drawer-content closable :native-scrollbar="false">
        <template #header>
          <div class="flex-row" v-if="detail">
            <span style="font-size: 15px; font-weight: 600;">卡密详情</span>
            <n-tag
              size="small"
              :bordered="false"
              :type="(CARD_STATUS_TAG[detail.display_status]?.type ?? 'default')"
            >
              {{ CARD_STATUS_TAG[detail.display_status]?.label ?? detail.display_status }}
            </n-tag>
          </div>
        </template>

        <div v-if="detail" class="flex-col" style="gap: 16px;">
          <!-- 卡密凭证条 -->
          <div class="soft-panel flex-between">
            <span class="mono truncate" style="font-size: 14px; font-weight: 600;">{{ detail.card_key }}</span>
            <CopyBtn :text="detail.card_key" button-text="复制" label="已复制卡密" size="small" secondary />
          </div>

          <!-- 28px 常规调整操作条（危险操作收口至抽屉底栏，避免折行漂移） -->
          <div v-if="canManageAdvanced || (canFreeze && detail.display_status !== 'banned' && detail.frozen_by !== 'app')" class="flex-row" style="flex-wrap: wrap; gap: 8px;">
            <n-button v-if="canManageAdvanced" size="small" secondary @click="openAdjust('time', [detail.id], detail.id)">补时/扣时</n-button>
            <n-button v-if="canManageAdvanced" size="small" secondary @click="openAdjust('points', [detail.id], detail.id)">增减点数</n-button>
            <n-button v-if="canManageAdvanced" size="small" secondary @click="openAdjust('unbinds', [detail.id], detail.id, detail.extra_unbinds ?? 0)">额外解绑</n-button>
            <n-button v-if="canManageAdvanced" size="small" secondary @click="openNoteModal([detail.id], detail.note || '', detail.id)">修改备注</n-button>
            <n-button
              v-if="canFreeze && detail.display_status !== 'banned' && detail.frozen_by !== 'app'"
              size="small"
              secondary
              :type="detail.frozen_by ? 'warning' : 'default'"
              @click="execCardAction([detail.id], detail.frozen_by ? 'unfreeze' : 'freeze', {}, detail.id)"
            >
              {{ detail.frozen_by ? '解冻' : '冻结' }}
            </n-button>
          </div>

          <n-alert v-if="detail.frozen_by === 'app'" type="warning" :show-icon="false">
            该卡密因所属应用处于全局维护冻结状态而暂停计费，需在「应用管理」解冻应用后统一恢复。
          </n-alert>

          <n-alert v-if="detail.ban_reason" type="error" :show-icon="false">
            封禁原因：{{ detail.ban_reason }}
            <span v-if="detail.ban_until" class="mono">（截止 {{ fmtTime(detail.ban_until) }}）</span>
          </n-alert>

          <!-- 原生 Naive UI 边框描述表 -->
          <n-descriptions bordered label-placement="top" :column="2" size="small">
            <n-descriptions-item label="卡种规格">{{ detail.card_type }}</n-descriptions-item>
            <n-descriptions-item label="制卡时间">
              <span class="mono">{{ fmtTime(detail.created_at) }}</span>
            </n-descriptions-item>
            <n-descriptions-item label="激活时间">
              <span class="mono">{{ detail.activated_at ? fmtTime(detail.activated_at) : '未激活' }}</span>
            </n-descriptions-item>
            <n-descriptions-item label="到期时间">
              <span class="mono">{{ detail.expire_at ? fmtTime(detail.expire_at) : '永久 / 未激活' }}</span>
            </n-descriptions-item>
            <n-descriptions-item label="点数配额">
              <span class="mono">
                {{ detail.points !== null ? (detail.points_total && detail.points_total > 0 ? `${detail.points} / ${detail.points_total} 点` : `${detail.points} 点`) : '纯时长卡' }}
              </span>
            </n-descriptions-item>
            <n-descriptions-item label="解绑配额">
              <span class="mono">{{ detail.unbind_count }}/{{ detail.max_unbinds < 0 ? '∞' : detail.max_unbinds + (detail.extra_unbinds || 0) }}</span>
              <span v-if="detail.extra_unbinds > 0" class="mono text-primary" style="margin-left: 4px; font-size: 11.5px;">(+{{ detail.extra_unbinds }})</span>
              <span class="text-success" style="margin-left: 6px; font-size: 12px;">免费余 {{ detail.free_unbinds_left }}</span>
            </n-descriptions-item>
            <n-descriptions-item label="备注" :span="2">
              <span :class="detail.note ? 'text-secondary' : 'muted'">{{ detail.note || '—' }}</span>
            </n-descriptions-item>
          </n-descriptions>

          <!-- 已绑定设备 -->
          <div>
            <div class="flex-between" style="margin-bottom: 8px;">
              <strong style="font-size: 13.5px;">已绑定设备 ({{ detail.devices.length }}/{{ detail.max_devices }})</strong>
              <n-popconfirm v-if="canUnbind && detail.devices.length > 0" @positive-click="unbindDevice()">
                <template #trigger>
                  <n-button size="small" secondary>
                    <template #icon><n-icon :size="13"><Unlink /></n-icon></template>
                    全部解绑
                  </n-button>
                </template>
                确认解绑该卡密名下全部设备？
              </n-popconfirm>
            </div>

            <div v-if="detail.devices.length > 0" class="flex-col" style="gap: 8px;">
              <div v-for="d in detail.devices" :key="d.id" class="soft-panel flex-between" style="padding: 10px 12px;">
                <div style="min-width: 0; flex: 1;">
                  <div class="mono truncate" style="font-size: 12.5px; font-weight: 500;" :title="d.hwid">{{ d.hwid }}</div>
                  <div class="mono muted" style="font-size: 11.5px; margin-top: 2px;">
                    {{ d.last_ip || '—' }} · 登录 {{ d.login_count }} 次 · {{ fmtTime(d.last_login_at) }}
                  </div>
                </div>
                <div class="flex-row" style="gap: 10px; flex-shrink: 0;">
                  <n-button v-if="canManageAdvanced" text size="small" type="primary" @click="openRebindModal(d.hwid)">换绑</n-button>
                  <n-popconfirm v-if="canUnbind" @positive-click="unbindDevice(d.hwid)">
                    <template #trigger>
                      <n-button text size="small" type="error">解绑</n-button>
                    </template>
                    确认解绑此设备？
                  </n-popconfirm>
                </div>
              </div>
            </div>
            <n-empty v-else size="small" description="暂未绑定任何设备" style="padding: 16px 0;" />
          </div>

          <n-divider style="margin: 2px 0;" />

          <!-- 云端 KV 数据 -->
          <div>
            <strong style="font-size: 13.5px; display: block; margin-bottom: 8px;">云端 KV 数据 ({{ detail.data.length }})</strong>
            <div v-if="detail.data.length > 0" class="flex-col" style="gap: 8px; margin-bottom: 12px;">
              <div v-for="row in detail.data" :key="row.key" class="soft-panel flex-between" style="padding: 10px 12px;">
                <div style="min-width: 0; flex: 1;">
                  <div class="flex-row" style="gap: 6px;">
                    <span class="mono text-primary" style="font-size: 12.5px; font-weight: 600;">{{ row.key }}</span>
                    <n-tooltip v-if="row.locked">
                      <template #trigger>
                        <n-icon :size="13" class="text-warning"><Lock /></n-icon>
                      </template>
                      已锁定，禁止客户端覆写
                    </n-tooltip>
                  </div>
                  <div class="mono text-secondary" style="font-size: 12px; word-break: break-all; margin-top: 2px;">{{ row.value }}</div>
                </div>
                <n-popconfirm v-if="canManageAdvanced" @positive-click="delCardKv(row.key)">
                  <template #trigger>
                    <n-button quaternary size="tiny" type="error">
                      <template #icon><n-icon :size="13"><Trash2 /></n-icon></template>
                    </n-button>
                  </template>
                  删除键值「{{ row.key }}」？
                </n-popconfirm>
              </div>
            </div>
            <n-empty v-else size="small" description="暂无云端 KV 数据" style="padding: 12px 0;" />

            <div v-if="canManageAdvanced" class="soft-panel flex-col" style="gap: 10px; padding: 12px;">
              <div style="display: grid; grid-template-columns: 1fr 1fr; gap: 8px;">
                <n-input v-model:value="kvForm.key" size="medium" placeholder="键名 key" class="mono" />
                <n-input v-model:value="kvForm.value" size="medium" placeholder="键值 value" />
              </div>
              <div class="flex-between">
                <div class="flex-row">
                  <n-switch v-model:value="kvForm.locked" size="small" />
                  <span style="font-size: 12.5px;" class="text-secondary">锁定键（禁止客户端覆写）</span>
                </div>
                <n-button type="primary" size="small" @click="saveCardKv">保存键值</n-button>
              </div>
            </div>
          </div>
        </div>

        <template v-if="detail && (canBan || canDelete)" #footer>
          <div class="flex-between" style="width: 100%;">
            <n-button
              v-if="canDelete"
              size="small"
              quaternary
              type="error"
              @click="execCardAction([detail.id], 'delete', {}, detail.id)"
            >
              <template #icon><n-icon :size="13"><Trash2 /></n-icon></template>
              删除卡密
            </n-button>
            <span v-else />
            <n-button
              v-if="canBan"
              size="small"
              secondary
              :type="detail.status === 'banned' ? 'success' : 'error'"
              @click="detail.status === 'banned' ? execCardAction([detail.id], 'unban', {}, detail.id) : openBanModal([detail.id], detail.id)"
            >
              {{ detail.status === 'banned' ? '解除封禁' : '封禁卡密' }}
            </n-button>
          </div>
        </template>
      </n-drawer-content>
    </n-drawer>

    <!-- 生成卡密 Modal（520px） -->
    <n-modal v-model:show="genOpen" preset="card" title="批量生成卡密" style="width: 520px;" :mask-closable="false">
      <n-form v-if="generatedKeys.length === 0" ref="genFormRef" :model="genForm" :rules="genFormRules" label-placement="top">
        <n-form-item label="选择卡种" path="card_type_id">
          <n-select v-model:value="genForm.card_type_id" :options="cardTypeOptions" placeholder="请选择卡种" />
        </n-form-item>
        <div style="display: grid; grid-template-columns: 1fr 1fr; gap: 12px;">
          <n-form-item label="生成数量（1~500）" path="count">
            <n-input-number v-model:value="genForm.count" :min="1" :max="500" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="自定义前缀（可选）">
            <n-input v-model:value="genForm.prefix" placeholder="留空按卡种前缀" class="mono" />
          </n-form-item>
        </div>
        <n-form-item label="批次备注" :show-feedback="false">
          <n-input v-model:value="genForm.note" placeholder="如：官网渠道发放" />
        </n-form-item>
      </n-form>
      <div v-else class="flex-col" style="gap: 12px;">
        <div class="flex-between">
          <n-tag type="success" :bordered="false">已成功生成 {{ generatedKeys.length }} 张卡密</n-tag>
          <CopyBtn :text="generatedKeys.join('\n')" button-text="复制全部" label="已复制全部卡密" size="small" secondary />
        </div>
        <n-input type="textarea" readonly :rows="10" :value="generatedKeys.join('\n')" class="mono" />
      </div>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="genOpen = false">关闭</n-button>
          <n-button v-if="generatedKeys.length === 0" type="primary" :loading="genBusy" @click="doGenerate">立即生成</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 导入卡密 Modal（520px） -->
    <n-modal v-model:show="impOpen" preset="card" title="批量导入卡密" style="width: 520px;" :mask-closable="false">
      <n-form ref="impFormRef" :model="impForm" :rules="impFormRules" label-placement="top">
        <n-form-item label="归属卡种" path="card_type_id">
          <n-select v-model:value="impForm.card_type_id" :options="cardTypeOptions" />
        </n-form-item>
        <n-form-item label="卡密列表（每行一条，自动跳过重复/空行）" path="text">
          <n-input v-model:value="impForm.text" type="textarea" :rows="8" placeholder="每行粘贴一个卡密…" class="mono" />
        </n-form-item>
        <n-form-item label="备注" :show-feedback="false">
          <n-input v-model:value="impForm.note" placeholder="可选" />
        </n-form-item>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="impOpen = false">取消</n-button>
          <n-button type="primary" :loading="impBusy" @click="doImport">导入卡密</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 补时/加点/额外解绑 Modal（420px） -->
    <n-modal
      v-model:show="adjustOpen"
      preset="card"
      :title="
        adjustMode === 'time'
          ? (adjustTargetIds.length > 1 ? '批量补时/扣时' : '补时/扣时')
          : adjustMode === 'points'
            ? (adjustTargetIds.length > 1 ? '批量增减点数' : '增减点数')
            : (adjustTargetIds.length > 1 ? '批量设置额外解绑次数' : '设置额外解绑次数')
      "
      style="width: 420px;"
    >
      <n-form label-placement="top">
        <n-form-item
          :label="
            adjustMode === 'time'
              ? '变更小时数（正数补时，负数扣时）'
              : adjustMode === 'points'
                ? '变更点数（正数加点，负数扣点）'
                : '额外赠送解绑次数（0~1000，覆盖当前赠送值）'
          "
          :show-feedback="false"
        >
          <n-input-number v-model:value="adjustVal" :min="adjustMode === 'unbinds' ? 0 : undefined" :max="adjustMode === 'unbinds' ? 1000 : undefined" style="width: 100%;" />
        </n-form-item>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="adjustOpen = false">取消</n-button>
          <n-button type="primary" @click="submitAdjust">确认应用</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 修改备注 Modal（420px） -->
    <n-modal
      v-model:show="noteModalOpen"
      preset="card"
      :title="noteTargetIds.length > 1 ? `批量修改 ${noteTargetIds.length} 张卡密备注` : '修改卡密备注'"
      style="width: 420px;"
    >
      <n-form label-placement="top">
        <n-form-item label="卡密备注" :show-feedback="false">
          <n-input v-model:value="noteVal" placeholder="输入客户备注或订单编号，留空清除" :maxlength="200" @keyup.enter="submitNote" />
        </n-form-item>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="noteModalOpen = false">取消</n-button>
          <n-button type="primary" @click="submitNote">保存备注</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 换绑设备 Modal（440px） -->
    <n-modal v-model:show="rebindModalOpen" preset="card" title="换绑设备硬件码" style="width: 440px;">
      <n-form ref="rebindFormRef" :model="rebindForm" :rules="rebindFormRules" label-placement="top">
        <n-form-item label="原设备 HWID">
          <n-input :value="rebindForm.old_hwid" readonly class="mono" />
        </n-form-item>
        <n-form-item label="新设备 HWID" path="new_hwid">
          <n-input v-model:value="rebindForm.new_hwid" placeholder="输入目标设备硬件码" class="mono" :maxlength="128" @keyup.enter="submitRebind" />
        </n-form-item>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="rebindModalOpen = false">取消</n-button>
          <n-button type="primary" :loading="rebindBusy" @click="submitRebind">确认换绑</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 封禁 Modal（420px） -->
    <n-modal
      v-model:show="banModalOpen"
      preset="card"
      :title="banTargetIds.length > 1 ? `封禁 ${banTargetIds.length} 张卡密` : '封禁卡密'"
      style="width: 420px;"
    >
      <n-form label-placement="top">
        <n-form-item label="封禁时长（小时，填 0 为永久封禁）">
          <n-input-number v-model:value="banForm.hours" :min="0" :max="87600" style="width: 100%;" />
        </n-form-item>
        <n-form-item label="封禁原因（可选，将返回给客户端）">
          <n-input v-model:value="banForm.reason" placeholder="如：违规共享卡密" />
        </n-form-item>
        <div v-if="canFreeze" class="soft-panel flex-between">
          <div>
            <div style="font-size: 13px; font-weight: 500;">封禁期间暂停倒计时</div>
            <div class="muted" style="font-size: 12px;">解封时自动补回封禁期间消耗的时长</div>
          </div>
          <n-switch v-model:value="banForm.freeze" />
        </div>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="banModalOpen = false">取消</n-button>
          <n-button type="error" @click="submitBan">确认封禁</n-button>
        </div>
      </template>
    </n-modal>
  </div>
</template>

<style scoped>
.cards-main-table :deep(.n-data-table-th),
.cards-main-table :deep(.n-data-table-td) {
  padding-left: 12px;
  padding-right: 12px;
}
</style>

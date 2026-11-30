<script setup lang="ts">
import { computed, h, onMounted, ref } from 'vue';
import {
  NCard,
  NButton,
  NIcon,
  NInput,
  NDataTable,
  NTag,
  NPagination,
  type DataTableColumns,
  type DataTableRowKey,
} from 'naive-ui';
import { Download, Search } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { fmtDuration, fmtTime } from '@/lib/format';
import { CARD_STATUS_TAG } from '@/theme/yingqing';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

const store = useAppStore();
const caps = computed(() => new Set(store.agent?.caps ?? []));

const items = ref<any[]>([]);
const loading = ref(false);
const total = ref(0);
const page = ref(1);
const search = ref('');
const selected = ref<DataTableRowKey[]>([]);
const selectedIds = computed(() => selected.value.map((k) => Number(k)));

async function load() {
  loading.value = true;
  try {
    const qs = new URLSearchParams({ page: String(page.value), pageSize: '20' });
    if (search.value.trim()) qs.set('q', search.value.trim());
    const r = await agentApi.get<{ total: number; items: any[] }>(`/cards?${qs}`);
    items.value = r.items;
    total.value = r.total;
    selected.value = [];
  } finally {
    loading.value = false;
  }
}
onMounted(load);

async function runBatch(action: string) {
  if (selectedIds.value.length === 0) return;
  try {
    const r = await agentApi.post<{ affected: number }>('/cards/batch', { ids: selectedIds.value, action });
    notify.success(`操作成功，影响 ${r.affected} 张卡密`);
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function exportTxt() {
  await agentApi.download('GET', '/cards/export?format=txt', 'agent-cards.txt');
}

const columns = computed<DataTableColumns<any>>(() => [
  { type: 'selection', width: 42 },
  {
    title: '卡密凭证',
    key: 'card_key',
    width: 245,
    render: (c) =>
      h('div', { style: 'display:flex;align-items:center;gap:4px;' }, [
        h('span', { class: 'mono', style: 'font-size:12.5px;font-weight:500;' }, c.card_key),
        h(CopyBtn, { text: c.card_key, label: '已复制卡密' }),
      ]),
  },
  {
    title: '应用 / 卡种',
    key: 'card_type',
    width: 200,
    render: (c) =>
      h('span', null, [
        h(NTag, { size: 'small', bordered: false, class: 'mono', style: 'margin-right:6px;' }, () => c.app_id),
        c.card_type,
      ]),
  },
  {
    title: '状态',
    key: 'display_status',
    width: 100,
    render: (c) => {
      const m = CARD_STATUS_TAG[c.display_status] ?? { label: c.display_status, type: 'default' as const };
      return h(NTag, { size: 'small', bordered: false, type: m.type }, () => m.label);
    },
  },
  {
    title: '剩余时长',
    key: 'remaining',
    width: 140,
    render: (c) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, c.status === 'unused' ? fmtDuration(c.duration_seconds) : fmtDuration(c.remaining_seconds)),
  },
  {
    title: '创建时间',
    key: 'created_at',
    width: 160,
    align: 'right',
    render: (c) => h('span', { class: 'mono muted', style: 'font-size:12px;' }, fmtTime(c.created_at)),
  },
]);
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">名下卡密</h1>
        <p class="page-head-sub">共 <strong class="mono" style="color: var(--yq-ink);">{{ total }}</strong> 张 · 展示本人及下级代理制作的卡密</p>
      </div>
      <div class="toolbar-group">
        <NInput
          v-model:value="search"
          clearable
          placeholder="搜索卡密 / 备注"
          style="width: 220px;"
          @keyup.enter="page = 1; load()"
          @clear="page = 1; load()"
        >
          <template #prefix>
            <NIcon :size="14" class="muted"><Search /></NIcon>
          </template>
        </NInput>
        <NButton secondary @click="page = 1; load()">查询</NButton>
        <NButton secondary @click="exportTxt">
          <template #icon><NIcon :size="14"><Download /></NIcon></template>
          导出 TXT
        </NButton>
      </div>
    </div>

    <NCard bordered class="table-card-fill">
      <NDataTable
        v-model:checked-row-keys="selected"
        :columns="columns"
        :data="items"
        :loading="loading"
        :row-key="(r: any) => r.id"
        :bordered="false"
        :scroll-x="880"
        flex-height
        remote
      />
      <div class="table-card-footer">
        <div v-if="selectedIds.length > 0" class="batch-inline">
          <span>已选 <strong class="mono text-primary">{{ selectedIds.length }}</strong> 项：</span>
          <NButton v-if="caps.has('unbind')" text size="small" type="primary" @click="runBatch('unbind_all')">解绑</NButton>
          <NButton v-if="caps.has('freeze')" text size="small" type="warning" @click="runBatch('freeze')">冻结</NButton>
          <NButton v-if="caps.has('freeze')" text size="small" @click="runBatch('unfreeze')">解冻</NButton>
          <NButton v-if="caps.has('ban')" text size="small" type="error" @click="runBatch('ban')">封禁</NButton>
          <NButton v-if="caps.has('ban')" text size="small" type="success" @click="runBatch('unban')">解封</NButton>
          <NButton v-if="caps.has('delete_unused')" text size="small" type="error" @click="runBatch('delete')">删除未用卡</NButton>
          <NButton text size="small" @click="selected = []">取消</NButton>
        </div>
        <span v-else class="muted" style="font-size: 12.5px;">共 {{ total }} 张名下卡密</span>

        <NPagination :page="page" :page-size="20" :item-count="total" size="small" @update:page="(p: number) => { page = p; load(); }" />
      </div>
    </NCard>
  </div>
</template>

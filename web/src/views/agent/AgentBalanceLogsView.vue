<script setup lang="ts">
import { h, onMounted, ref } from 'vue';
import { NCard, NDataTable, NPagination, type DataTableColumns } from 'naive-ui';
import { agentApi } from '@/lib/http';
import { fmtTime, fmtYuan } from '@/lib/format';

const items = ref<any[]>([]);
const loading = ref(false);
const total = ref(0);
const page = ref(1);

async function load() {
  loading.value = true;
  try {
    const r = await agentApi.get<{ total: number; items: any[] }>(`/balance-logs?page=${page.value}&pageSize=20`);
    items.value = r.items;
    total.value = r.total;
  } finally {
    loading.value = false;
  }
}
onMounted(load);

const columns: DataTableColumns<any> = [
  { title: '时间', key: 'created_at', width: 165, render: (l) => h('span', { class: 'mono muted', style: 'font-size:12px;' }, fmtTime(l.created_at)) },
  {
    title: '变动金额',
    key: 'delta',
    width: 140,
    align: 'right',
    render: (l) =>
      h('span', { class: `mono ${l.delta >= 0 ? 'text-success' : 'text-danger'}`, style: 'font-weight:600;' }, `${l.delta >= 0 ? '+' : ''}${fmtYuan(l.delta)}`),
  },
  {
    title: '变动后余额',
    key: 'balance_after',
    width: 140,
    align: 'right',
    render: (l) => h('span', { class: 'mono' }, fmtYuan(l.balance_after)),
  },
  { title: '备注 / 原因', key: 'note', minWidth: 240, ellipsis: { tooltip: true }, render: (l) => l.note || l.reason },
];
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">余额流水</h1>
        <p class="page-head-sub">每一笔充值、制卡扣费与上下级划转的完整对账账本</p>
      </div>
    </div>

    <NCard bordered class="table-card-fill">
      <NDataTable :columns="columns" :data="items" :loading="loading" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="720" flex-height remote />
      <div class="table-card-footer">
        <span class="muted" style="font-size: 12.5px;">共 {{ total }} 条流水记录</span>
        <NPagination :page="page" :page-size="20" :item-count="total" size="small" @update:page="(p: number) => { page = p; load(); }" />
      </div>
    </NCard>
  </div>
</template>

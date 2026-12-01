<script setup lang="ts">
import { h, onMounted, ref } from 'vue';
import { NCard, NDataTable, NPagination, NTag, type DataTableColumns } from 'naive-ui';
import { agentApi } from '@/lib/http';
import { fmtTime, fmtYuan } from '@/lib/format';

const items = ref<any[]>([]);
const loading = ref(false);
const total = ref(0);
const page = ref(1);

const REASON_TAG: Record<string, { label: string; type: 'success' | 'error' | 'info' | 'warning' | 'default' }> = {
  recharge: { label: '充值', type: 'success' },
  deduct: { label: '扣款', type: 'error' },
  make_cards: { label: '制卡扣费', type: 'info' },
  transfer_out: { label: '划转下级', type: 'warning' },
  transfer_in: { label: '上级转入', type: 'success' },
};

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
  { title: '时间', key: 'created_at', width: 160, render: (l) => h('span', { class: 'mono muted', style: 'font-size:12px;white-space:nowrap;' }, fmtTime(l.created_at)) },
  {
    title: '类型',
    key: 'reason',
    width: 96,
    render: (l) => {
      const m = REASON_TAG[l.reason] ?? { label: l.reason || '变动', type: 'default' as const };
      return h(NTag, { size: 'small', bordered: false, type: m.type }, () => m.label);
    },
  },
  {
    title: '变动金额',
    key: 'delta',
    width: 126,
    render: (l) =>
      h(
        'span',
        { class: `mono ${l.delta >= 0 ? 'text-success' : 'text-danger'}`, style: 'font-weight:600;white-space:nowrap;' },
        `${l.delta >= 0 ? '+' : ''}${fmtYuan(l.delta)}`,
      ),
  },
  {
    title: '变动后余额',
    key: 'balance_after',
    width: 126,
    render: (l) => h('span', { class: 'mono', style: 'white-space:nowrap;' }, fmtYuan(l.balance_after)),
  },
  { title: '备注说明', key: 'note', minWidth: 220, ellipsis: { tooltip: true }, render: (l) => l.note || REASON_TAG[l.reason]?.label || l.reason || '—' },
];
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">余额流水</h1>
        <p class="page-head-sub">共 <strong class="mono" style="color: var(--yq-ink);">{{ total }}</strong> 条 · 充值、制卡扣费与上下级划转账本</p>
      </div>
    </div>

    <NCard bordered class="table-card-fill">
      <NDataTable :columns="columns" :data="items" :loading="loading" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="740" flex-height remote />
      <div v-if="total > 20" class="table-card-footer">
        <span class="muted" style="font-size: 12.5px;">共 {{ total }} 条流水记录</span>
        <NPagination :page="page" :page-size="20" :item-count="total" size="small" @update:page="(p: number) => { page = p; load(); }" />
      </div>
    </NCard>
  </div>
</template>

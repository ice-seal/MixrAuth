<script setup lang="ts">
import { onMounted, ref } from 'vue';
import { agentApi } from '@/lib/http';
import { fmtTime, fmtYuan } from '@/lib/format';
import UiEmpty from '@/ui/UiEmpty.vue';
import UiPagination from '@/ui/UiPagination.vue';

const items = ref<any[]>([]);
const total = ref(0);
const page = ref(1);

async function load() {
  const r = await agentApi.get<{ total: number; items: any[] }>(`/balance-logs?page=${page.value}&pageSize=20`);
  items.value = r.items;
  total.value = r.total;
}
onMounted(load);
</script>

<template>
  <div class="space-y-5">
    <div class="min-h-[40px]">
      <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">余额流水</h1>
      <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">每一笔充值、制卡扣费与上下级划转的完整对账账本</p>
    </div>

    <section class="ui-card overflow-hidden">
      <UiEmpty v-if="items.length === 0" title="暂无余额变动记录" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>时间</th>
              <th>变动金额</th>
              <th>变动后余额</th>
              <th>备注 / 原因</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="l in items" :key="l.id">
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-muted)]">{{ fmtTime(l.created_at) }}</td>
              <td
                class="whitespace-nowrap font-mono text-xs font-semibold"
                :class="l.delta >= 0 ? 'text-[#15803D] dark:text-[#34D399]' : 'text-[#BE123C] dark:text-[#FB7185]'"
              >
                {{ l.delta >= 0 ? '+' : '' }}{{ fmtYuan(l.delta) }}
              </td>
              <td class="whitespace-nowrap font-mono text-xs">{{ fmtYuan(l.balance_after) }}</td>
              <td class="max-w-md truncate text-xs text-[var(--mx-ink-secondary)]">{{ l.note || l.reason }}</td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="page" :page-size="20" :total="total" @change="(p) => { page = p; load(); }" />
    </section>
  </div>
</template>

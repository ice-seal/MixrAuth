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
  <div class="space-y-4">
    <div>
      <h1 class="text-lg font-semibold tracking-tight">余额流水</h1>
      <p class="text-xs text-zinc-500">每一笔充值、制卡扣费与上下级划转的完整账本</p>
    </div>

    <div class="ui-card overflow-hidden">
      <UiEmpty v-if="items.length === 0" title="暂无余额变动记录" />
      <table v-else class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="px-4 py-2.5 font-medium">时间</th>
            <th class="px-3 py-2.5 font-medium">变动金额</th>
            <th class="px-3 py-2.5 font-medium">变动后余额</th>
            <th class="px-3 py-2.5 font-medium">备注</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="l in items" :key="l.id">
            <td class="px-4 py-2.5 font-mono text-zinc-400">{{ fmtTime(l.created_at) }}</td>
            <td class="px-3 py-2.5 font-mono font-semibold" :class="l.delta >= 0 ? 'text-emerald-600' : 'text-rose-600'">
              {{ l.delta >= 0 ? '+' : '' }}{{ fmtYuan(l.delta) }}
            </td>
            <td class="px-3 py-2.5 font-mono">{{ fmtYuan(l.balance_after) }}</td>
            <td class="px-3 py-2.5 text-zinc-500">{{ l.note || l.reason }}</td>
          </tr>
        </tbody>
      </table>
      <UiPagination :page="page" :page-size="20" :total="total" @change="(p) => { page = p; load(); }" />
    </div>
  </div>
</template>

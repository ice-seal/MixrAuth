<script setup lang="ts">
import { computed, onMounted, ref } from 'vue';
import { Copy, Download, Search } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { CARD_STATUS_META, copyText, fmtDuration, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiEmpty from '@/ui/UiEmpty.vue';
import UiPagination from '@/ui/UiPagination.vue';

const store = useAppStore();
const caps = computed(() => new Set(store.agent?.caps ?? []));

const items = ref<any[]>([]);
const total = ref(0);
const page = ref(1);
const search = ref('');
const selected = ref<number[]>([]);

async function load() {
  const qs = new URLSearchParams({ page: String(page.value), pageSize: '20' });
  if (search.value.trim()) qs.set('q', search.value.trim());
  const r = await agentApi.get<{ total: number; items: any[] }>(`/cards?${qs}`);
  items.value = r.items;
  total.value = r.total;
  selected.value = [];
}
onMounted(load);

async function runBatch(action: string) {
  if (selected.value.length === 0) return;
  try {
    const r = await agentApi.post<{ affected: number }>('/cards/batch', { ids: selected.value, action });
    notify.success(`操作成功，影响 ${r.affected} 张卡密`);
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function exportTxt() {
  await agentApi.download('GET', '/cards/export?format=txt', 'agent-cards.txt');
}
</script>

<template>
  <div class="space-y-4">
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">名下卡密</h1>
        <p class="text-xs text-zinc-500">展示本人及所有下级代理制作的卡密</p>
      </div>
      <div class="flex items-center gap-2">
        <form class="flex items-center gap-2" @submit.prevent="page = 1; load()">
          <div class="relative">
            <Search class="pointer-events-none absolute top-2.5 left-2.5 h-3.5 w-3.5 text-zinc-400" />
            <input v-model="search" class="ui-input !pl-8 !py-1.5 text-xs w-52" placeholder="搜卡密 / 备注" />
          </div>
        </form>
        <button class="ui-btn ui-btn-secondary !py-1.5 text-xs" @click="exportTxt"><Download class="h-3.5 w-3.5" /> 导出 TXT</button>
      </div>
    </div>

    <div v-if="selected.length > 0" class="flex flex-wrap items-center gap-2 rounded-xl bg-zinc-900 px-4 py-2 text-xs text-white dark:bg-zinc-800">
      <span>已选 {{ selected.length }} 张</span>
      <button v-if="caps.has('unbind')" class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('unbind_all')">解绑</button>
      <button v-if="caps.has('freeze')" class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('freeze')">冻结</button>
      <button v-if="caps.has('freeze')" class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('unfreeze')">解冻</button>
      <button v-if="caps.has('ban')" class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('ban')">封禁</button>
      <button v-if="caps.has('ban')" class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('unban')">解封</button>
      <button v-if="caps.has('delete_unused')" class="ml-auto rounded px-2 py-1 text-rose-300 hover:bg-rose-500/20 cursor-pointer" @click="runBatch('delete')">删除未用卡</button>
    </div>

    <div class="ui-card overflow-hidden">
      <UiEmpty v-if="items.length === 0" title="暂无卡密" />
      <table v-else class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="w-10 px-4 py-2.5" />
            <th class="px-3 py-2.5 font-medium">卡密</th>
            <th class="px-3 py-2.5 font-medium">应用 / 卡种</th>
            <th class="px-3 py-2.5 font-medium">状态</th>
            <th class="px-3 py-2.5 font-medium">剩余</th>
            <th class="px-3 py-2.5 font-medium">创建时间</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="c in items" :key="c.id">
            <td class="px-4 py-2.5"><input v-model="selected" type="checkbox" :value="c.id" class="accent-zinc-900 dark:accent-zinc-100" /></td>
            <td class="px-3 py-2.5 font-mono font-medium">
              {{ c.card_key }}
              <button class="ml-1 text-zinc-400 hover:text-zinc-700 cursor-pointer" @click="copyText(c.card_key, '已复制')"><Copy class="inline h-3 w-3" /></button>
            </td>
            <td class="px-3 py-2.5"><span class="font-mono text-zinc-400">{{ c.app_id }}</span> · {{ c.card_type }}</td>
            <td class="px-3 py-2.5"><UiBadge :tone="CARD_STATUS_META[c.display_status]?.tone">{{ CARD_STATUS_META[c.display_status]?.label }}</UiBadge></td>
            <td class="px-3 py-2.5 font-mono">{{ c.status === 'unused' ? fmtDuration(c.duration_seconds) : fmtDuration(c.remaining_seconds) }}</td>
            <td class="px-3 py-2.5 font-mono text-zinc-400">{{ fmtTime(c.created_at) }}</td>
          </tr>
        </tbody>
      </table>
      <UiPagination :page="page" :page-size="20" :total="total" @change="(p) => { page = p; load(); }" />
    </div>
  </div>
</template>

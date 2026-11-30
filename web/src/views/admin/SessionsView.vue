<script setup lang="ts">
import { onMounted, ref, watch } from 'vue';
import { RefreshCw, LogOut, Search } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiEmpty from '@/ui/UiEmpty.vue';
import UiPagination from '@/ui/UiPagination.vue';

const store = useAppStore();
const items = ref<any[]>([]);
const total = ref(0);
const page = ref(1);
const search = ref('');

async function load() {
  const qs = new URLSearchParams({ page: String(page.value), pageSize: '20' });
  if (store.activeAppId) qs.set('app_id', store.activeAppId);
  if (search.value.trim()) qs.set('q', search.value.trim());
  const res = await adminApi.get<{ total: number; items: any[] }>(`/sessions?${qs}`);
  total.value = res.total;
  items.value = res.items;
}

watch(() => store.activeAppId, () => { page.value = 1; load(); });
onMounted(load);

async function kick(tokenHash: string) {
  await adminApi.post(`/sessions/${encodeURIComponent(tokenHash)}/kick`);
  notify.success('已标记踢下线，客户端下次心跳立即生效');
  await load();
}

async function kickAll() {
  if (!store.activeAppId) return;
  if (!(await confirmAction({ title: '全部踢下线', message: `将下线应用 ${store.activeAppId} 当前全部在线会话。`, danger: true }))) return;
  const res = await adminApi.post<{ kicked: number }>(`/apps/${encodeURIComponent(store.activeAppId)}/sessions/kick-all`);
  notify.success(`已踢下线 ${res.kicked} 个会话`);
  await load();
}
</script>

<template>
  <div class="space-y-4">
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">在线会话</h1>
        <p class="text-xs text-zinc-500">持久化存储在 SQLite，服务端重启不掉线</p>
      </div>
      <div class="flex items-center gap-2">
        <form class="flex items-center gap-2" @submit.prevent="page = 1; load()">
          <div class="relative">
            <Search class="pointer-events-none absolute top-2.5 left-2.5 h-3.5 w-3.5 text-zinc-400" />
            <input v-model="search" class="ui-input !pl-8 !py-1.5 text-xs w-52" placeholder="卡密 / 设备码 / IP" />
          </div>
        </form>
        <button class="ui-btn ui-btn-secondary !py-1.5 text-xs" @click="load"><RefreshCw class="h-3.5 w-3.5" /> 刷新</button>
        <button v-if="store.canWrite && store.activeAppId && total > 0" class="ui-btn ui-btn-danger !py-1.5 text-xs" @click="kickAll">全部下线</button>
      </div>
    </div>

    <div class="ui-card overflow-hidden">
      <UiEmpty v-if="items.length === 0" title="当前无在线设备" />
      <div v-else class="overflow-x-auto">
        <table class="w-full text-left text-xs">
          <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
            <tr>
              <th class="px-4 py-2.5 font-medium">卡密 / 试用</th>
              <th class="px-3 py-2.5 font-medium">设备码 (HWID)</th>
              <th class="px-3 py-2.5 font-medium">版本</th>
              <th class="px-3 py-2.5 font-medium">IP 地址</th>
              <th class="px-3 py-2.5 font-medium">最近心跳</th>
              <th class="px-4 py-2.5 text-right font-medium">操作</th>
            </tr>
          </thead>
          <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
            <tr v-for="s in items" :key="s.token_hash" class="hover:bg-zinc-50/70 dark:hover:bg-zinc-900/50">
              <td class="px-4 py-2.5">
                <UiBadge v-if="s.is_trial" tone="blue">免费试用</UiBadge>
                <span v-else class="font-mono font-medium">{{ s.card_key }}</span>
              </td>
              <td class="px-3 py-2.5 font-mono text-zinc-600 dark:text-zinc-400">{{ s.hwid }}</td>
              <td class="px-3 py-2.5 font-mono">{{ s.version || '—' }}</td>
              <td class="px-3 py-2.5 font-mono">{{ s.ip }}</td>
              <td class="px-3 py-2.5 font-mono text-zinc-500">{{ fmtTime(s.last_seen_at) }}</td>
              <td class="px-4 py-2.5 text-right">
                <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-xs text-rose-600" @click="kick(s.token_hash)">
                  <LogOut class="h-3.5 w-3.5" /> 踢出
                </button>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="page" :page-size="20" :total="total" @change="(p) => { page = p; load(); }" />
    </div>
  </div>
</template>

<script setup lang="ts">
import { computed, onMounted, ref } from 'vue';
import { Download, Search, X } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { CARD_STATUS_META, fmtDuration, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';
import UiEmpty from '@/ui/UiEmpty.vue';
import UiPagination from '@/ui/UiPagination.vue';

const store = useAppStore();
const caps = computed(() => new Set(store.agent?.caps ?? []));

const items = ref<any[]>([]);
const total = ref(0);
const page = ref(1);
const search = ref('');
const selected = ref<number[]>([]);

const allSelected = computed(() => items.value.length > 0 && selected.value.length === items.value.length);
function toggleAll() {
  selected.value = allSelected.value ? [] : items.value.map((c) => c.id);
}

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
  <div class="space-y-5">
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">名下卡密</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">共 <span class="font-mono font-medium text-[var(--mx-ink)]">{{ total }}</span> 张 · 展示本人及下级代理制作的卡密</p>
      </div>
      <div class="flex flex-wrap items-center gap-2">
        <form class="flex items-center gap-2" @submit.prevent="page = 1; load()">
          <div class="relative w-56">
            <Search class="pointer-events-none absolute top-1/2 left-3 h-3.5 w-3.5 -translate-y-1/2 text-[var(--mx-ink-muted)]" />
            <input v-model="search" class="ui-input !pl-8.5" placeholder="搜索卡密 / 备注" />
          </div>
          <button type="submit" class="ui-btn ui-btn-secondary">搜索</button>
        </form>
        <button type="button" class="ui-btn ui-btn-secondary" @click="exportTxt">
          <Download class="h-3.5 w-3.5" /> 导出 TXT
        </button>
      </div>
    </div>

    <section class="ui-card overflow-hidden">
      <UiEmpty v-if="items.length === 0" title="暂无名下卡密" description="前往「制卡中心」即可快速生成卡密" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th class="w-10">
                <input type="checkbox" class="ui-checkbox" :checked="allSelected" @change="toggleAll" />
              </th>
              <th>卡密</th>
              <th>应用 / 卡种</th>
              <th>状态</th>
              <th>剩余时长</th>
              <th class="text-right">创建时间</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="c in items" :key="c.id" :class="selected.includes(c.id) ? 'bg-[var(--mx-accent-wash)]/50' : ''">
              <td>
                <input v-model="selected" type="checkbox" :value="c.id" class="ui-checkbox" />
              </td>
              <td class="whitespace-nowrap">
                <div class="flex items-center gap-1">
                  <span class="font-mono text-xs font-medium text-[var(--mx-ink)]">{{ c.card_key }}</span>
                  <UiCopyBtn :text="c.card_key" toast="已复制卡密" size="xs" />
                </div>
              </td>
              <td class="whitespace-nowrap text-xs">
                <span class="rounded bg-[var(--mx-rail)] px-1.5 py-0.5 font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ c.app_id }}</span>
                <span class="ml-1.5 text-[var(--mx-ink-secondary)]">{{ c.card_type }}</span>
              </td>
              <td class="whitespace-nowrap">
                <UiBadge :tone="CARD_STATUS_META[c.display_status]?.tone ?? 'zinc'">
                  {{ CARD_STATUS_META[c.display_status]?.label ?? c.display_status }}
                </UiBadge>
              </td>
              <td class="whitespace-nowrap font-mono text-xs">
                {{ c.status === 'unused' ? fmtDuration(c.duration_seconds) : fmtDuration(c.remaining_seconds) }}
              </td>
              <td class="whitespace-nowrap text-right font-mono text-xs text-[var(--mx-ink-muted)]">{{ fmtTime(c.created_at) }}</td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="page" :page-size="20" :total="total" @change="(p) => { page = p; load(); }" />
    </section>

    <!-- 居中悬浮批量操作胶囊栏 -->
    <Transition name="fade">
      <div
        v-if="selected.length > 0"
        class="fixed bottom-5 left-1/2 z-30 flex max-w-[calc(100vw-2rem)] -translate-x-1/2 items-center gap-1.5 overflow-x-auto rounded-full border border-white/10 bg-[#14161B] px-4 py-2 text-xs text-white shadow-2xl dark:border-white/15 dark:bg-[#1C1F26]"
      >
        <span class="flex items-center gap-1.5 pr-1 font-medium whitespace-nowrap">
          <span class="h-1.5 w-1.5 rounded-full bg-[#4F7DF3]" />
          已选 <strong class="font-mono">{{ selected.length }}</strong> 张
        </span>
        <span class="h-3.5 w-px bg-white/15" />
        <button v-if="caps.has('unbind')" type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="runBatch('unbind_all')">解绑</button>
        <button v-if="caps.has('freeze')" type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="runBatch('freeze')">冻结</button>
        <button v-if="caps.has('freeze')" type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="runBatch('unfreeze')">解冻</button>
        <button v-if="caps.has('ban')" type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="runBatch('ban')">封禁</button>
        <button v-if="caps.has('ban')" type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="runBatch('unban')">解封</button>
        <button v-if="caps.has('delete_unused')" type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap text-[#FB7185] hover:bg-rose-500/20 cursor-pointer" @click="runBatch('delete')">删除未用卡</button>
        <button type="button" class="ml-0.5 flex h-6 w-6 shrink-0 items-center justify-center rounded-full text-white/60 hover:bg-white/10 hover:text-white cursor-pointer" @click="selected = []">
          <X class="h-3.5 w-3.5" />
        </button>
      </div>
    </Transition>
  </div>
</template>

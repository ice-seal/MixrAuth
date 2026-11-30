<script setup lang="ts">
import { computed, onMounted, ref, watch } from 'vue';
import { RefreshCw, LogOut, Search, Radio, KeyRound, Clock, Sparkles } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';
import UiEmpty from '@/ui/UiEmpty.vue';
import UiPagination from '@/ui/UiPagination.vue';

const store = useAppStore();
const items = ref<any[]>([]);
const loading = ref(false);
const total = ref(0);
const page = ref(1);
const search = ref('');

async function load() {
  loading.value = true;
  try {
    const qs = new URLSearchParams({ page: String(page.value), pageSize: '20' });
    if (store.activeAppId) qs.set('app_id', store.activeAppId);
    if (search.value.trim()) qs.set('q', search.value.trim());
    const res = await adminApi.get<{ total: number; items: any[] }>(`/sessions?${qs}`);
    total.value = res.total;
    items.value = res.items;
  } finally {
    loading.value = false;
  }
}

watch(() => store.activeAppId, () => { page.value = 1; load(); });
onMounted(load);

const pageCardCount = computed(() => items.value.filter((s) => !s.is_trial).length);
const pageTrialCount = computed(() => items.value.filter((s) => s.is_trial).length);

async function kick(tokenHash: string) {
  await adminApi.post(`/sessions/${encodeURIComponent(tokenHash)}/kick`);
  notify.success('已标记踢下线，客户端下次心跳立即生效');
  await load();
}

async function kickAll() {
  if (!store.activeAppId) return;
  if (!(await confirmAction({ title: '全部踢下线', message: `将下线应用 ${store.activeAppId} 当前全部在线会话。`, confirmText: '全部下线', danger: true }))) return;
  const res = await adminApi.post<{ kicked: number }>(`/apps/${encodeURIComponent(store.activeAppId)}/sessions/kick-all`);
  notify.success(`已踢下线 ${res.kicked} 个会话`);
  await load();
}
</script>

<template>
  <div class="space-y-5">
    <!-- Zone 1: 页头（统一 34px 控件基线） -->
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">在线会话</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">SQLite 持久化会话 · 服务端重启不断线，心跳实时同步</p>
      </div>
      <div class="flex flex-wrap items-center gap-2">
        <form class="flex items-center gap-2" @submit.prevent="page = 1; load()">
          <div class="relative w-56">
            <Search class="pointer-events-none absolute top-1/2 left-3 h-3.5 w-3.5 -translate-y-1/2 text-[var(--mx-ink-muted)]" />
            <input v-model="search" class="ui-input !pl-8.5" placeholder="卡密 / 设备码 / IP" />
          </div>
        </form>
        <button type="button" class="ui-btn ui-btn-secondary" :disabled="loading" @click="load">
          <RefreshCw class="h-3.5 w-3.5" :class="loading ? 'animate-spin' : ''" /> 刷新
        </button>
        <button
          v-if="store.canWrite && store.activeAppId && total > 0"
          type="button"
          class="ui-btn ui-btn-danger"
          @click="kickAll"
        >
          全部下线
        </button>
      </div>
    </div>

    <!-- Zone 2: 统一 104px 4 列遥测指标带 -->
    <div class="ui-kpi-strip grid divide-y divide-[var(--mx-border-subtle)] sm:grid-cols-2 lg:grid-cols-4 lg:divide-x lg:divide-y-0">
      <div class="ui-kpi-cell">
        <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
          <span class="flex items-center gap-1.5">
            <span class="h-1.5 w-1.5 animate-pulse rounded-full bg-[#15803D] dark:bg-[#34D399]" />
            当前在线会话
          </span>
          <Radio class="h-4 w-4 text-[#15803D] dark:text-[#34D399]" />
        </div>
        <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em]">{{ total }}</p>
        <p class="truncate text-xs text-[var(--mx-ink-muted)]">当前应用活跃设备总数</p>
      </div>

      <div class="ui-kpi-cell">
        <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
          <span>正式卡密会话</span>
          <KeyRound class="h-4 w-4 text-[var(--mx-ink-muted)]" />
        </div>
        <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em]">{{ pageCardCount }}</p>
        <p class="truncate text-xs text-[var(--mx-ink-muted)]">当前页已授权正式卡</p>
      </div>

      <div class="ui-kpi-cell">
        <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
          <span>免费试用会话</span>
          <Sparkles class="h-4 w-4 text-[var(--mx-ink-muted)]" />
        </div>
        <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em]">{{ pageTrialCount }}</p>
        <p class="truncate text-xs text-[var(--mx-ink-muted)]">当前页免费试用设备</p>
      </div>

      <div class="ui-kpi-cell">
        <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
          <span>应用心跳周期</span>
          <Clock class="h-4 w-4 text-[var(--mx-ink-muted)]" />
        </div>
        <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em]">
          {{ store.activeApp?.heartbeat_interval ?? 30 }}s
        </p>
        <p class="truncate text-xs text-[var(--mx-ink-muted)]">客户端支持热切换心跳间隔</p>
      </div>
    </div>

    <!-- Zone 3: 实时在线设备表（40/46/44px） -->
    <div class="ui-card overflow-hidden">
      <div class="ui-card-header">
        <h2 class="ui-card-title">实时在线设备</h2>
        <span class="font-mono text-xs text-[var(--mx-ink-muted)]">{{ total }} 个在线会话</span>
      </div>

      <UiEmpty v-if="items.length === 0 && !loading" title="当前无在线设备" description="客户端调用 mixrauth_login 或 mixrauth_trial 后将实时显示在此" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>卡密 / 试用</th>
              <th>设备码 (HWID)</th>
              <th>版本</th>
              <th>IP 地址</th>
              <th>最近心跳</th>
              <th class="ui-sticky-col text-right">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="s in items" :key="s.token_hash">
              <td class="whitespace-nowrap">
                <UiBadge v-if="s.is_trial" tone="blue">免费试用</UiBadge>
                <div v-else class="flex items-center gap-1">
                  <span class="font-mono text-xs font-medium text-[var(--mx-ink)]">{{ s.card_key }}</span>
                  <UiCopyBtn :text="s.card_key" toast="已复制卡密" size="xs" />
                </div>
              </td>
              <td class="whitespace-nowrap">
                <div class="flex items-center gap-1">
                  <span class="max-w-[220px] truncate font-mono text-xs text-[var(--mx-ink-secondary)]" :title="s.hwid">{{ s.hwid }}</span>
                  <UiCopyBtn :text="s.hwid" toast="已复制设备码" size="xs" />
                </div>
              </td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ s.version || '—' }}</td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ s.ip || '—' }}</td>
              <td class="whitespace-nowrap">
                <span class="inline-flex items-center gap-1.5 font-mono text-xs text-[var(--mx-ink-secondary)]">
                  <span class="h-1.5 w-1.5 rounded-full bg-[#15803D] dark:bg-[#34D399]" />
                  {{ fmtTime(s.last_seen_at) }}
                </span>
              </td>
              <td class="ui-sticky-col whitespace-nowrap text-right">
                <button
                  v-if="store.canWrite"
                  type="button"
                  class="ui-btn ui-btn-danger-soft ui-btn-sm"
                  @click="kick(s.token_hash)"
                >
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

<script setup lang="ts">
import { onMounted, ref } from 'vue';
import { Wallet, KeyRound, PlusCircle, Users, Megaphone } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { fmtTime, fmtYuan } from '@/lib/format';

const data = ref<any>(null);

onMounted(async () => {
  data.value = await agentApi.get('/dashboard');
});
</script>

<template>
  <div v-if="data" class="space-y-6">
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">代理工作台</h1>
        <p class="text-xs text-zinc-500">L{{ data.level }} 级代理 · 实时统计名下及下级业绩</p>
      </div>
      <RouterLink to="/agent/make" class="ui-btn ui-btn-primary text-xs">
        <PlusCircle class="h-4 w-4" /> 前往制卡
      </RouterLink>
    </div>

    <div class="grid gap-3 sm:grid-cols-2 lg:grid-cols-4">
      <div class="ui-card p-4">
        <div class="flex items-center justify-between text-xs text-zinc-500"><span>当前可用余额</span><Wallet class="h-4 w-4 text-emerald-500" /></div>
        <p class="mt-2 font-mono text-2xl font-semibold text-emerald-600 dark:text-emerald-400">{{ fmtYuan(data.balance) }}</p>
      </div>
      <div class="ui-card p-4">
        <div class="flex items-center justify-between text-xs text-zinc-500"><span>今日制卡</span><PlusCircle class="h-4 w-4 text-zinc-400" /></div>
        <p class="mt-2 font-mono text-2xl font-semibold">{{ data.today_cards }}</p>
      </div>
      <div class="ui-card p-4">
        <div class="flex items-center justify-between text-xs text-zinc-500"><span>名下总卡密</span><KeyRound class="h-4 w-4 text-zinc-400" /></div>
        <p class="mt-2 font-mono text-2xl font-semibold">{{ data.total_cards }}</p>
        <p class="mt-1 text-[11px] text-zinc-400">未用 {{ data.unused_cards }} · 激活 {{ data.active_cards }}</p>
      </div>
      <div class="ui-card p-4">
        <div class="flex items-center justify-between text-xs text-zinc-500"><span>直属下级代理</span><Users class="h-4 w-4 text-zinc-400" /></div>
        <p class="mt-2 font-mono text-2xl font-semibold">{{ data.sub_agent_count }} / {{ data.max_sub_agents }}</p>
      </div>
    </div>

    <div v-if="data.notices?.length" class="ui-card overflow-hidden">
      <div class="flex items-center gap-2 border-b border-zinc-100 px-5 py-3 text-sm font-semibold dark:border-zinc-800/80">
        <Megaphone class="h-4 w-4 text-amber-500" /> 平台代理公告
      </div>
      <div class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
        <div v-for="n in data.notices" :key="n.id" class="px-5 py-3.5 text-xs">
          <div class="flex items-center justify-between">
            <span class="text-sm font-semibold">{{ n.title }}</span>
            <span class="font-mono text-zinc-400">{{ fmtTime(n.created_at) }}</span>
          </div>
          <p class="mt-1 whitespace-pre-line text-zinc-600 dark:text-zinc-400">{{ n.content }}</p>
        </div>
      </div>
    </div>
  </div>
</template>

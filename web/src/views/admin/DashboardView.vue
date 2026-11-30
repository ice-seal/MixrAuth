<script setup lang="ts">
import { computed, onMounted, ref, watch } from 'vue';
import { Activity, KeyRound, Radio, ShieldAlert, Users, Copy, RefreshCw } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { buildCppSnippet, copyText, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import UiBadge from '@/ui/UiBadge.vue';

const store = useAppStore();
const loading = ref(false);
const data = ref<{
  version: string;
  totals: {
    apps: number;
    cards: number;
    active: number;
    unused: number;
    expired: number;
    banned: number;
    frozen: number;
    online: number;
    today_activations: number;
    agents: number;
    risk_today: number;
  };
  trend: Array<{ date: string; activations: number; logins: number }>;
  recent_logs: Array<{ id: number; action: string; app_id: string | null; card_key: string | null; ip: string | null; operator_name: string; created_at: number }>;
} | null>(null);

async function load() {
  loading.value = true;
  try {
    const q = store.activeAppId ? `?app_id=${encodeURIComponent(store.activeAppId)}` : '';
    data.value = await adminApi.get(`/dashboard${q}`);
  } finally {
    loading.value = false;
  }
}

watch(() => store.activeAppId, () => load());
onMounted(load);

const maxTrend = computed(() => {
  if (!data.value) return 1;
  return Math.max(1, ...data.value.trend.map((t) => Math.max(t.activations, t.logins)));
});

const statusSegments = computed(() => {
  const t = data.value?.totals;
  if (!t || t.cards === 0) return [];
  return [
    { label: '使用中', value: t.active, cls: 'bg-emerald-500' },
    { label: '未使用', value: t.unused, cls: 'bg-zinc-400 dark:bg-zinc-600' },
    { label: '已到期', value: t.expired, cls: 'bg-amber-400' },
    { label: '已冻结', value: t.frozen, cls: 'bg-sky-500' },
    { label: '已封禁', value: t.banned, cls: 'bg-rose-500' },
  ].filter((s) => s.value > 0);
});

const sdkSnippet = computed(() => {
  const app = store.activeApp;
  if (!app) return '';
  return buildCppSnippet(store.siteUrl || window.location.origin, app.app_id, app.sign_pub);
});
</script>

<template>
  <div class="space-y-6">
    <div class="flex items-center justify-between">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">概览</h1>
        <p class="text-xs text-zinc-500">
          当前应用：<span class="font-medium text-zinc-700 dark:text-zinc-300">{{ store.activeApp?.name || '全部应用' }}</span>
        </p>
      </div>
      <button class="ui-btn ui-btn-secondary !px-3 !py-1.5 text-xs" :disabled="loading" @click="load">
        <RefreshCw class="h-3.5 w-3.5" :class="loading ? 'animate-spin' : ''" /> 刷新
      </button>
    </div>

    <!-- 5 张极简核心指标卡 -->
    <div v-if="data" class="grid gap-3 sm:grid-cols-2 lg:grid-cols-5">
      <div class="ui-card p-4">
        <div class="flex items-center justify-between text-xs text-zinc-500">
          <span>当前在线</span>
          <Radio class="h-4 w-4 text-emerald-500" />
        </div>
        <p class="mt-2 font-mono text-2xl font-semibold">{{ data.totals.online }}</p>
        <p class="mt-1 text-[11px] text-zinc-400">SQLite 持久化会话</p>
      </div>
      <div class="ui-card p-4">
        <div class="flex items-center justify-between text-xs text-zinc-500">
          <span>今日激活</span>
          <Activity class="h-4 w-4 text-zinc-400" />
        </div>
        <p class="mt-2 font-mono text-2xl font-semibold">{{ data.totals.today_activations }}</p>
        <p class="mt-1 text-[11px] text-zinc-400">有效卡 {{ data.totals.active }} 张</p>
      </div>
      <div class="ui-card p-4">
        <div class="flex items-center justify-between text-xs text-zinc-500">
          <span>卡密总数</span>
          <KeyRound class="h-4 w-4 text-zinc-400" />
        </div>
        <p class="mt-2 font-mono text-2xl font-semibold">{{ data.totals.cards }}</p>
        <p class="mt-1 text-[11px] text-zinc-400">未用 {{ data.totals.unused }} · 封禁 {{ data.totals.banned }}</p>
      </div>
      <div class="ui-card p-4">
        <div class="flex items-center justify-between text-xs text-zinc-500">
          <span>代理总数</span>
          <Users class="h-4 w-4 text-zinc-400" />
        </div>
        <p class="mt-2 font-mono text-2xl font-semibold">{{ data.totals.agents }}</p>
        <p class="mt-1 text-[11px] text-zinc-400">全平台 {{ data.totals.apps }} 个应用</p>
      </div>
      <div class="ui-card p-4">
        <div class="flex items-center justify-between text-xs text-zinc-500">
          <span>今日风控</span>
          <ShieldAlert class="h-4 w-4" :class="data.totals.risk_today > 0 ? 'text-rose-500' : 'text-zinc-400'" />
        </div>
        <p class="mt-2 font-mono text-2xl font-semibold" :class="data.totals.risk_today > 0 ? 'text-rose-600 dark:text-rose-400' : ''">
          {{ data.totals.risk_today }}
        </p>
        <p class="mt-1 text-[11px] text-zinc-400">调试/篡改/黑名单拦截</p>
      </div>
    </div>

    <!-- 趋势图 + SDK 快速接入 -->
    <div v-if="data" class="grid gap-4 lg:grid-cols-12">
      <!-- 7 日趋势 -->
      <div class="ui-card p-5 lg:col-span-7">
        <div class="flex items-center justify-between">
          <div>
            <h2 class="text-sm font-semibold">近 7 日活跃趋势</h2>
            <p class="text-xs text-zinc-500">每日卡密登录与新激活对比</p>
          </div>
          <div class="flex items-center gap-3 text-xs text-zinc-500">
            <span class="flex items-center gap-1.5"><span class="h-2.5 w-2.5 rounded-xs bg-zinc-900 dark:bg-zinc-100" /> 登录</span>
            <span class="flex items-center gap-1.5"><span class="h-2.5 w-2.5 rounded-xs bg-emerald-500" /> 激活</span>
          </div>
        </div>
        <div class="mt-5 grid h-40 grid-cols-7 items-end gap-2">
          <div v-for="d in data.trend" :key="d.date" class="flex h-full flex-col items-center justify-end gap-1.5">
            <div class="flex h-32 w-full items-end justify-center gap-1">
              <div
                class="w-3 rounded-t bg-zinc-900/90 transition-all dark:bg-zinc-100/90"
                :style="{ height: `${Math.max(4, Math.round((d.logins / maxTrend) * 100))}%` }"
                :title="`登录 ${d.logins}`"
              />
              <div
                class="w-3 rounded-t bg-emerald-500 transition-all"
                :style="{ height: `${Math.max(4, Math.round((d.activations / maxTrend) * 100))}%` }"
                :title="`激活 ${d.activations}`"
              />
            </div>
            <span class="font-mono text-[11px] text-zinc-400">{{ d.date }}</span>
          </div>
        </div>

        <!-- 状态占比条 -->
        <div v-if="statusSegments.length > 0" class="mt-5 border-t border-zinc-100 pt-4 dark:border-zinc-800/80">
          <div class="flex h-2 overflow-hidden rounded-full bg-zinc-100 dark:bg-zinc-800">
            <div
              v-for="s in statusSegments"
              :key="s.label"
              :class="s.cls"
              :style="{ width: `${(s.value / data.totals.cards) * 100}%` }"
            />
          </div>
          <div class="mt-2.5 flex flex-wrap gap-x-4 gap-y-1 text-xs text-zinc-500">
            <span v-for="s in statusSegments" :key="s.label" class="flex items-center gap-1.5">
              <span class="h-2 w-2 rounded-full" :class="s.cls" />
              {{ s.label }} <strong class="font-mono text-zinc-700 dark:text-zinc-300">{{ s.value }}</strong>
            </span>
          </div>
        </div>
      </div>

      <!-- C++ SDK 快速对接 -->
      <div class="ui-card flex flex-col justify-between p-5 lg:col-span-5">
        <div>
          <div class="flex items-center justify-between">
            <div>
              <h2 class="text-sm font-semibold">C++ SDK 快速对接</h2>
              <p class="text-xs text-zinc-500">按应用独立 ECDSA P-256 验签，零握手</p>
            </div>
            <button
              v-if="sdkSnippet"
              class="ui-btn ui-btn-secondary !px-2.5 !py-1 text-xs"
              @click="copyText(sdkSnippet, '已复制 C++ 配置代码')"
            >
              <Copy class="h-3.5 w-3.5" /> 复制
            </button>
          </div>
          <pre
            v-if="sdkSnippet"
            class="mt-3 overflow-x-auto rounded-xl border border-zinc-200 bg-zinc-950 p-3.5 font-mono text-[11px] leading-relaxed text-zinc-100 dark:border-zinc-800"
          >{{ sdkSnippet }}</pre>
        </div>
        <div class="mt-4 flex items-center justify-between border-t border-zinc-100 pt-3 text-xs text-zinc-500 dark:border-zinc-800/80">
          <span>{{ store.brandName }} v{{ data.version }}</span>
          <RouterLink to="/apps" class="font-medium text-zinc-900 hover:underline dark:text-zinc-200">管理应用与密钥轮换 →</RouterLink>
        </div>
      </div>
    </div>

    <!-- 最近动态 -->
    <div v-if="data" class="ui-card overflow-hidden">
      <div class="flex items-center justify-between border-b border-zinc-100 px-5 py-3.5 dark:border-zinc-800/80">
        <h2 class="text-sm font-semibold">最近活动</h2>
        <RouterLink to="/security" class="text-xs text-zinc-500 hover:text-zinc-900 dark:hover:text-zinc-200">查看全部日志 →</RouterLink>
      </div>
      <div class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
        <div
          v-for="l in data.recent_logs"
          :key="l.id"
          class="flex flex-wrap items-center justify-between gap-2 px-5 py-2.5 text-xs"
        >
          <div class="flex items-center gap-2.5">
            <UiBadge tone="zinc">{{ l.action }}</UiBadge>
            <span v-if="l.card_key" class="font-mono text-zinc-700 dark:text-zinc-300">{{ l.card_key }}</span>
            <span v-else-if="l.operator_name" class="text-zinc-600 dark:text-zinc-400">{{ l.operator_name }}</span>
          </div>
          <div class="flex items-center gap-3 font-mono text-zinc-400">
            <span>{{ l.ip || '—' }}</span>
            <span>{{ fmtTime(l.created_at) }}</span>
          </div>
        </div>
        <div v-if="data.recent_logs.length === 0" class="py-8 text-center text-xs text-zinc-400">暂无活动记录</div>
      </div>
    </div>
  </div>
</template>

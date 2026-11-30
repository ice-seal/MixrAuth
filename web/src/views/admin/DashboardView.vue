<script setup lang="ts">
import { computed, onMounted, ref, watch } from 'vue';
import { Activity, KeyRound, Radio, ShieldAlert, Users, RefreshCw, Plus, ArrowRight } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { buildCppSnippet, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import UiBadge from '@/ui/UiBadge.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';
import UiEmpty from '@/ui/UiEmpty.vue';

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
  recent_logs: Array<{
    id: number;
    action: string;
    app_id: string | null;
    card_key: string | null;
    ip: string | null;
    operator_name: string;
    created_at: number;
  }>;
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
    { label: '使用中', value: t.active, cls: 'bg-[#2F5FD0] dark:bg-[#4F7DF3]' },
    { label: '未使用', value: t.unused, cls: 'bg-[#9CA3AF] dark:bg-[#4B5563]' },
    { label: '已到期', value: t.expired, cls: 'bg-[#D97706] dark:bg-[#FBBF24]' },
    { label: '已冻结', value: t.frozen, cls: 'bg-[#0284C7] dark:bg-[#38BDF8]' },
    { label: '已封禁', value: t.banned, cls: 'bg-[#BE123C] dark:bg-[#FB7185]' },
  ].filter((s) => s.value > 0);
});

const sdkSnippet = computed(() => {
  const app = store.activeApp;
  if (!app) return '';
  return buildCppSnippet(store.siteUrl || window.location.origin, app.app_id, app.sign_pub);
});

function actionTone(action: string): 'emerald' | 'amber' | 'rose' | 'blue' | 'cobalt' | 'zinc' {
  if (action.includes('ban') || action.includes('risk') || action.includes('report') || action.includes('kick')) return 'rose';
  if (action.includes('freeze')) return 'blue';
  if (action.includes('login') || action.includes('activate')) return 'emerald';
  if (action.includes('create') || action.includes('generate')) return 'cobalt';
  if (action.includes('unbind')) return 'amber';
  return 'zinc';
}
</script>

<template>
  <div class="space-y-5">
    <!-- Zone 1: 页头（统一 34px 控件基线） -->
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">概览</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">
          当前应用：<span class="font-medium text-[var(--mx-ink)]">{{ store.activeApp?.name || '全部应用' }}</span>
          <span v-if="store.activeApp" class="ml-1 font-mono text-[var(--mx-ink-muted)]">({{ store.activeApp.app_id }})</span>
        </p>
      </div>
      <div class="flex items-center gap-2">
        <button type="button" class="ui-btn ui-btn-secondary" :disabled="loading" @click="load">
          <RefreshCw class="h-3.5 w-3.5" :class="loading ? 'animate-spin' : ''" /> 刷新
        </button>
        <RouterLink v-if="store.canWrite" to="/cards" class="ui-btn ui-btn-primary">
          <Plus class="h-3.5 w-3.5" /> 管理卡密
        </RouterLink>
      </div>
    </div>

    <!-- 无应用引导态 -->
    <div v-if="store.apps.length === 0 && !loading" class="ui-card">
      <UiEmpty title="尚未创建应用" description="先创建一个应用以生成独立的 ECDSA P-256 验签密钥与默认卡种。">
        <RouterLink to="/apps" class="ui-btn ui-btn-primary">
          <Plus class="h-3.5 w-3.5" /> 前往创建应用
        </RouterLink>
      </UiEmpty>
    </div>

    <!-- 首次加载等高骨架屏（防止页面塌陷抖动） -->
    <template v-else-if="!data">
      <div class="ui-kpi-strip grid divide-y divide-[var(--mx-border-subtle)] sm:grid-cols-2 sm:divide-y-0 lg:grid-cols-5 lg:divide-x">
        <div v-for="i in 5" :key="i" class="ui-kpi-cell">
          <div class="ui-skeleton h-3.5 w-20" />
          <div class="ui-skeleton h-7 w-16" />
          <div class="ui-skeleton h-3 w-28" />
        </div>
      </div>
      <div class="grid items-stretch gap-4 lg:grid-cols-12">
        <div class="ui-card h-[340px] lg:col-span-8 p-5">
          <div class="ui-skeleton h-full w-full" />
        </div>
        <div class="ui-card h-[340px] lg:col-span-4 p-5">
          <div class="ui-skeleton h-full w-full" />
        </div>
      </div>
    </template>

    <template v-else>
      <!-- Zone 2: 统一 104px 5 列发丝分割指标带（严格 3 行结构） -->
      <div class="ui-kpi-strip grid divide-y divide-[var(--mx-border-subtle)] sm:grid-cols-2 lg:grid-cols-5 lg:divide-x lg:divide-y-0">
        <div class="ui-kpi-cell">
          <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
            <span class="flex items-center gap-1.5">
              <span class="h-1.5 w-1.5 animate-pulse rounded-full bg-[#15803D] dark:bg-[#34D399]" />
              当前在线
            </span>
            <Radio class="h-4 w-4 text-[#15803D] dark:text-[#34D399]" />
          </div>
          <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em] text-[var(--mx-ink)]">
            {{ data.totals.online }}
          </p>
          <p class="truncate text-xs text-[var(--mx-ink-muted)]">SQLite 持久化会话</p>
        </div>

        <div class="ui-kpi-cell">
          <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
            <span>今日激活</span>
            <Activity class="h-4 w-4 text-[var(--mx-ink-muted)]" />
          </div>
          <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em] text-[var(--mx-ink)]">
            {{ data.totals.today_activations }}
          </p>
          <p class="truncate text-xs text-[var(--mx-ink-muted)]">有效使用中 {{ data.totals.active }} 张</p>
        </div>

        <div class="ui-kpi-cell">
          <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
            <span>卡密总数</span>
            <KeyRound class="h-4 w-4 text-[var(--mx-ink-muted)]" />
          </div>
          <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em] text-[var(--mx-ink)]">
            {{ data.totals.cards }}
          </p>
          <p class="truncate text-xs text-[var(--mx-ink-muted)]">未用 {{ data.totals.unused }} · 封禁 {{ data.totals.banned }}</p>
        </div>

        <div class="ui-kpi-cell">
          <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
            <span>代理总数</span>
            <Users class="h-4 w-4 text-[var(--mx-ink-muted)]" />
          </div>
          <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em] text-[var(--mx-ink)]">
            {{ data.totals.agents }}
          </p>
          <p class="truncate text-xs text-[var(--mx-ink-muted)]">全平台 {{ data.totals.apps }} 个应用</p>
        </div>

        <div class="ui-kpi-cell">
          <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
            <span>今日风控</span>
            <ShieldAlert
              class="h-4 w-4"
              :class="data.totals.risk_today > 0 ? 'text-[#BE123C] dark:text-[#FB7185]' : 'text-[var(--mx-ink-muted)]'"
            />
          </div>
          <p
            class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em]"
            :class="data.totals.risk_today > 0 ? 'text-[#BE123C] dark:text-[#FB7185]' : 'text-[var(--mx-ink)]'"
          >
            {{ data.totals.risk_today }}
          </p>
          <p class="truncate text-xs text-[var(--mx-ink-muted)]">调试与黑名单拦截</p>
        </div>
      </div>

      <!-- Zone 3: 等高 8:4 Bento 栅格（48px 顶栏 + flex-1 主体 + 44px 底栏严格像素齐平） -->
      <div class="grid items-stretch gap-4 lg:grid-cols-12">
        <!-- 左侧 8 列：7 日趋势 + 状态占比 -->
        <section class="ui-card flex flex-col lg:col-span-8">
          <div class="ui-card-header">
            <div class="min-w-0">
              <h2 class="ui-card-title">近 7 日活跃趋势</h2>
            </div>
            <div class="flex items-center gap-4 text-xs text-[var(--mx-ink-secondary)]">
              <span class="inline-flex items-center gap-1.5 whitespace-nowrap">
                <span class="h-2 w-2 rounded-[2px] bg-[var(--mx-accent)]" /> 登录
              </span>
              <span class="inline-flex items-center gap-1.5 whitespace-nowrap">
                <span class="h-2 w-2 rounded-[2px] bg-[#15803D] dark:bg-[#34D399]" /> 新增激活
              </span>
            </div>
          </div>

          <div class="ui-card-body flex flex-1 flex-col justify-between gap-5">
            <div class="grid h-44 grid-cols-7 items-end gap-2 pt-2">
              <div v-for="d in data.trend" :key="d.date" class="flex h-full flex-col items-center justify-end gap-2">
                <div class="flex h-36 w-full items-end justify-center gap-1.5">
                  <div
                    class="w-3 rounded-t-[3px] bg-[var(--mx-accent)] transition-all duration-300"
                    :style="{ height: `${Math.max(4, Math.round((d.logins / maxTrend) * 100))}%` }"
                    :title="`${d.date} 登录 ${d.logins}`"
                  />
                  <div
                    class="w-3 rounded-t-[3px] bg-[#15803D] transition-all duration-300 dark:bg-[#34D399]"
                    :style="{ height: `${Math.max(4, Math.round((d.activations / maxTrend) * 100))}%` }"
                    :title="`${d.date} 激活 ${d.activations}`"
                  />
                </div>
                <span class="font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ d.date }}</span>
              </div>
            </div>

            <div v-if="statusSegments.length > 0" class="space-y-2">
              <div class="flex h-1.5 overflow-hidden rounded-full bg-[var(--mx-rail)]">
                <div
                  v-for="s in statusSegments"
                  :key="s.label"
                  :class="s.cls"
                  :style="{ width: `${(s.value / data.totals.cards) * 100}%` }"
                />
              </div>
            </div>
          </div>

          <div class="ui-card-footer flex-wrap text-xs text-[var(--mx-ink-secondary)]">
            <div v-if="statusSegments.length > 0" class="flex flex-wrap items-center gap-x-4 gap-y-1">
              <span v-for="s in statusSegments" :key="s.label" class="inline-flex items-center gap-1.5 whitespace-nowrap">
                <span class="h-1.5 w-1.5 rounded-full" :class="s.cls" />
                <span>{{ s.label }}</span>
                <strong class="font-mono font-medium text-[var(--mx-ink)]">{{ s.value }}</strong>
              </span>
            </div>
            <span v-else class="text-[var(--mx-ink-muted)]">暂无卡密分布数据</span>
            <span class="font-mono text-[11px] text-[var(--mx-ink-muted)]">总计 {{ data.totals.cards }} 张</span>
          </div>
        </section>

        <!-- 右侧 4 列：C SDK 快速对接 -->
        <section class="ui-card flex flex-col lg:col-span-4">
          <div class="ui-card-header">
            <div class="min-w-0">
              <h2 class="ui-card-title truncate">C SDK 快速对接</h2>
            </div>
            <UiCopyBtn
              v-if="sdkSnippet"
              :text="sdkSnippet"
              label="复制代码"
              toast="已复制 C SDK 配置代码"
              variant="secondary"
              size="sm"
            />
          </div>

          <div class="ui-card-body flex flex-1 flex-col justify-between">
            <pre
              v-if="sdkSnippet"
              class="flex-1 overflow-x-auto rounded-[8px] border border-white/10 bg-[#0F1115] p-3.5 font-mono text-[11px] leading-[1.65] text-[#E5E7EB]"
            >{{ sdkSnippet }}</pre>
            <div v-else class="flex flex-1 items-center justify-center text-xs text-[var(--mx-ink-muted)]">
              选择应用后自动生成对接代码
            </div>
          </div>

          <div class="ui-card-footer text-xs">
            <UiCopyBtn
              v-if="store.activeApp"
              :text="store.activeApp.sign_pub"
              label="复制验签公钥"
              toast="已复制应用 ECDSA P-256 公钥"
              variant="secondary"
              size="sm"
            />
            <span v-else class="font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ store.brandName }} v{{ data.version }}</span>
            <RouterLink to="/cloud" class="inline-flex items-center gap-1 font-medium text-[var(--mx-accent)] hover:underline whitespace-nowrap">
              云端配置 <ArrowRight class="h-3.5 w-3.5" />
            </RouterLink>
          </div>
        </section>
      </div>

      <!-- Zone 4: 最近审计记录（40/46px 标准数据表） -->
      <section class="ui-card overflow-hidden">
        <div class="ui-card-header">
          <h2 class="ui-card-title">最近审计记录</h2>
          <RouterLink to="/security" class="inline-flex items-center gap-1 text-xs font-medium text-[var(--mx-accent)] hover:underline">
            查看全部日志 <ArrowRight class="h-3.5 w-3.5" />
          </RouterLink>
        </div>

        <UiEmpty v-if="data.recent_logs.length === 0" title="暂无活动记录" />
        <div v-else class="overflow-x-auto">
          <table class="ui-table">
            <thead>
              <tr>
                <th>操作类型</th>
                <th>关联应用</th>
                <th>卡密 / 目标</th>
                <th>操作者 / 来源 IP</th>
                <th class="text-right">时间</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="l in data.recent_logs" :key="l.id">
                <td class="whitespace-nowrap">
                  <UiBadge :tone="actionTone(l.action)">{{ l.action }}</UiBadge>
                </td>
                <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ l.app_id || '全局' }}</td>
                <td class="whitespace-nowrap font-mono text-xs">{{ l.card_key || '—' }}</td>
                <td class="whitespace-nowrap text-xs text-[var(--mx-ink-secondary)]">
                  <span>{{ l.operator_name || '客户端' }}</span>
                  <span v-if="l.ip" class="ml-2 font-mono text-[var(--mx-ink-muted)]">{{ l.ip }}</span>
                </td>
                <td class="whitespace-nowrap text-right font-mono text-xs text-[var(--mx-ink-muted)]">{{ fmtTime(l.created_at) }}</td>
              </tr>
            </tbody>
          </table>
        </div>
      </section>
    </template>
  </div>
</template>

<script setup lang="ts">
import { computed, onMounted, reactive, ref } from 'vue';
import { Wallet, KeyRound, PlusCircle, Users, Megaphone, Sparkles, ArrowRight } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { fmtDuration, fmtTime, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';

const store = useAppStore();
const data = ref<any>(null);
const cardTypes = ref<any[]>([]);
const recentLogs = ref<any[]>([]);
const quickForm = reactive({ card_type_id: 0, count: 10, note: '' });
const making = ref(false);
const generated = ref<string[]>([]);

async function load() {
  const [dash, cts, logs] = await Promise.all([
    agentApi.get<any>('/dashboard'),
    agentApi.get<any[]>('/card-types'),
    agentApi.get<{ items: any[] }>('/balance-logs?page=1&pageSize=5'),
  ]);
  data.value = dash;
  cardTypes.value = cts;
  recentLogs.value = logs.items ?? [];
  if (cts.length > 0 && !quickForm.card_type_id) {
    quickForm.card_type_id = cts[0].card_type_id;
  }
}

onMounted(load);

const selectedCt = computed(() => cardTypes.value.find((c) => c.card_type_id === quickForm.card_type_id));
const totalCost = computed(() => (selectedCt.value?.effective_price ?? 0) * Math.max(0, quickForm.count));
const balanceAfter = computed(() => (data.value?.balance ?? 0) - totalCost.value);

async function quickMake() {
  if (!selectedCt.value) return;
  if (balanceAfter.value < 0) return notify.error('当前可用余额不足');
  making.value = true;
  try {
    const res = await agentApi.post<{ cards: string[]; balance: number; total_cost: number }>('/cards/make', {
      card_type_id: quickForm.card_type_id,
      count: quickForm.count,
      note: quickForm.note.trim(),
    });
    generated.value = res.cards;
    if (store.agent) store.agent.balance = res.balance;
    notify.success(`成功制作 ${res.cards.length} 张卡密，实扣 ${fmtYuan(res.total_cost)}`);
    await load();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    making.value = false;
  }
}
</script>

<template>
  <div class="space-y-5">
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">代理工作台</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">
          L{{ data?.level ?? store.agent?.level ?? 1 }} 级代理 · 实时掌握余额、拿货成本与名下出卡动态
        </p>
      </div>
      <div class="flex items-center gap-2">
        <RouterLink to="/agent/balance-logs" class="ui-btn ui-btn-secondary">余额流水</RouterLink>
        <RouterLink to="/agent/make" class="ui-btn ui-btn-primary">
          <PlusCircle class="h-3.5 w-3.5" /> 前往制卡中心
        </RouterLink>
      </div>
    </div>

    <!-- 等高骨架屏 -->
    <template v-if="!data">
      <div class="ui-kpi-strip grid divide-y divide-[var(--mx-border-subtle)] sm:grid-cols-2 lg:grid-cols-4 lg:divide-x lg:divide-y-0">
        <div v-for="i in 4" :key="i" class="ui-kpi-cell">
          <div class="ui-skeleton h-3.5 w-20" />
          <div class="ui-skeleton h-7 w-24" />
          <div class="ui-skeleton h-3 w-28" />
        </div>
      </div>
    </template>

    <template v-else>
      <!-- 统一 104px 4 列指标带 -->
      <div class="ui-kpi-strip grid divide-y divide-[var(--mx-border-subtle)] sm:grid-cols-2 lg:grid-cols-4 lg:divide-x lg:divide-y-0">
        <div class="ui-kpi-cell">
          <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
            <span>当前可用余额</span>
            <Wallet class="h-4 w-4 text-[#15803D] dark:text-[#34D399]" />
          </div>
          <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em] text-[#15803D] dark:text-[#34D399]">
            {{ fmtYuan(data.balance) }}
          </p>
          <p class="truncate text-xs text-[var(--mx-ink-muted)]">支持即时制卡与下级 1:1 划转</p>
        </div>

        <div class="ui-kpi-cell">
          <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
            <span>今日制卡</span>
            <PlusCircle class="h-4 w-4 text-[var(--mx-ink-muted)]" />
          </div>
          <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em]">{{ data.today_cards }}</p>
          <p class="truncate text-xs text-[var(--mx-ink-muted)]">当日已生成卡密数</p>
        </div>

        <div class="ui-kpi-cell">
          <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
            <span>名下总卡密</span>
            <KeyRound class="h-4 w-4 text-[var(--mx-ink-muted)]" />
          </div>
          <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em]">{{ data.total_cards }}</p>
          <p class="truncate text-xs text-[var(--mx-ink-muted)]">未用 {{ data.unused_cards }} · 激活 {{ data.active_cards }}</p>
        </div>

        <div class="ui-kpi-cell">
          <div class="flex items-center justify-between text-xs text-[var(--mx-ink-secondary)]">
            <span>直属下级代理</span>
            <Users class="h-4 w-4 text-[var(--mx-ink-muted)]" />
          </div>
          <p class="font-mono text-[24px] font-semibold leading-none tracking-[-0.02em]">
            {{ data.sub_agent_count }} <span class="text-sm font-normal text-[var(--mx-ink-muted)]">/ {{ data.max_sub_agents }}</span>
          </p>
          <p class="truncate text-xs text-[var(--mx-ink-muted)]">支持独立定价与防倒挂校验</p>
        </div>
      </div>

      <!-- 等高 7:5 工作台双栏 -->
      <div class="grid items-stretch gap-4 lg:grid-cols-12">
        <!-- 左侧 7 列：快捷制卡计算器 -->
        <form class="ui-card flex flex-col lg:col-span-7" @submit.prevent="quickMake">
          <div class="ui-card-header">
            <h2 class="ui-card-title">快捷制卡计算器</h2>
            <UiBadge tone="cobalt">实时扣款</UiBadge>
          </div>

          <div class="ui-card-body flex-1 space-y-4">
            <div v-if="cardTypes.length === 0" class="py-10 text-center text-xs text-[var(--mx-ink-muted)]">
              暂未分配可制作卡种，请联系管理员或上级代理开通授权。
            </div>
            <template v-else>
              <div>
                <label class="ui-label">选择授权卡种</label>
                <select v-model.number="quickForm.card_type_id" class="ui-input">
                  <option v-for="ct in cardTypes" :key="ct.card_type_id" :value="ct.card_type_id">
                    [{{ ct.app_name }}] {{ ct.name }}（{{ fmtDuration(ct.duration_seconds) }}）· 拿货价 {{ fmtYuan(ct.effective_price) }}
                  </option>
                </select>
              </div>

              <div class="grid gap-4 sm:grid-cols-2">
                <div>
                  <label class="ui-label">制卡数量（1~200）</label>
                  <div class="flex items-center gap-2">
                    <input v-model.number="quickForm.count" type="number" min="1" max="200" class="ui-input !w-24 font-mono" />
                    <div class="flex items-center gap-1">
                      <button
                        v-for="q in [5, 10, 20, 50]"
                        :key="q"
                        type="button"
                        class="ui-btn ui-btn-sm font-mono"
                        :class="quickForm.count === q ? 'ui-btn-primary' : 'ui-btn-secondary'"
                        @click="quickForm.count = q"
                      >
                        {{ q }}
                      </button>
                    </div>
                  </div>
                </div>
                <div>
                  <label class="ui-label">批次备注（可选）</label>
                  <input v-model="quickForm.note" class="ui-input" placeholder="如：客户订单备注" />
                </div>
              </div>

              <!-- 实时成本核算框 -->
              <div class="rounded-[8px] border border-[var(--mx-border)] bg-[var(--mx-surface-subtle)] p-4 text-xs">
                <div class="flex flex-wrap items-center justify-between gap-2">
                  <span class="text-[var(--mx-ink-secondary)]">扣款核算公式</span>
                  <span class="font-mono text-[13px] text-[var(--mx-ink)]">
                    {{ fmtYuan(selectedCt?.effective_price) }} × {{ Math.max(0, quickForm.count) }} 张 =
                    <strong class="ml-1 text-[15px] text-[var(--mx-accent)]">{{ fmtYuan(totalCost) }}</strong>
                  </span>
                </div>
                <div class="mt-2 flex flex-wrap items-center justify-between gap-2 border-t border-[var(--mx-border-subtle)] pt-2">
                  <span class="font-mono text-[var(--mx-ink-muted)]">
                    当前 {{ fmtYuan(data.balance) }} → 预计剩余 {{ fmtYuan(balanceAfter) }}
                  </span>
                  <UiBadge :tone="balanceAfter >= 0 ? 'emerald' : 'rose'">
                    {{ balanceAfter >= 0 ? '余额充足' : '余额不足' }}
                  </UiBadge>
                </div>
              </div>

              <div v-if="generated.length > 0" class="space-y-2 rounded-[8px] border border-[#15803D]/25 bg-[#ECFDF5]/60 p-3 dark:border-emerald-400/25 dark:bg-emerald-500/10">
                <div class="flex items-center justify-between text-xs">
                  <span class="font-medium text-[#15803D] dark:text-[#34D399]">本次出卡成功（{{ generated.length }} 张）</span>
                  <UiCopyBtn :text="generated.join('\n')" label="复制全部" toast="已复制全部卡密" variant="secondary" size="sm" />
                </div>
                <textarea readonly rows="4" class="ui-input font-mono text-xs" :value="generated.join('\n')" />
              </div>
            </template>
          </div>

          <div class="ui-card-footer">
            <RouterLink to="/agent/make" class="inline-flex items-center gap-1 text-xs font-medium text-[var(--mx-accent)] hover:underline">
              完整制卡页 <ArrowRight class="h-3.5 w-3.5" />
            </RouterLink>
            <button
              v-if="cardTypes.length > 0"
              type="submit"
              class="ui-btn ui-btn-primary ui-btn-sm"
              :disabled="making || balanceAfter < 0"
            >
              <Sparkles class="h-3.5 w-3.5" /> {{ making ? '制卡中…' : '立即生成卡密' }}
            </button>
          </div>
        </form>

        <!-- 右侧 5 列：公告 + 最近余额变动 -->
        <div class="flex flex-col gap-4 lg:col-span-5">
          <section class="ui-card flex flex-1 flex-col overflow-hidden">
            <div class="ui-card-header">
              <div class="flex items-center gap-2">
                <Megaphone class="h-4 w-4 text-[#B45309] dark:text-[#FBBF24]" />
                <h2 class="ui-card-title">平台代理公告</h2>
              </div>
              <span class="font-mono text-xs text-[var(--mx-ink-muted)]">{{ data.notices?.length || 0 }} 条</span>
            </div>
            <div class="flex-1 divide-y divide-[var(--mx-border-subtle)]">
              <div v-for="n in data.notices ?? []" :key="n.id" class="px-5 py-3.5 text-xs">
                <div class="flex items-center justify-between gap-2">
                  <span class="truncate font-semibold text-[var(--mx-ink)]">{{ n.title }}</span>
                  <span class="shrink-0 font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ fmtTime(n.created_at) }}</span>
                </div>
                <p class="mt-1 whitespace-pre-line leading-relaxed text-[var(--mx-ink-secondary)]">{{ n.content }}</p>
              </div>
              <div v-if="!data.notices?.length" class="py-8 text-center text-xs text-[var(--mx-ink-muted)]">暂无平台公告</div>
            </div>
          </section>

          <section class="ui-card flex flex-1 flex-col overflow-hidden">
            <div class="ui-card-header">
              <h2 class="ui-card-title">最近余额变动</h2>
              <RouterLink to="/agent/balance-logs" class="inline-flex items-center gap-1 text-xs font-medium text-[var(--mx-accent)] hover:underline">
                全部流水 <ArrowRight class="h-3.5 w-3.5" />
              </RouterLink>
            </div>
            <div class="flex-1 divide-y divide-[var(--mx-border-subtle)]">
              <div v-for="l in recentLogs" :key="l.id" class="flex items-center justify-between gap-3 px-5 py-3 text-xs">
                <div class="min-w-0">
                  <p class="truncate font-medium text-[var(--mx-ink)]">{{ l.note || l.reason }}</p>
                  <p class="mt-0.5 font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ fmtTime(l.created_at) }} · 余额 {{ fmtYuan(l.balance_after) }}</p>
                </div>
                <span
                  class="shrink-0 font-mono font-semibold"
                  :class="l.delta >= 0 ? 'text-[#15803D] dark:text-[#34D399]' : 'text-[#BE123C] dark:text-[#FB7185]'"
                >
                  {{ l.delta >= 0 ? '+' : '' }}{{ fmtYuan(l.delta) }}
                </span>
              </div>
              <div v-if="recentLogs.length === 0" class="py-8 text-center text-xs text-[var(--mx-ink-muted)]">暂无流水记录</div>
            </div>
          </section>
        </div>
      </div>
    </template>
  </div>
</template>

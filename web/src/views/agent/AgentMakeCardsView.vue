<script setup lang="ts">
import { computed, onMounted, reactive, ref } from 'vue';
import { Sparkles } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { fmtDuration, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';
import UiEmpty from '@/ui/UiEmpty.vue';

const store = useAppStore();
const cardTypes = ref<any[]>([]);
const form = reactive({ card_type_id: 0, count: 10, note: '' });
const busy = ref(false);
const resultCards = ref<string[]>([]);

onMounted(async () => {
  cardTypes.value = await agentApi.get('/card-types');
  if (cardTypes.value.length > 0) form.card_type_id = cardTypes.value[0].card_type_id;
});

const selectedCt = computed(() => cardTypes.value.find((c) => c.card_type_id === form.card_type_id));
const totalCost = computed(() => (selectedCt.value?.effective_price ?? 0) * Math.max(0, form.count));
const balanceAfter = computed(() => (store.agent?.balance ?? 0) - totalCost.value);

async function make() {
  if (!selectedCt.value) return;
  if (balanceAfter.value < 0) return notify.error('当前余额不足');
  busy.value = true;
  try {
    const res = await agentApi.post<{ cards: string[]; balance: number; total_cost: number }>('/cards/make', {
      card_type_id: form.card_type_id,
      count: form.count,
      note: form.note.trim(),
    });
    resultCards.value = res.cards;
    if (store.agent) store.agent.balance = res.balance;
    notify.success(`成功制作 ${res.cards.length} 张卡密，实扣 ${fmtYuan(res.total_cost)}`);
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    busy.value = false;
  }
}
</script>

<template>
  <div class="max-w-3xl space-y-5">
    <div class="min-h-[40px]">
      <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">制卡中心</h1>
      <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">选择已授权卡种并按拿货价实时扣除余额出卡</p>
    </div>

    <div v-if="cardTypes.length === 0" class="ui-card">
      <UiEmpty title="暂未分配可制作卡种" description="请联系管理员或您的上级代理为您开通卡种授权" />
    </div>

    <form v-else class="ui-card" @submit.prevent="make">
      <div class="ui-card-header">
        <h2 class="ui-card-title">批量出卡配置</h2>
        <UiBadge tone="emerald"><span class="font-mono">当前余额 {{ fmtYuan(store.agent?.balance) }}</span></UiBadge>
      </div>

      <div class="ui-card-body space-y-4">
        <div>
          <label class="ui-label">选择授权卡种</label>
          <select v-model.number="form.card_type_id" class="ui-input">
            <option v-for="ct in cardTypes" :key="ct.card_type_id" :value="ct.card_type_id">
              [{{ ct.app_name }}] {{ ct.name }}（{{ fmtDuration(ct.duration_seconds) }}）· 单价 {{ fmtYuan(ct.effective_price) }}
            </option>
          </select>
        </div>

        <div class="grid gap-4 sm:grid-cols-2">
          <div>
            <label class="ui-label">数量（1~200）</label>
            <div class="flex items-center gap-2">
              <input v-model.number="form.count" type="number" min="1" max="200" class="ui-input !w-24 font-mono" />
              <div class="flex items-center gap-1">
                <button
                  v-for="q in [1, 5, 10, 20, 50]"
                  :key="q"
                  type="button"
                  class="ui-btn ui-btn-sm font-mono"
                  :class="form.count === q ? 'ui-btn-primary' : 'ui-btn-secondary'"
                  @click="form.count = q"
                >
                  {{ q }}
                </button>
              </div>
            </div>
          </div>
          <div>
            <label class="ui-label">备注（可选）</label>
            <input v-model="form.note" class="ui-input" placeholder="如：发给客户小王" />
          </div>
        </div>

        <div class="rounded-[8px] border border-[var(--mx-border)] bg-[var(--mx-surface-subtle)] p-4 text-xs">
          <div class="flex flex-wrap items-center justify-between gap-2">
            <span class="text-[var(--mx-ink-secondary)]">预计扣费</span>
            <span class="font-mono text-sm">
              {{ fmtYuan(selectedCt?.effective_price) }} × {{ Math.max(0, form.count) }} =
              <strong class="ml-1 text-base text-[var(--mx-accent)]">{{ fmtYuan(totalCost) }}</strong>
            </span>
          </div>
          <div class="mt-2 flex items-center justify-between border-t border-[var(--mx-border-subtle)] pt-2">
            <span class="font-mono text-[var(--mx-ink-muted)]">预计制卡后余额：{{ fmtYuan(balanceAfter) }}</span>
            <UiBadge :tone="balanceAfter >= 0 ? 'emerald' : 'rose'">{{ balanceAfter >= 0 ? '余额充足' : '余额不足' }}</UiBadge>
          </div>
        </div>
      </div>

      <div class="ui-card-footer justify-end">
        <button type="submit" class="ui-btn ui-btn-primary" :disabled="busy || balanceAfter < 0">
          <Sparkles class="h-3.5 w-3.5" /> {{ busy ? '制卡中…' : '确认制卡' }}
        </button>
      </div>
    </form>

    <section v-if="resultCards.length > 0" class="ui-card">
      <div class="ui-card-header">
        <UiBadge tone="emerald">出卡成功（{{ resultCards.length }} 张）</UiBadge>
        <UiCopyBtn :text="resultCards.join('\n')" label="复制全部" toast="已复制全部卡密" variant="secondary" size="sm" />
      </div>
      <div class="ui-card-body">
        <textarea readonly rows="8" class="ui-input font-mono text-xs" :value="resultCards.join('\n')" />
      </div>
    </section>
  </div>
</template>

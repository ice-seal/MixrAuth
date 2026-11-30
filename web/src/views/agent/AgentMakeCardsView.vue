<script setup lang="ts">
import { computed, onMounted, reactive, ref } from 'vue';
import { Copy, Sparkles } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { copyText, fmtDuration, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiEmpty from '@/ui/UiEmpty.vue';

const store = useAppStore();
const cardTypes = ref<any[]>([]);
const form = reactive({ card_type_id: 0, count: 1, note: '' });
const busy = ref(false);
const resultCards = ref<string[]>([]);

onMounted(async () => {
  cardTypes.value = await agentApi.get('/card-types');
  if (cardTypes.value.length > 0) form.card_type_id = cardTypes.value[0].card_type_id;
});

const selectedCt = computed(() => cardTypes.value.find((c) => c.card_type_id === form.card_type_id));
const totalCost = computed(() => (selectedCt.value?.effective_price ?? 0) * Math.max(0, form.count));

async function make() {
  if (!selectedCt.value) return;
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
  <div class="max-w-2xl space-y-5">
    <div>
      <h1 class="text-lg font-semibold tracking-tight">制卡中心</h1>
      <p class="text-xs text-zinc-500">选择已授权卡种实时扣除余额出卡</p>
    </div>

    <div v-if="cardTypes.length === 0" class="ui-card">
      <UiEmpty title="暂未分配可制作卡种" description="请联系管理员或您的上级代理为您开通卡种授权" />
    </div>

    <form v-else class="ui-card space-y-4 p-5" @submit.prevent="make">
      <div>
        <label class="mb-1.5 block text-xs font-medium text-zinc-500">选择授权卡种</label>
        <select v-model.number="form.card_type_id" class="ui-input">
          <option v-for="ct in cardTypes" :key="ct.card_type_id" :value="ct.card_type_id">
            [{{ ct.app_name }}] {{ ct.name }}（{{ fmtDuration(ct.duration_seconds) }}）· 单价 {{ fmtYuan(ct.effective_price) }}
          </option>
        </select>
      </div>
      <div class="grid gap-4 sm:grid-cols-2">
        <div>
          <label class="mb-1.5 block text-xs font-medium text-zinc-500">数量（1~200）</label>
          <input v-model.number="form.count" type="number" min="1" max="200" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1.5 block text-xs font-medium text-zinc-500">备注（可选）</label>
          <input v-model="form.note" class="ui-input" placeholder="如：发给客户小王" />
        </div>
      </div>

      <div class="flex items-center justify-between rounded-xl bg-zinc-50 px-4 py-3 text-xs dark:bg-zinc-900">
        <div>
          预计扣费：<strong class="font-mono text-base text-zinc-900 dark:text-zinc-100">{{ fmtYuan(totalCost) }}</strong>
          <span class="ml-2 text-zinc-400">当前余额 {{ fmtYuan(store.agent?.balance) }}</span>
        </div>
        <button type="submit" class="ui-btn ui-btn-primary text-xs" :disabled="busy">
          <Sparkles class="h-3.5 w-3.5" /> {{ busy ? '制卡中…' : '确认制卡' }}
        </button>
      </div>
    </form>

    <div v-if="resultCards.length > 0" class="ui-card space-y-3 p-5">
      <div class="flex items-center justify-between text-xs">
        <span class="font-semibold text-emerald-600 dark:text-emerald-400">出卡成功（{{ resultCards.length }} 张）</span>
        <button class="ui-btn ui-btn-secondary !px-2.5 !py-1 text-xs" @click="copyText(resultCards.join('\n'), '已复制全部卡密')">
          <Copy class="h-3.5 w-3.5" /> 复制全部
        </button>
      </div>
      <textarea readonly rows="8" class="ui-input font-mono text-xs" :value="resultCards.join('\n')" />
    </div>
  </div>
</template>

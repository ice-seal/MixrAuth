<script setup lang="ts">
import { computed, onMounted, reactive, ref } from 'vue';
import {
  NCard,
  NForm,
  NFormItem,
  NSelect,
  NInput,
  NInputNumber,
  NButton,
  NIcon,
  NTag,
  NEmpty,
} from 'naive-ui';
import { Sparkles } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { fmtDuration, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

const store = useAppStore();
const cardTypes = ref<any[]>([]);
const form = reactive({ card_type_id: null as number | null, count: 10, note: '' });
const busy = ref(false);
const resultCards = ref<string[]>([]);

onMounted(async () => {
  cardTypes.value = await agentApi.get('/card-types');
  if (cardTypes.value.length > 0) form.card_type_id = cardTypes.value[0].card_type_id;
});

const cardTypeOptions = computed(() =>
  cardTypes.value.map((ct) => ({
    label: `[${ct.app_name}] ${ct.name}（${fmtDuration(ct.duration_seconds)}）· 单价 ${fmtYuan(ct.effective_price)}`,
    value: ct.card_type_id,
  })),
);

const selectedCt = computed(() => cardTypes.value.find((c) => c.card_type_id === form.card_type_id));
const totalCost = computed(() => (selectedCt.value?.effective_price ?? 0) * Math.max(0, form.count || 0));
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
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">制卡中心</h1>
        <p class="page-head-sub">选择已授权卡种并按拿货价实时扣除余额批量出卡</p>
      </div>
      <NTag size="medium" :bordered="false" type="success" class="mono">当前余额 {{ fmtYuan(store.agent?.balance) }}</NTag>
    </div>

    <NCard v-if="cardTypes.length === 0" bordered style="flex: 1; display: flex; align-items: center; justify-content: center;">
      <NEmpty description="暂未分配可制作卡种，请联系管理员或上级代理开通授权" />
    </NCard>

    <div v-else class="make-split">
      <NCard title="批量出卡配置" bordered class="eq-card">
        <NForm label-placement="top">
          <NFormItem label="选择授权卡种">
            <NSelect v-model:value="form.card_type_id" :options="cardTypeOptions" filterable />
          </NFormItem>

          <NFormItem label="制卡数量（1~200）">
            <div class="toolbar-group">
              <NInputNumber v-model:value="form.count" :min="1" :max="200" style="width: 112px;" />
              <NButton
                v-for="q in [1, 5, 10, 20, 50, 100]"
                :key="q"
                :type="form.count === q ? 'primary' : 'default'"
                :secondary="form.count !== q"
                class="mono"
                @click="form.count = q"
              >
                {{ q }}
              </NButton>
            </div>
          </NFormItem>

          <NFormItem label="备注（可选）">
            <NInput v-model:value="form.note" placeholder="如：发给客户小王" />
          </NFormItem>

          <div class="soft-panel">
            <div class="flex-between">
              <span class="text-secondary" style="font-size: 13px;">预计扣费</span>
              <span class="mono" style="font-size: 14px;">
                {{ fmtYuan(selectedCt?.effective_price) }} × {{ Math.max(0, form.count || 0) }} =
                <strong class="text-primary" style="font-size: 16px; margin-left: 4px;">{{ fmtYuan(totalCost) }}</strong>
              </span>
            </div>
            <div
              class="flex-between"
              style="margin-top: 10px; padding-top: 10px; border-top: 1px solid var(--yq-divider); font-size: 12.5px;"
            >
              <span class="mono muted">预计制卡后结余：{{ fmtYuan(balanceAfter) }}</span>
              <NTag size="small" :bordered="false" :type="balanceAfter >= 0 ? 'success' : 'error'">
                {{ balanceAfter >= 0 ? '余额充足' : '余额不足' }}
              </NTag>
            </div>
          </div>
        </NForm>

        <template #footer>
          <div style="display: flex; justify-content: flex-end;">
            <NButton type="primary" :loading="busy" :disabled="balanceAfter < 0" @click="make">
              <template #icon><NIcon :size="14"><Sparkles /></NIcon></template>
              确认制卡
            </NButton>
          </div>
        </template>
      </NCard>

      <NCard title="出卡结果" bordered class="eq-card">
        <template #header-extra>
          <CopyBtn
            v-if="resultCards.length > 0"
            :text="resultCards.join('\n')"
            button-text="复制全部"
            label="已复制全部卡密"
            size="small"
            secondary
          />
        </template>

        <div v-if="resultCards.length > 0" class="flex-col" style="flex: 1; min-height: 0;">
          <NTag size="small" :bordered="false" type="success" style="align-self: flex-start;">
            本次成功生成 {{ resultCards.length }} 张卡密
          </NTag>
          <NInput
            type="textarea"
            readonly
            :value="resultCards.join('\n')"
            class="mono"
            style="flex: 1;"
            :autosize="{ minRows: 12, maxRows: 22 }"
          />
        </div>
        <div v-else style="flex: 1; display: flex; align-items: center; justify-content: center;">
          <NEmpty size="small" description="点击左侧「确认制卡」后将在此展示可复制卡密" />
        </div>
      </NCard>
    </div>
  </div>
</template>

<style scoped>
.make-split {
  flex: 1;
  min-height: 0;
  display: grid;
  grid-template-columns: 14fr 10fr;
  gap: 14px;
}

@media (max-width: 1024px) {
  .make-split {
    grid-template-columns: 1fr;
    overflow-y: auto;
  }
}
</style>

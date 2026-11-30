<script setup lang="ts">
import { computed, onMounted, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import {
  NCard,
  NGrid,
  NGridItem,
  NButton,
  NIcon,
  NTag,
  NSelect,
  NInput,
  NInputNumber,
  NForm,
  NFormItem,
  NSkeleton,
  NScrollbar,
  NEmpty,
  NAlert,
} from 'naive-ui';
import { Wallet, PlusCircle, KeyRound, Users, Sparkles, ArrowRight } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { fmtDuration, fmtTime, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

const router = useRouter();
const store = useAppStore();
const data = ref<any>(null);
const cardTypes = ref<any[]>([]);
const recentLogs = ref<any[]>([]);
const quickForm = reactive({ card_type_id: null as number | null, count: 10, note: '' });
const making = ref(false);
const generated = ref<string[]>([]);

async function load() {
  const [dash, cts, logs] = await Promise.all([
    agentApi.get<any>('/dashboard'),
    agentApi.get<any[]>('/card-types'),
    agentApi.get<{ items: any[] }>('/balance-logs?page=1&pageSize=6'),
  ]);
  data.value = dash;
  cardTypes.value = cts;
  recentLogs.value = logs.items ?? [];
  if (cts.length > 0 && !quickForm.card_type_id) {
    quickForm.card_type_id = cts[0].card_type_id;
  }
}

onMounted(load);

const cardTypeOptions = computed(() =>
  cardTypes.value.map((ct) => ({
    label: `[${ct.app_name}] ${ct.name}（${fmtDuration(ct.duration_seconds)}）· 拿货价 ${fmtYuan(ct.effective_price)}`,
    value: ct.card_type_id,
  })),
);

const selectedCt = computed(() => cardTypes.value.find((c) => c.card_type_id === quickForm.card_type_id));
const totalCost = computed(() => (selectedCt.value?.effective_price ?? 0) * Math.max(0, quickForm.count || 0));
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
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">代理工作台</h1>
        <p class="page-head-sub">
          L{{ data?.level ?? store.agent?.level ?? 1 }} 级代理 · 实时掌握余额、拿货成本与名下出卡动态
        </p>
      </div>
      <div class="toolbar-group">
        <NButton secondary @click="router.push('/agent/balance-logs')">余额流水</NButton>
        <NButton type="primary" @click="router.push('/agent/make')">
          <template #icon><NIcon :size="15"><PlusCircle /></NIcon></template>
          前往制卡中心
        </NButton>
      </div>
    </div>

    <!-- 骨架屏 -->
    <template v-if="!data">
      <NGrid cols="1 s:2 l:4" responsive="screen" :x-gap="14" :y-gap="14" style="flex-shrink: 0;">
        <NGridItem v-for="i in 4" :key="i">
          <NCard bordered class="kpi-card">
            <NSkeleton text style="width: 40%;" />
            <NSkeleton text style="width: 55%; height: 26px;" />
            <NSkeleton text style="width: 70%;" />
          </NCard>
        </NGridItem>
      </NGrid>
    </template>

    <template v-else>
      <!-- 严格 6+6+6+6 112px 指标卡 -->
      <NGrid cols="1 s:2 l:4" responsive="screen" :x-gap="14" :y-gap="14" style="flex-shrink: 0;">
        <NGridItem>
          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>当前可用余额</span>
              <NIcon :size="16" class="text-primary"><Wallet /></NIcon>
            </div>
            <div class="kpi-value text-success">{{ fmtYuan(data.balance) }}</div>
            <div class="kpi-sub">支持即时制卡与下级 1:1 划转</div>
          </NCard>
        </NGridItem>

        <NGridItem>
          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>今日出卡数</span>
              <NIcon :size="16" class="muted"><PlusCircle /></NIcon>
            </div>
            <div class="kpi-value">{{ data.today_cards }}</div>
            <div class="kpi-sub">当日已生成卡密张数</div>
          </NCard>
        </NGridItem>

        <NGridItem>
          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>名下总卡密</span>
              <NIcon :size="16" class="muted"><KeyRound /></NIcon>
            </div>
            <div class="kpi-value">{{ data.total_cards }}</div>
            <div class="kpi-sub">未用 {{ data.unused_cards }} · 激活 {{ data.active_cards }}</div>
          </NCard>
        </NGridItem>

        <NGridItem>
          <NCard bordered class="kpi-card">
            <div class="kpi-top">
              <span>直属下级代理</span>
              <NIcon :size="16" class="muted"><Users /></NIcon>
            </div>
            <div class="kpi-value">
              {{ data.sub_agent_count }}
              <span class="muted" style="font-size: 14px; font-weight: 400;">/ {{ data.max_sub_agents }}</span>
            </div>
            <div class="kpi-sub">支持独立定价与防倒挂校验</div>
          </NCard>
        </NGridItem>
      </NGrid>

      <!-- 严格 14:10 左右等高双栏（撑满剩余一屏，卡片内部独立滚动） -->
      <div class="agent-split">
        <!-- 左 14 列：快捷制卡核算台 -->
        <NCard title="快捷制卡核算台" bordered class="eq-card">
          <template #header-extra>
            <NTag size="small" :bordered="false" type="info">实时扣款</NTag>
          </template>

          <NScrollbar style="flex: 1; min-height: 0;">
            <NEmpty
              v-if="cardTypes.length === 0"
              description="暂未分配可制作卡种，请联系管理员或上级代理开通授权"
              style="padding: 48px 0;"
            />
            <NForm v-else label-placement="top" style="padding-right: 4px;">
              <NFormItem label="选择授权卡种">
                <NSelect v-model:value="quickForm.card_type_id" :options="cardTypeOptions" filterable />
              </NFormItem>

              <div style="display: grid; grid-template-columns: 1fr 1fr; gap: 0 14px;">
                <NFormItem label="制卡数量（1~200）">
                  <div class="toolbar-group" style="width: 100%;">
                    <NInputNumber v-model:value="quickForm.count" :min="1" :max="200" style="width: 108px;" />
                    <NButton
                      v-for="q in [5, 10, 20, 50]"
                      :key="q"
                      size="medium"
                      :type="quickForm.count === q ? 'primary' : 'default'"
                      :secondary="quickForm.count !== q"
                      class="mono"
                      @click="quickForm.count = q"
                    >
                      {{ q }}
                    </NButton>
                  </div>
                </NFormItem>

                <NFormItem label="批次备注（可选）">
                  <NInput v-model:value="quickForm.note" placeholder="如：客户订单备注" />
                </NFormItem>
              </div>

              <!-- 实时成本核算框 -->
              <div class="soft-panel" style="margin-bottom: 14px;">
                <div class="flex-between">
                  <span class="text-secondary" style="font-size: 13px;">扣款核算明细</span>
                  <span class="mono" style="font-size: 13.5px;">
                    {{ fmtYuan(selectedCt?.effective_price) }} × {{ Math.max(0, quickForm.count || 0) }} 张 =
                    <strong class="text-primary" style="font-size: 16px; margin-left: 4px;">{{ fmtYuan(totalCost) }}</strong>
                  </span>
                </div>
                <div
                  class="flex-between"
                  style="margin-top: 10px; padding-top: 10px; border-top: 1px solid var(--yq-divider); font-size: 12.5px;"
                >
                  <span class="mono muted">当前 {{ fmtYuan(data.balance) }} → 预计结余 {{ fmtYuan(balanceAfter) }}</span>
                  <NTag size="small" :bordered="false" :type="balanceAfter >= 0 ? 'success' : 'error'">
                    {{ balanceAfter >= 0 ? '余额充足' : '余额不足' }}
                  </NTag>
                </div>
              </div>

              <NAlert v-if="generated.length > 0" type="success" :show-icon="false">
                <div class="flex-between" style="margin-bottom: 8px;">
                  <strong>本次出卡成功（{{ generated.length }} 张）</strong>
                  <CopyBtn :text="generated.join('\n')" button-text="复制全部" label="已复制全部卡密" size="small" secondary />
                </div>
                <NInput type="textarea" readonly :rows="4" :value="generated.join('\n')" class="mono" />
              </NAlert>
            </NForm>
          </NScrollbar>

          <template #footer>
            <div class="flex-between">
              <NButton text size="small" type="primary" @click="router.push('/agent/make')">
                前往完整制卡页
                <template #icon><NIcon :size="13"><ArrowRight /></NIcon></template>
              </NButton>
              <NButton
                v-if="cardTypes.length > 0"
                type="primary"
                :loading="making"
                :disabled="balanceAfter < 0"
                @click="quickMake"
              >
                <template #icon><NIcon :size="14"><Sparkles /></NIcon></template>
                立即生成卡密
              </NButton>
            </div>
          </template>
        </NCard>

        <!-- 右 10 列：平台公告 + 最近余额变动（严格等高堆叠，内部独立滚动） -->
        <div class="agent-right-col">
          <NCard title="平台代理公告" bordered class="eq-card" style="flex: 1; min-height: 0;">
            <template #header-extra>
              <span class="mono muted" style="font-size: 12px;">{{ data.notices?.length || 0 }} 条</span>
            </template>
            <NScrollbar style="flex: 1; min-height: 0;">
              <div v-if="data.notices?.length" class="flex-col" style="gap: 10px;">
                <div v-for="n in data.notices" :key="n.id" class="soft-panel" style="padding: 10px 12px;">
                  <div class="flex-between">
                    <strong class="truncate" style="font-size: 13px;">{{ n.title }}</strong>
                    <span class="mono muted" style="font-size: 11.5px; flex-shrink: 0;">{{ fmtTime(n.created_at) }}</span>
                  </div>
                  <p class="text-secondary" style="margin: 5px 0 0; font-size: 12.5px; white-space: pre-line;">{{ n.content }}</p>
                </div>
              </div>
              <NEmpty v-else size="small" description="暂无平台公告" style="padding: 24px 0;" />
            </NScrollbar>
          </NCard>

          <NCard title="最近余额变动" bordered class="eq-card" style="flex: 1; min-height: 0;">
            <template #header-extra>
              <NButton text size="small" type="primary" @click="router.push('/agent/balance-logs')">全部流水 →</NButton>
            </template>
            <NScrollbar style="flex: 1; min-height: 0;">
              <div v-if="recentLogs.length > 0" class="flex-col" style="gap: 8px;">
                <div v-for="l in recentLogs" :key="l.id" class="ledger-row">
                  <div style="min-width: 0; flex: 1;">
                    <div class="truncate" style="font-size: 13px; font-weight: 500;">{{ l.note || l.reason }}</div>
                    <div class="mono muted" style="font-size: 11.5px; margin-top: 2px;">
                      {{ fmtTime(l.created_at) }} · 余额 {{ fmtYuan(l.balance_after) }}
                    </div>
                  </div>
                  <span
                    class="mono"
                    :class="l.delta >= 0 ? 'text-success' : 'text-danger'"
                    style="font-size: 13.5px; font-weight: 600; flex-shrink: 0;"
                  >
                    {{ l.delta >= 0 ? '+' : '' }}{{ fmtYuan(l.delta) }}
                  </span>
                </div>
              </div>
              <NEmpty v-else size="small" description="暂无流水记录" style="padding: 24px 0;" />
            </NScrollbar>
          </NCard>
        </div>
      </div>
    </template>
  </div>
</template>

<style scoped>
.agent-split {
  flex: 1;
  min-height: 0;
  display: grid;
  grid-template-columns: 14fr 10fr;
  gap: 14px;
}

.agent-right-col {
  display: flex;
  flex-direction: column;
  gap: 14px;
  min-height: 0;
}

.ledger-row {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  padding: 8px 0;
  border-bottom: 1px solid var(--yq-divider);
}

.ledger-row:last-child {
  border-bottom: none;
}

@media (max-width: 1024px) {
  .agent-split {
    grid-template-columns: 1fr;
    overflow-y: auto;
  }
}
</style>

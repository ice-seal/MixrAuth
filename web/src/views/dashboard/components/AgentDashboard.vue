<script setup lang="ts">
import { computed, onMounted, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import {
  NCard,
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
import { consoleApi } from '@/service';
import { fmtDuration, fmtTime, fmtYuan } from '@/lib/format';
import { useAuthStore } from '@/store';
import { notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

const router = useRouter();
const authStore = useAuthStore();
const data = ref<any>(null);
const cardTypes = ref<any[]>([]);
const recentLogs = ref<any[]>([]);
const quickForm = reactive({ card_type_id: null as number | null, count: 10, note: '' });
const making = ref(false);
const generated = ref<string[]>([]);

function syncReadNotices(notices?: Array<{ id: number }>) {
  if (!notices || notices.length === 0) return;
  const uid = authStore.userInfo?.id ?? 0;
  const key = `mixrauth_agent_read_notices_${uid}`;
  try {
    const raw = localStorage.getItem(key);
    const prev = raw ? JSON.parse(raw) : [];
    const merged = Array.from(
      new Set([
        ...(Array.isArray(prev) ? prev.filter((x): x is number => typeof x === 'number') : []),
        ...notices.map((n) => n.id),
      ]),
    ).slice(-200);
    localStorage.setItem(key, JSON.stringify(merged));
    window.dispatchEvent(new CustomEvent('mixrauth:notices-read'));
  } catch {
    // 忽略受限存储环境
  }
}

async function load() {
  try {
    const [dash, cts, logs] = await Promise.all([
      consoleApi.get<any>('/dashboard'),
      consoleApi.get<any[]>('/card-types'),
      consoleApi.get<{ items: any[] }>('/balance-logs?page=1&pageSize=6'),
    ]);
    data.value = dash;
    if (typeof dash?.balance === 'number') {
      authStore.syncAgentBalance(dash.balance);
    }
    syncReadNotices(dash?.notices);
    cardTypes.value = cts;
    recentLogs.value = logs.items ?? [];
    if (cts.length > 0 && !quickForm.card_type_id) {
      quickForm.card_type_id = cts[0].card_type_id;
    }
  } catch (e: any) {
    notify.error(e.message || '加载代理工作台失败');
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
  const cnt = Math.floor(quickForm.count || 0);
  if (cnt < 1 || cnt > 200) return notify.error('制卡数量需在 1 ~ 200 之间');
  if (balanceAfter.value < 0) return notify.error('当前可用余额不足');
  making.value = true;
  try {
    const res = await consoleApi.post<{ cards: string[]; balance: number; total_cost: number }>('/cards/make', {
      card_type_id: quickForm.card_type_id,
      count: cnt,
      note: quickForm.note.trim(),
    });
    generated.value = res.cards;
    authStore.syncAgentBalance(res.balance);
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
          L{{ data?.level ?? authStore.userInfo?.agent_profile?.level ?? 1 }} 级代理 · 实时掌握余额、拿货成本与名下出卡动态
        </p>
      </div>
      <div class="toolbar-group">
        <NButton secondary @click="router.push('/balance-logs')">余额流水</NButton>
        <NButton type="primary" @click="router.push('/make-cards')">
          <template #icon><NIcon :size="15"><PlusCircle /></NIcon></template>
          前往制卡中心
        </NButton>
      </div>
    </div>

    <!-- 骨架屏 -->
    <template v-if="!data">
      <div class="grid-4-col">
        <NCard v-for="i in 4" :key="i" bordered class="kpi-card">
          <NSkeleton text style="width: 40%;" />
          <NSkeleton text style="width: 55%; height: 24px;" />
          <NSkeleton text style="width: 70%;" />
        </NCard>
      </div>
    </template>

    <template v-else>
      <!-- 严格 4 列 102px 指标卡（中缝 50% 与下方 2:2 双栏 0px 贯通对齐） -->
      <div class="grid-4-col">
        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>当前可用余额</span>
            <span class="kpi-icon-badge is-primary">
              <NIcon :size="14"><Wallet /></NIcon>
            </span>
          </div>
          <div class="kpi-value text-success">{{ fmtYuan(data.balance) }}</div>
          <div class="kpi-sub">{{ data.max_sub_agents > 0 ? '支持即时制卡与下级 1:1 划转' : '支持即时自助制卡' }}</div>
        </NCard>

        <NCard bordered class="kpi-card" style="cursor: pointer;" @click="router.push('/agents')">
          <div class="kpi-top">
            <span>今日制卡</span>
            <span class="kpi-icon-badge">
              <NIcon :size="14"><PlusCircle /></NIcon>
            </span>
          </div>
          <div class="kpi-value">{{ data.today_cards }}</div>
          <div class="kpi-sub">今日已激活 {{ data.today_activated ?? 0 }} 张</div>
        </NCard>

        <NCard bordered class="kpi-card" style="cursor: pointer;" @click="router.push('/agents')">
          <div class="kpi-top">
            <span>累计制卡</span>
            <span class="kpi-icon-badge">
              <NIcon :size="14"><KeyRound /></NIcon>
            </span>
          </div>
          <div class="kpi-value">{{ data.total_cards }}</div>
          <div class="kpi-sub">已激活 {{ data.active_cards }} · 未激活 {{ data.unused_cards }}</div>
        </NCard>

        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>直属下级代理</span>
            <span class="kpi-icon-badge">
              <NIcon :size="14"><Users /></NIcon>
            </span>
          </div>
          <div class="kpi-value">
            {{ data.sub_agent_count }}
            <span class="muted" style="font-size: 14px; font-weight: 400;">/ {{ data.max_sub_agents }}</span>
          </div>
          <div class="kpi-sub">{{ data.max_sub_agents > 0 ? '支持独立定价与防倒挂校验' : '未开通发展下级代理名额' }}</div>
        </NCard>
      </div>

      <!-- 严格 2:2（50% 中轴对齐）左右等高双栏 -->
      <div class="grid-2-col agent-split">
        <!-- 左 50%：快捷制卡核算台 -->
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

              <NFormItem label="制卡数量（1~200）">
                <div class="qty-preset-row">
                  <NInputNumber v-model:value="quickForm.count" :min="1" :max="200" style="width: 116px; flex-shrink: 0;" />
                  <div class="qty-preset-btns">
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
                </div>
              </NFormItem>

              <NFormItem label="批次备注（可选）">
                <NInput v-model:value="quickForm.note" placeholder="如：客户订单备注" />
              </NFormItem>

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
              <NButton text size="small" type="primary" @click="router.push('/make-cards')">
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
                  <div class="flex-between" style="gap: 8px;">
                    <div class="flex-row" style="gap: 6px; min-width: 0;">
                      <NTag
                        size="tiny"
                        :bordered="false"
                        :type="n.type === 'popup' ? 'error' : n.type === 'warning' ? 'warning' : 'info'"
                      >
                        {{ n.type === 'popup' ? '强弹窗' : n.type === 'warning' ? '警告' : '通知' }}
                      </NTag>
                      <strong class="truncate" style="font-size: 13px;">{{ n.title }}</strong>
                    </div>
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
              <NButton text size="small" type="primary" @click="router.push('/balance-logs')">全部流水 →</NButton>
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
    overflow-y: auto;
  }
}
</style>

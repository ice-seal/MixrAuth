<script setup lang="ts">
import type { FormInst, FormRules } from 'naive-ui'
import { Sparkles } from 'lucide-vue-next'
import CopyBtn from '@/components/CopyBtn.vue'
import { fmtDuration, fmtYuan } from '@/lib/format'
import { consoleApi } from '@/service'
import { useAuthStore } from '@/store'
import { notify } from '@/ui/toast'

const authStore = useAuthStore()
const cardTypes = ref<any[]>([])
const formRef = ref<FormInst | null>(null)
const form = reactive({ card_type_id: null as number | null, count: 10, note: '' })
const formRules: FormRules = {
  card_type_id: [{ required: true, type: 'number', message: '请选择授权卡种', trigger: ['blur', 'change'] }],
  count: [{ required: true, type: 'number', min: 1, max: 200, message: '制卡数量需在 1 ~ 200 之间', trigger: ['blur', 'change'] }],
}
const busy = ref(false)
const resultCards = ref<string[]>([])

onMounted(async () => {
  try {
    const [cts, me] = await Promise.all([
      consoleApi.get<any[]>('/card-types'),
      consoleApi.get<Entity.ConsoleUser>('/auth/me'),
    ])
    cardTypes.value = cts
    if (me.agent_profile)
      authStore.syncAgentBalance(me.agent_profile.balance)
    if (cardTypes.value.length > 0)
      form.card_type_id = cardTypes.value[0].card_type_id
  }
  catch (e: any) {
    notify.error(e.message || '加载卡种与余额失败')
  }
})

const cardTypeOptions = computed(() =>
  cardTypes.value.map(ct => ({
    label: `[${ct.app_name}] ${ct.name}（${fmtDuration(ct.duration_seconds)}）· 单价 ${fmtYuan(ct.effective_price)}`,
    value: ct.card_type_id,
  })),
)

const selectedCt = computed(() => cardTypes.value.find(c => c.card_type_id === form.card_type_id))
const totalCost = computed(() => (selectedCt.value?.effective_price ?? 0) * Math.max(0, form.count || 0))
const currentBalance = computed(() => authStore.userInfo?.agent_profile?.balance ?? 0)
const balanceAfter = computed(() => currentBalance.value - totalCost.value)

async function make() {
  try {
    await formRef.value?.validate()
  }
  catch {
    return
  }
  if (!selectedCt.value)
    return
  const cnt = Math.floor(form.count || 0)
  if (balanceAfter.value < 0)
    return notify.error('当前余额不足')
  busy.value = true
  try {
    const res = await consoleApi.post<{ cards: string[], balance: number, total_cost: number }>('/cards/make', {
      card_type_id: form.card_type_id,
      count: cnt,
      note: form.note.trim(),
    })
    resultCards.value = res.cards
    authStore.syncAgentBalance(res.balance)
    notify.success(`成功制作 ${res.cards.length} 张卡密，实扣 ${fmtYuan(res.total_cost)}`)
  }
  catch (e: any) {
    notify.error(e.message)
  }
  finally {
    busy.value = false
  }
}
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">自助制卡</h1>
        <p class="page-head-sub">选择已授权卡种并按拿货价实时扣除余额批量出卡</p>
      </div>
      <n-tag size="medium" :bordered="false" type="success" class="mono">
        当前余额 {{ fmtYuan(currentBalance) }}
      </n-tag>
    </div>

    <n-card v-if="cardTypes.length === 0" bordered style="flex: 1; display: flex; align-items: center; justify-content: center;">
      <n-empty description="暂未分配可制作卡种，请联系管理员或上级代理开通授权" />
    </n-card>

    <div v-else class="grid-2-col make-split">
      <n-card title="批量出卡配置" bordered class="eq-card">
        <n-form ref="formRef" :model="form" :rules="formRules" label-placement="top">
          <n-form-item label="选择授权卡种" path="card_type_id">
            <n-select v-model:value="form.card_type_id" :options="cardTypeOptions" filterable />
          </n-form-item>

          <n-form-item label="制卡数量（1~200）" path="count">
            <div class="qty-preset-row">
              <n-input-number v-model:value="form.count" :min="1" :max="200" style="width: 116px; flex-shrink: 0;" />
              <div class="qty-preset-btns">
                <n-button
                  v-for="q in [1, 5, 10, 20, 50, 100]"
                  :key="q"
                  :type="form.count === q ? 'primary' : 'default'"
                  :secondary="form.count !== q"
                  class="mono"
                  @click="form.count = q"
                >
                  {{ q }}
                </n-button>
              </div>
            </div>
          </n-form-item>

          <n-form-item label="备注（可选）">
            <n-input v-model:value="form.note" placeholder="如：发给客户小王" />
          </n-form-item>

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
              <n-tag size="small" :bordered="false" :type="balanceAfter >= 0 ? 'success' : 'error'">
                {{ balanceAfter >= 0 ? '余额充足' : '余额不足' }}
              </n-tag>
            </div>
          </div>
        </n-form>

        <template #footer>
          <div style="display: flex; justify-content: flex-end;">
            <n-button type="primary" :loading="busy" :disabled="balanceAfter < 0" @click="make">
              <template #icon>
                <n-icon :size="14"><Sparkles /></n-icon>
              </template>
              确认制卡
            </n-button>
          </div>
        </template>
      </n-card>

      <n-card title="出卡结果" bordered class="eq-card">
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
          <n-tag size="small" :bordered="false" type="success" style="align-self: flex-start;">
            本次成功生成 {{ resultCards.length }} 张卡密
          </n-tag>
          <n-input
            type="textarea"
            readonly
            :value="resultCards.join('\n')"
            class="mono"
            style="flex: 1;"
            :autosize="{ minRows: 12, maxRows: 22 }"
          />
        </div>
        <div v-else style="flex: 1; display: flex; align-items: center; justify-content: center;">
          <n-empty size="small" description="点击左侧「确认制卡」后将在此展示可复制卡密" />
        </div>
      </n-card>
    </div>
  </div>
</template>

<style scoped>
.make-split {
  flex: 1;
  min-height: 0;
}

@media (max-width: 1024px) {
  .make-split {
    overflow-y: auto;
  }
}
</style>

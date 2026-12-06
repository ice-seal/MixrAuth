<script setup lang="ts">
import type { DataTableColumns } from 'naive-ui'
import { RefreshCw } from 'lucide-vue-next'
import { NTag } from 'naive-ui'
import { fmtTime, fmtYuan } from '@/lib/format'
import { consoleApi } from '@/service'
import { useAppStore, useAuthStore } from '@/store'

const appStore = useAppStore()
const authStore = useAuthStore()
const items = ref<any[]>([])
const total = ref(0)
const page = ref(1)
const loading = ref(false)
const selectedAgentId = ref<number | null>(null)
const agents = ref<Array<{ id: number, username: string, nickname?: string }>>([])

const REASON_LABEL: Record<string, { label: string, type: 'success' | 'info' | 'warning' | 'error' | 'default' }> = {
  recharge: { label: '管理员充值', type: 'success' },
  deduct: { label: '管理员扣款', type: 'error' },
  make_cards: { label: '制卡扣费', type: 'warning' },
  transfer_in: { label: '上级划入', type: 'success' },
  transfer_out: { label: '划转下级', type: 'info' },
}

async function loadAgents() {
  if (!authStore.isAdmin)
    return
  try {
    const r = await consoleApi.get<{ items: any[] }>('/agents?pageSize=1000')
    agents.value = r.items
  }
  catch {
    /* ignore */
  }
}

async function load() {
  loading.value = true
  try {
    const qs = new URLSearchParams({ page: String(page.value), pageSize: '20' })
    if (authStore.isAdmin && selectedAgentId.value)
      qs.set('agent_id', String(selectedAgentId.value))
    const r = await consoleApi.get<{ total: number, items: any[] }>(`/balance-logs?${qs}`)
    total.value = r.total
    items.value = r.items
  }
  catch (e: any) {
    window.$message?.error(e.message || '加载余额流水失败')
  }
  finally {
    loading.value = false
  }
}

onMounted(() => {
  loadAgents()
  load()
})

const agentOptions = computed(() => [
  { label: '全部代理', value: null as any },
  ...agents.value.map(a => ({
    label: a.nickname && a.nickname !== a.username ? `${a.username} (${a.nickname})` : a.username,
    value: a.id,
  })),
])

const columns = computed<DataTableColumns<any>>(() => [
  {
    title: '时间',
    key: 'created_at',
    width: 156,
    render: l => h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, fmtTime(l.created_at)),
  },
  ...(authStore.isAdmin
    ? [
        {
          title: '代理账号',
          key: 'username',
          minWidth: 130,
          render: (l: any) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, l.username || `#${l.agent_id}`),
        },
      ]
    : []),
  {
    title: '类型',
    key: 'reason',
    width: 118,
    render: (l) => {
      const m = REASON_LABEL[l.reason] ?? { label: l.reason, type: 'default' as const }
      return h(NTag, { size: 'small', bordered: false, type: m.type }, () => m.label)
    },
  },
  {
    title: '变动金额',
    key: 'delta',
    minWidth: 120,
    render: l =>
      h(
        'span',
        {
          class: `mono ${l.delta >= 0 ? 'text-success' : 'text-danger'}`,
          style: 'font-weight:600;font-size:13px;',
        },
        `${l.delta >= 0 ? '+' : ''}${fmtYuan(l.delta)}`,
      ),
  },
  {
    title: '变动后余额',
    key: 'balance_after',
    minWidth: 120,
    render: l => h('span', { class: 'mono', style: 'font-size:12.5px;' }, fmtYuan(l.balance_after)),
  },
  {
    title: '操作人',
    key: 'operator_name',
    minWidth: 120,
    render: l => h('span', { class: 'text-secondary', style: 'font-size:12.5px;' }, l.operator_name || '—'),
  },
  {
    title: '说明',
    key: 'note',
    minWidth: 200,
    ellipsis: { tooltip: true },
    render: l => h('span', { class: 'text-secondary', style: 'font-size:12.5px;' }, l.note || '—'),
  },
])
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">余额流水</h1>
        <p class="page-head-sub">
          {{ authStore.isAdmin ? '全站代理充值、扣款、划转与制卡扣费的完整账本记录' : '个人余额充值、制卡扣费与下级划转的完整账本记录' }}
        </p>
      </div>
      <div class="toolbar-group">
        <n-tag v-if="authStore.isAgent && authStore.userInfo?.agent_profile" size="medium" :bordered="false" type="success" class="mono">
          当前余额 {{ fmtYuan(authStore.userInfo.agent_profile.balance) }}
        </n-tag>
        <n-button secondary :loading="loading" @click="load">
          <template #icon>
            <n-icon :size="14"><RefreshCw /></n-icon>
          </template>
          刷新
        </n-button>
      </div>
    </div>

    <n-card bordered class="table-card-fill">
      <div v-if="authStore.isAdmin" class="table-toolbar">
        <n-select
          v-model:value="selectedAgentId"
          :options="agentOptions"
          size="small"
          filterable
          clearable
          placeholder="筛选代理账号"
          style="width: 200px;"
          @update:value="page = 1; load()"
        />
        <n-button v-if="selectedAgentId !== null" size="small" quaternary @click="selectedAgentId = null; page = 1; load()">重置</n-button>
        <span class="table-toolbar-meta mono">共 {{ total }} 条流水记录</span>
      </div>
      <div v-if="appStore.isMobile" class="sf-mobile-list">
        <div v-if="loading && items.length === 0" class="sf-mobile-empty">加载中...</div>
        <div v-else-if="items.length === 0" class="sf-mobile-empty">暂无余额流水记录</div>
        <div v-for="l in items" :key="l.id" class="sf-mobile-item">
          <div class="sf-mobile-top">
            <div class="flex-row" style="gap: 6px; min-width: 0;">
              <n-tag
                size="small"
                :bordered="false"
                :type="(REASON_LABEL[l.reason]?.type ?? 'default')"
              >
                {{ REASON_LABEL[l.reason]?.label ?? l.reason }}
              </n-tag>
              <span v-if="authStore.isAdmin && l.agent_username" class="mono truncate" style="font-size: 12.5px; font-weight: 500;">
                {{ l.agent_username }}
              </span>
            </div>
            <span
              class="mono"
              :class="l.delta >= 0 ? 'text-success' : 'text-danger'"
              style="font-size: 14px; font-weight: 600; flex-shrink: 0;"
            >
              {{ l.delta >= 0 ? '+' : '' }}{{ fmtYuan(l.delta) }}
            </span>
          </div>
          <div class="sf-mobile-meta">
            <span class="mono">结余 {{ fmtYuan(l.balance_after) }}</span>
            <span class="mono muted">{{ fmtTime(l.created_at) }}</span>
          </div>
          <div v-if="l.note" class="muted" style="font-size: 12px;">{{ l.note }}</div>
        </div>
      </div>

      <n-data-table
        v-else
        :columns="columns"
        :data="items"
        :loading="loading"
        :row-key="(r: any) => r.id"
        :bordered="false"
        :scroll-x="820"
        flex-height
        remote
      />
      <div v-if="total > 20" class="table-card-footer">
        <span class="muted" style="font-size: 12.5px;">共 {{ total }} 条流水记录</span>
        <n-pagination
          :page="page"
          :page-size="20"
          :item-count="total"
          size="small"
          @update:page="(p: number) => { page = p; load(); }"
        />
      </div>
    </n-card>
  </div>
</template>

<script setup lang="ts">
import type { DataTableColumns } from 'naive-ui'
import { Clock, KeyRound, Radio, RefreshCw, Search, Sparkles } from 'lucide-vue-next'
import { NButton, NPopconfirm, NTag } from 'naive-ui'
import CopyBtn from '@/components/CopyBtn.vue'
import { fmtTime } from '@/lib/format'
import { consoleApi } from '@/service'
import { useAppStore, useAuthStore } from '@/store'
import { confirmAction, notify } from '@/ui/toast'

const appStore = useAppStore()
const authStore = useAuthStore()

const items = ref<any[]>([])
const loading = ref(false)
const total = ref(0)
const cardCount = ref(0)
const trialCount = ref(0)
const page = ref(1)
const search = ref('')

const canKick = computed(() => authStore.hasPerm('sessions:kick'))
const canKickAll = computed(() => authStore.isAdmin && authStore.hasPerm('sessions:kick') && Boolean(appStore.activeAppId))

async function load() {
  loading.value = true
  try {
    const qs = new URLSearchParams({ page: String(page.value), pageSize: '20' })
    if (authStore.isAdmin && appStore.activeAppId)
      qs.set('app_id', appStore.activeAppId)
    if (search.value.trim())
      qs.set('q', search.value.trim())
    const res = await consoleApi.get<{ total: number, card_count?: number, trial_count?: number, items: any[] }>(`/sessions?${qs}`)
    total.value = res.total
    cardCount.value = res.card_count ?? res.items.filter(s => !s.is_trial).length
    trialCount.value = res.trial_count ?? res.items.filter(s => s.is_trial).length
    items.value = res.items
  }
  catch (e: any) {
    notify.error(e.message)
  }
  finally {
    loading.value = false
  }
}

watch(
  () => appStore.activeAppId,
  () => {
    if (authStore.isAdmin) {
      page.value = 1
      load()
    }
  },
)
onMounted(load)

async function kick(tokenHash: string) {
  try {
    await consoleApi.post(`/sessions/${encodeURIComponent(tokenHash)}/kick`)
    notify.success('已标记踢下线，客户端下次心跳立即生效')
    await load()
  }
  catch (e: any) {
    notify.error(e.message)
  }
}

async function kickAll() {
  if (!appStore.activeAppId)
    return
  if (
    !(await confirmAction({
      title: '全部踢下线',
      message: `将下线应用 ${appStore.activeAppId} 当前全部在线会话。`,
      confirmText: '全部下线',
      danger: true,
    }))
  ) {
    return
  }
  try {
    const res = await consoleApi.post<{ kicked: number }>(`/apps/${encodeURIComponent(appStore.activeAppId)}/sessions/kick-all`)
    notify.success(`已踢下线 ${res.kicked} 个会话`)
    await load()
  }
  catch (e: any) {
    notify.error(e.message)
  }
}

const columns = computed<DataTableColumns<any>>(() => [
  {
    title: '登录凭证',
    key: 'card_key',
    width: 224,
    render: s =>
      s.is_trial
        ? h(NTag, { size: 'small', bordered: false, type: 'info' }, () => '免费试用')
        : h('div', { style: 'display:flex;align-items:center;gap:4px;' }, [
            h('span', { class: 'mono', style: 'font-size:12.5px;font-weight:500;' }, s.card_key),
            h(CopyBtn, { text: s.card_key, label: '已复制卡密', tooltip: '复制卡密' }),
          ]),
  },
  ...(authStore.isAgent
    ? [{
        title: '所属应用',
        key: 'app_id',
        minWidth: 128,
        ellipsis: { tooltip: true },
        render: (s: any) => h('span', { style: 'font-size:12.5px;' }, s.app_name || s.app_id),
      }]
    : []),
  {
    title: '卡种 / 归属',
    key: 'card_type',
    minWidth: 148,
    ellipsis: { tooltip: true },
    render: s =>
      s.is_trial
        ? h('span', { class: 'muted', style: 'font-size:12px;' }, '试用体验')
        : h('div', { style: 'display:flex;align-items:center;gap:6px;min-width:0;' }, [
            h('span', { class: 'truncate', style: 'font-size:12.5px;' }, s.card_type || '—'),
            s.owner_name ? h(NTag, { size: 'tiny', bordered: false, class: 'mono' }, () => s.owner_name) : null,
          ]),
  },
  {
    title: '设备码 (HWID)',
    key: 'hwid',
    minWidth: 210,
    ellipsis: { tooltip: true },
    render: s =>
      h('div', { style: 'display:flex;align-items:center;gap:4px;min-width:0;' }, [
        h('span', { class: 'mono text-secondary truncate', style: 'font-size:12.5px;' }, s.hwid),
        h(CopyBtn, { text: s.hwid, label: '已复制设备码', tooltip: '复制 HWID' }),
      ]),
  },
  {
    title: '客户端版本',
    key: 'version',
    width: 100,
    render: s => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, s.version || '—'),
  },
  {
    title: '来源 IP',
    key: 'ip',
    width: 132,
    render: s => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, s.ip || '—'),
  },
  {
    title: '最近心跳',
    key: 'last_seen_at',
    width: 152,
    render: s =>
      h('span', { class: 'mono text-secondary', style: 'display:inline-flex;align-items:center;gap:6px;font-size:12px;' }, [
        h('span', { style: 'width:6px;height:6px;border-radius:50%;background:var(--yq-success-dot);' }),
        fmtTime(s.last_seen_at),
      ]),
  },
  {
    title: '操作',
    key: 'actions',
    width: 84,
    align: 'right',
    fixed: 'right',
    render: s =>
      canKick.value
        ? h(
            NPopconfirm,
            { onPositiveClick: () => kick(s.token_hash) },
            {
              trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '踢下线'),
              default: () => '确认强制下线该在线设备？',
            },
          )
        : h('span', { class: 'muted' }, '只读'),
  },
])
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">在线会话</h1>
        <p class="page-head-sub">
          {{ authStore.isAdmin ? '实时查看当前应用活跃设备连接状态，支持单机或全量强制下线' : '实时查看本人及下级名下卡密的活跃在线设备并支持强制下线' }}
        </p>
      </div>
      <div class="toolbar-group">
        <n-button secondary :loading="loading" @click="load">
          <template #icon>
            <n-icon :size="14"><RefreshCw /></n-icon>
          </template>
          刷新
        </n-button>
        <n-button v-if="canKickAll && total > 0" type="error" secondary @click="kickAll">
          全部下线
        </n-button>
      </div>
    </div>

    <div :class="authStore.isAdmin ? 'grid-4-col' : 'grid-2-col'">
      <n-card bordered class="kpi-card">
        <div class="kpi-top">
          <span>当前在线会话</span>
          <span class="kpi-icon-badge is-primary">
            <n-icon :size="14"><Radio /></n-icon>
          </span>
        </div>
        <div class="kpi-value">{{ total }}</div>
        <div class="kpi-sub">{{ authStore.isAdmin ? '当前应用全部活跃设备' : '名下全部已授权卡密活跃设备' }}</div>
      </n-card>

      <n-card bordered class="kpi-card">
        <div class="kpi-top">
          <span>正式卡密会话</span>
          <span class="kpi-icon-badge">
            <n-icon :size="14"><KeyRound /></n-icon>
          </span>
        </div>
        <div class="kpi-value">{{ cardCount }}</div>
        <div class="kpi-sub">跨页全量统计 · 剔除已踢出/超时会话</div>
      </n-card>

      <template v-if="authStore.isAdmin">
        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>免费试用会话</span>
            <span class="kpi-icon-badge">
              <n-icon :size="14"><Sparkles /></n-icon>
            </span>
          </div>
          <div class="kpi-value">{{ trialCount }}</div>
          <div class="kpi-sub">跨页全量统计 · 免费试用活跃设备</div>
        </n-card>

        <n-card bordered class="kpi-card">
          <div class="kpi-top">
            <span>应用心跳周期</span>
            <span class="kpi-icon-badge">
              <n-icon :size="14"><Clock /></n-icon>
            </span>
          </div>
          <div class="kpi-value">{{ appStore.activeApp?.heartbeat_interval ? `${appStore.activeApp.heartbeat_interval}s` : '—' }}</div>
          <div class="kpi-sub">客户端支持热切换心跳间隔</div>
        </n-card>
      </template>
    </div>

    <n-card bordered class="table-card-fill">
      <div class="table-toolbar">
        <n-input
          v-model:value="search"
          size="small"
          clearable
          placeholder="搜索卡密 / 设备码 / IP"
          style="width: 240px;"
          @keyup.enter="page = 1; load()"
          @clear="page = 1; load()"
        >
          <template #prefix>
            <n-icon :size="13" class="muted"><Search /></n-icon>
          </template>
        </n-input>
        <n-button size="small" secondary @click="page = 1; load()">查询</n-button>
        <n-button v-if="search.trim()" size="small" quaternary @click="search = ''; page = 1; load()">重置</n-button>
        <span class="table-toolbar-meta mono">共 {{ total }} 个在线会话</span>
      </div>
      <div v-if="appStore.isMobile" class="sf-mobile-list">
        <div v-if="loading && items.length === 0" class="sf-mobile-empty">加载中...</div>
        <div v-else-if="items.length === 0" class="sf-mobile-empty">当前暂无在线会话</div>
        <div v-for="s in items" :key="s.token_hash" class="sf-mobile-item">
          <div class="sf-mobile-top">
            <div class="flex-row" style="min-width: 0; gap: 6px; flex: 1;">
              <n-tag v-if="s.is_trial" size="small" :bordered="false" type="info">免费试用</n-tag>
              <template v-else>
                <span class="sf-mobile-title mono">{{ s.card_key }}</span>
                <CopyBtn :text="s.card_key" label="已复制卡密" />
              </template>
            </div>
            <span class="mono" style="display: inline-flex; align-items: center; gap: 5px; font-size: 11.5px; color: var(--yq-ink-2); flex-shrink: 0;">
              <span style="width: 6px; height: 6px; border-radius: 50%; background: var(--yq-success-dot);" />
              {{ fmtTime(s.last_seen_at) }}
            </span>
          </div>
          <div class="sf-mobile-meta">
            <span v-if="!s.is_trial">{{ s.card_type || '—' }}</span>
            <span v-if="s.version" class="mono">v{{ s.version }}</span>
            <span class="mono">{{ s.ip || '—' }}</span>
          </div>
          <div class="sf-mobile-actions">
            <div class="flex-row" style="min-width: 0; gap: 4px; flex: 1;">
              <span class="mono muted truncate" style="font-size: 11.5px;">HWID: {{ s.hwid }}</span>
              <CopyBtn :text="s.hwid" label="已复制设备码" />
            </div>
            <n-popconfirm v-if="canKick" @positive-click="kick(s.token_hash)">
              <template #trigger>
                <n-button text size="small" type="error" style="flex-shrink: 0;">强制下线</n-button>
              </template>
              确认强制踢下线该会话？
            </n-popconfirm>
          </div>
        </div>
      </div>

      <n-data-table
        v-else
        :columns="columns"
        :data="items"
        :loading="loading"
        :row-key="(r: any) => r.token_hash"
        :bordered="false"
        :scroll-x="1020"
        flex-height
        remote
      />
      <div v-if="total > 20" class="table-card-footer">
        <span class="muted" style="font-size: 12.5px;">共 {{ total }} 个在线会话</span>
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

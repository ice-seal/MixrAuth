<script setup lang="ts">
import type { DataTableColumns, FormInst, FormRules } from 'naive-ui'
import { Megaphone, Plus, RotateCcw, Search } from 'lucide-vue-next'
import { NButton, NPopconfirm, NSwitch, NTag } from 'naive-ui'
import { fmtTime } from '@/lib/format'
import { consoleApi } from '@/service'
import { useAppStore, useAuthStore } from '@/store'
import { notify } from '@/ui/toast'

type AnnScope = 'client' | 'agent'
type AnnType = 'info' | 'warning' | 'popup'
type StatusFilter = 'all' | 'active' | 'scheduled' | 'expired' | 'disabled'

interface ClientAnnouncement {
  id: number
  app_id: string
  app_name?: string
  title: string
  content: string
  type: AnnType
  enabled: number
  sort: number
  start_at: number | null
  end_at: number | null
  created_at: number
}

interface AgentNotice {
  id: number
  title: string
  content: string
  type: AnnType
  enabled: number
  sort: number
  start_at: number | null
  end_at: number | null
  created_at: number
}

const appStore = useAppStore()
const authStore = useAuthStore()

const canReadClient = computed(() => authStore.hasPerm('cloud:read'))
const canWriteClient = computed(() => authStore.hasPerm('cloud:write'))
const canReadAgent = computed(() => authStore.hasPerm('agents:notices:read'))
const canWriteAgent = computed(() => authStore.hasPerm('agents:notices:write'))

const activeTab = ref<AnnScope>(canReadClient.value ? 'client' : 'agent')
const filterAppId = ref<string>('__all__')
const filterStatus = ref<StatusFilter>('all')
const keyword = ref('')

const hasFilters = computed(() =>
  (activeTab.value === 'client' && filterAppId.value !== '__all__')
  || filterStatus.value !== 'all'
  || Boolean(keyword.value.trim()),
)

function resetFilters() {
  filterAppId.value = '__all__'
  filterStatus.value = 'all'
  keyword.value = ''
}

const clientList = ref<ClientAnnouncement[]>([])
const agentList = ref<AgentNotice[]>([])
const loading = ref(false)
const saving = ref(false)

const TYPE_META: Record<AnnType, { label: string, tagType: 'info' | 'warning' | 'error' }> = {
  info: { label: '普通通知', tagType: 'info' },
  warning: { label: '重要警告', tagType: 'warning' },
  popup: { label: '强弹窗', tagType: 'error' },
}

const typeOptions = [
  { label: '普通通知', value: 'info' },
  { label: '重要警告', value: 'warning' },
  { label: '强弹窗提醒', value: 'popup' },
]

const statusOptions = [
  { label: '全部状态', value: 'all' },
  { label: '生效中', value: 'active' },
  { label: '待生效', value: 'scheduled' },
  { label: '已过期', value: 'expired' },
  { label: '已关闭', value: 'disabled' },
]

const appFilterOptions = computed(() => [
  { label: '全部应用', value: '__all__' },
  ...appStore.apps.map(a => ({
    label: a.name ? `${a.name} (${a.app_id})` : a.app_id,
    value: a.app_id,
  })),
])

const appFormOptions = computed(() =>
  appStore.apps.map(a => ({
    label: a.name ? `${a.name} (${a.app_id})` : a.app_id,
    value: a.app_id,
  })),
)

function computeStatus(item: { enabled: number, start_at: number | null, end_at: number | null }): Exclude<StatusFilter, 'all'> {
  if (!item.enabled)
    return 'disabled'
  const now = Date.now()
  if (item.start_at && item.start_at > now)
    return 'scheduled'
  if (item.end_at && item.end_at <= now)
    return 'expired'
  return 'active'
}

const STATUS_META: Record<Exclude<StatusFilter, 'all'>, { label: string, type: 'success' | 'info' | 'default' }> = {
  active: { label: '生效中', type: 'success' },
  scheduled: { label: '待生效', type: 'info' },
  expired: { label: '已过期', type: 'default' },
  disabled: { label: '已关闭', type: 'default' },
}

function fmtWindow(startAt: number | null, endAt: number | null): string {
  if (!startAt && !endAt)
    return '立即生效 · 长期有效'
  if (startAt && endAt)
    return `${fmtTime(startAt)} → ${fmtTime(endAt)}`
  if (startAt)
    return `${fmtTime(startAt)} 起`
  return `至 ${fmtTime(endAt)} 止`
}

async function loadAll() {
  loading.value = true
  try {
    const tasks: Promise<void>[] = []
    if (canReadClient.value) {
      tasks.push(
        consoleApi.get<ClientAnnouncement[]>('/announcements').then((rows) => {
          clientList.value = rows
        }),
      )
    }
    if (canReadAgent.value) {
      tasks.push(
        consoleApi.get<AgentNotice[]>('/agent-notices').then((rows) => {
          agentList.value = rows
        }),
      )
    }
    await Promise.all(tasks)
  }
  catch (e: any) {
    notify.error(e.message || '加载公告列表失败')
  }
  finally {
    loading.value = false
  }
}

onMounted(() => {
  if (appStore.apps.length === 0 && authStore.hasPerm('apps:read')) {
    appStore.loadApps()
  }
  loadAll()
})

const filteredClientList = computed(() => {
  const kw = keyword.value.trim().toLowerCase()
  return clientList.value.filter((item) => {
    if (filterAppId.value !== '__all__' && item.app_id !== filterAppId.value)
      return false
    if (filterStatus.value !== 'all' && computeStatus(item) !== filterStatus.value)
      return false
    if (kw) {
      const hay = `${item.title} ${item.content} ${item.app_id} ${item.app_name || ''}`.toLowerCase()
      if (!hay.includes(kw))
        return false
    }
    return true
  })
})

const filteredAgentList = computed(() => {
  const kw = keyword.value.trim().toLowerCase()
  return agentList.value.filter((item) => {
    if (filterStatus.value !== 'all' && computeStatus(item) !== filterStatus.value)
      return false
    if (kw) {
      const hay = `${item.title} ${item.content}`.toLowerCase()
      if (!hay.includes(kw))
        return false
    }
    return true
  })
})

// ==================== 统一发布 / 编辑弹窗 ====================
const modalOpen = ref(false)
const formRef = ref<FormInst | null>(null)
const form = reactive({
  id: 0,
  scope: 'client' as AnnScope,
  app_id: '',
  title: '',
  content: '',
  type: 'info' as AnnType,
  sort: 0,
  enabled: true,
  start_at: null as number | null,
  end_at: null as number | null,
})
const formRules = computed<FormRules>(() => ({
  app_id: form.scope === 'client'
    ? [{ required: true, message: '请选择所属应用', trigger: ['blur', 'change'] }]
    : [],
  title: [{ required: true, message: '请输入公告标题', trigger: ['blur', 'input'] }],
  end_at: [
    {
      validator: (_rule, val: number | null) =>
        form.start_at !== null && val !== null && form.start_at >= val
          ? new Error('结束时间必须晚于开始时间')
          : true,
      trigger: ['blur', 'change'],
    },
  ],
}))

const canCreateAny = computed(() => canWriteClient.value || canWriteAgent.value)

function openCreate(preferScope?: AnnScope) {
  const scope: AnnScope = preferScope
    || (activeTab.value === 'agent' && canWriteAgent.value
      ? 'agent'
      : canWriteClient.value
        ? 'client'
        : 'agent')
  const defaultApp
    = filterAppId.value !== '__all__'
      ? filterAppId.value
      : (appStore.currentAppId || appStore.apps[0]?.app_id || '')

  Object.assign(form, {
    id: 0,
    scope,
    app_id: defaultApp,
    title: '',
    content: '',
    type: 'info' as AnnType,
    sort: 0,
    enabled: true,
    start_at: null,
    end_at: null,
  })
  modalOpen.value = true
  nextTick(() => formRef.value?.restoreValidation())
}

function openEdit(scope: AnnScope, row: ClientAnnouncement | AgentNotice) {
  Object.assign(form, {
    id: row.id,
    scope,
    app_id: scope === 'client' ? (row as ClientAnnouncement).app_id : '',
    title: row.title,
    content: row.content || '',
    type: row.type || 'info',
    sort: row.sort ?? 0,
    enabled: Boolean(row.enabled),
    start_at: row.start_at ?? null,
    end_at: row.end_at ?? null,
  })
  modalOpen.value = true
  nextTick(() => formRef.value?.restoreValidation())
}

async function saveForm() {
  try {
    await formRef.value?.validate()
  }
  catch {
    return
  }

  const payload = {
    title: form.title.trim(),
    content: form.content,
    type: form.type,
    enabled: form.enabled,
    sort: Math.floor(form.sort ?? 0),
    start_at: form.start_at,
    end_at: form.end_at,
  }

  saving.value = true
  try {
    if (form.scope === 'client') {
      const encodedApp = encodeURIComponent(form.app_id)
      if (form.id) {
        await consoleApi.put(`/apps/${encodedApp}/announcements/${form.id}`, payload)
      }
      else {
        await consoleApi.post(`/apps/${encodedApp}/announcements`, payload)
      }
    }
    else {
      if (form.id) {
        await consoleApi.put(`/agent-notices/${form.id}`, payload)
      }
      else {
        await consoleApi.post('/agent-notices', payload)
      }
    }
    notify.success(form.id ? '公告已更新' : '公告已发布')
    modalOpen.value = false
    activeTab.value = form.scope
    await loadAll()
  }
  catch (e: any) {
    notify.error(e.message || '保存公告失败')
  }
  finally {
    saving.value = false
  }
}

async function toggleEnabled(scope: AnnScope, row: ClientAnnouncement | AgentNotice, nextVal: boolean) {
  try {
    const payload = {
      title: row.title,
      content: row.content,
      type: row.type,
      enabled: nextVal,
      sort: row.sort,
      start_at: row.start_at,
      end_at: row.end_at,
    }
    if (scope === 'client') {
      const c = row as ClientAnnouncement
      await consoleApi.put(`/apps/${encodeURIComponent(c.app_id)}/announcements/${c.id}`, payload)
    }
    else {
      await consoleApi.put(`/agent-notices/${row.id}`, payload)
    }
    notify.success(nextVal ? '公告已启用' : '公告已关闭')
    await loadAll()
  }
  catch (e: any) {
    notify.error(e.message || '切换状态失败')
  }
}

async function removeRow(scope: AnnScope, row: ClientAnnouncement | AgentNotice) {
  try {
    if (scope === 'client') {
      await consoleApi.del(`/announcements/${row.id}`)
    }
    else {
      await consoleApi.del(`/agent-notices/${row.id}`)
    }
    notify.success('公告已删除')
    await loadAll()
  }
  catch (e: any) {
    notify.error(e.message || '删除失败')
  }
}

function buildColumns(scope: AnnScope): DataTableColumns<any> {
  const canWrite = scope === 'client' ? canWriteClient.value : canWriteAgent.value
  const cols: DataTableColumns<any> = [
    {
      title: '公告标题与正文',
      key: 'title',
      minWidth: 260,
      ellipsis: { tooltip: true },
      render: (r) =>
        h('div', { style: 'min-width: 0;' }, [
          h('div', { style: 'font-size: 13.5px; font-weight: 600; color: var(--yq-ink); line-height: 1.35;' }, r.title),
          h(
            'div',
            {
              class: 'text-secondary truncate',
              style: 'font-size: 12px; margin-top: 2px; max-width: 440px;',
            },
            r.content || '（无正文内容）',
          ),
        ]),
    },
  ]

  if (scope === 'client') {
    cols.push({
      title: '所属应用',
      key: 'app_id',
      width: 156,
      ellipsis: { tooltip: true },
      render: (r: ClientAnnouncement) =>
        h('div', { style: 'display: inline-flex; align-items: center; gap: 6px; min-width: 0;' }, [
          h('span', { style: 'font-size: 12.5px; font-weight: 500;' }, r.app_name || r.app_id),
          h(NTag, { size: 'tiny', bordered: false, class: 'mono' }, () => r.app_id),
        ]),
    })
  }

  cols.push(
    {
      title: '展示类型',
      key: 'type',
      width: 98,
      render: (r) => {
        const meta = TYPE_META[r.type as AnnType] ?? TYPE_META.info
        return h(NTag, { size: 'small', bordered: false, type: meta.tagType }, () => meta.label)
      },
    },
    {
      title: '生效状态',
      key: 'status',
      width: 92,
      render: (r) => {
        const st = computeStatus(r)
        const meta = STATUS_META[st]
        return h(NTag, { size: 'small', bordered: false, type: meta.type }, () => meta.label)
      },
    },
    {
      title: '生效时间窗口',
      key: 'schedule',
      width: 224,
      ellipsis: { tooltip: true },
      render: (r) =>
        h(
          'span',
          { class: r.start_at || r.end_at ? 'mono text-secondary' : 'muted', style: 'font-size: 12px;' },
          fmtWindow(r.start_at ?? null, r.end_at ?? null),
        ),
    },
    {
      title: '排序',
      key: 'sort',
      width: 72,
      render: r => h('span', { class: 'mono text-secondary', style: 'font-size: 12.5px;' }, String(r.sort ?? 0)),
    },
    {
      title: '启用',
      key: 'enabled',
      width: 72,
      render: r =>
        h(NSwitch, {
          size: 'small',
          value: Boolean(r.enabled),
          disabled: !canWrite,
          onUpdateValue: (val: boolean) => toggleEnabled(scope, r, val),
        }),
    },
    {
      title: '操作',
      key: 'actions',
      width: 112,
      align: 'right',
      fixed: 'right',
      render: r =>
        canWrite
          ? h('div', { style: 'display: inline-flex; gap: 12px; white-space: nowrap;' }, [
              h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => openEdit(scope, r) }, () => '编辑'),
              h(
                NPopconfirm,
                { onPositiveClick: () => removeRow(scope, r) },
                {
                  trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '删除'),
                  default: () => `确认删除公告「${r.title}」？`,
                },
              ),
            ])
          : h('span', { class: 'muted', style: 'font-size: 12px;' }, '只读'),
    },
  )

  return cols
}

const clientColumns = computed(() => buildColumns('client'))
const agentColumns = computed(() => buildColumns('agent'))
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">公告中心</h1>
        <p class="page-head-sub">统一发布与排期管理客户端（SDK）公告及全平台代理商公告</p>
      </div>
      <div class="toolbar-group">
        <n-button v-if="canCreateAny" type="primary" @click="openCreate()">
          <template #icon><n-icon :size="15"><Plus /></n-icon></template>
          发布公告
        </n-button>
      </div>
    </div>

    <n-card bordered class="table-card-fill">
      <div class="table-toolbar has-tabs">
        <n-tabs v-model:value="activeTab" type="line" size="small" class="table-toolbar-tabs">
          <n-tab v-if="canReadClient" name="client">
            客户端公告
            <span class="mono muted" style="font-size: 12px; margin-left: 6px;">{{ clientList.length }}</span>
          </n-tab>
          <n-tab v-if="canReadAgent" name="agent">
            代理端公告
            <span class="mono muted" style="font-size: 12px; margin-left: 6px;">{{ agentList.length }}</span>
          </n-tab>
        </n-tabs>

        <div class="table-toolbar-right">
          <n-select
            v-if="activeTab === 'client'"
            v-model:value="filterAppId"
            :options="appFilterOptions"
            size="small"
            style="width: 176px;"
          />
          <n-select
            v-model:value="filterStatus"
            :options="statusOptions"
            size="small"
            style="width: 108px;"
          />
          <n-input
            v-model:value="keyword"
            size="small"
            clearable
            placeholder="搜索标题或正文"
            style="width: 184px;"
          >
            <template #prefix>
              <n-icon :size="13" class="muted"><Search /></n-icon>
            </template>
          </n-input>
          <n-button v-if="hasFilters" size="small" quaternary @click="resetFilters">
            <template #icon><n-icon :size="13"><RotateCcw /></n-icon></template>
            重置
          </n-button>
        </div>
      </div>

      <n-data-table
        v-if="activeTab === 'client'"
        :columns="clientColumns"
        :data="filteredClientList"
        :loading="loading"
        :row-key="(r: ClientAnnouncement) => `c-${r.id}`"
        :bordered="false"
        :scroll-x="980"
        flex-height
      />

      <n-data-table
        v-else
        :columns="agentColumns"
        :data="filteredAgentList"
        :loading="loading"
        :row-key="(r: AgentNotice) => `a-${r.id}`"
        :bordered="false"
        :scroll-x="860"
        flex-height
      />
    </n-card>

    <!-- 统一发布 / 编辑公告弹窗 -->
    <n-modal
      v-model:show="modalOpen"
      preset="card"
      :title="form.id ? '编辑公告' : '发布公告'"
      style="width: 560px; max-width: 94vw;"
    >
      <n-form ref="formRef" :model="form" :rules="formRules" label-placement="top" size="small">
        <n-form-item label="发布受众">
          <n-radio-group v-model:value="form.scope" :disabled="Boolean(form.id)">
            <n-radio-button v-if="canWriteClient" value="client">
              客户端公告（下发至 SDK）
            </n-radio-button>
            <n-radio-button v-if="canWriteAgent" value="agent">
              代理端公告（全平台代理可见）
            </n-radio-button>
          </n-radio-group>
        </n-form-item>

        <n-form-item v-if="form.scope === 'client'" label="所属应用" path="app_id">
          <n-select
            v-model:value="form.app_id"
            :options="appFormOptions"
            :disabled="Boolean(form.id)"
            placeholder="选择下发公告的目标应用"
          />
        </n-form-item>

        <n-form-item label="公告标题" path="title">
          <n-input v-model:value="form.title" :maxlength="120" placeholder="输入简明清晰的公告标题" />
        </n-form-item>

        <div class="grid-2-col">
          <n-form-item label="展示类型">
            <n-select v-model:value="form.type" :options="typeOptions" />
          </n-form-item>
          <n-form-item label="排序权重（数值越小越靠前）">
            <n-input-number v-model:value="form.sort" :min="-9999" :max="9999" style="width: 100%;" />
          </n-form-item>
        </div>

        <div class="grid-2-col">
          <n-form-item label="开始生效时间（留空立即生效）">
            <n-date-picker
              v-model:value="form.start_at"
              type="datetime"
              clearable
              style="width: 100%;"
              placeholder="立即生效"
            />
          </n-form-item>
          <n-form-item label="截止失效时间（留空长期有效）" path="end_at">
            <n-date-picker
              v-model:value="form.end_at"
              type="datetime"
              clearable
              style="width: 100%;"
              placeholder="长期有效"
            />
          </n-form-item>
        </div>

        <n-form-item label="正文内容">
          <n-input
            v-model:value="form.content"
            type="textarea"
            :rows="5"
            :maxlength="5000"
            show-count
            placeholder="支持换行排版；代理端强弹窗类型将在代理登录后自动弹窗提醒一次"
          />
        </n-form-item>

        <div class="soft-panel flex-between">
          <div class="flex-row" style="gap: 10px;">
            <n-icon :size="16" class="text-primary"><Megaphone /></n-icon>
            <div>
              <div style="font-size: 13px; font-weight: 500; color: var(--yq-ink);">启用此公告</div>
              <div class="muted" style="font-size: 12px;">开启后在生效时间窗口内自动展示</div>
            </div>
          </div>
          <n-switch v-model:value="form.enabled" />
        </div>
      </n-form>

      <template #footer>
        <div style="display: flex; justify-content: flex-end; gap: 8px;">
          <n-button secondary @click="modalOpen = false">取消</n-button>
          <n-button type="primary" :loading="saving" @click="saveForm">
            {{ form.id ? '保存修改' : '确认发布' }}
          </n-button>
        </div>
      </template>
    </n-modal>
  </div>
</template>

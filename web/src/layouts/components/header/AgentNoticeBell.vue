<script setup lang="ts">
import { Bell, Megaphone } from 'lucide-vue-next'
import { fmtTime } from '@/lib/format'
import { consoleApi } from '@/service'
import { useAppStore, useAuthStore } from '@/store'

interface ActiveAgentNotice {
  id: number
  title: string
  content: string
  type: 'info' | 'warning' | 'popup'
  created_at: number
}

const appStore = useAppStore()
const authStore = useAuthStore()

const notices = ref<ActiveAgentNotice[]>([])
const drawerOpen = ref(false)
const popupOpen = ref(false)
const popupItems = ref<ActiveAgentNotice[]>([])
const readIds = ref<number[]>([])

const TYPE_META: Record<string, { label: string, tagType: 'info' | 'warning' | 'error' }> = {
  info: { label: '普通通知', tagType: 'info' },
  warning: { label: '重要警告', tagType: 'warning' },
  popup: { label: '强弹窗', tagType: 'error' },
}

function readStorageKey(prefix: string): string {
  const uid = authStore.userInfo?.id ?? 0
  return `mixrauth_agent_${prefix}_${uid}`
}

function loadIdSet(prefix: string): number[] {
  try {
    const raw = localStorage.getItem(readStorageKey(prefix))
    if (!raw)
      return []
    const parsed = JSON.parse(raw)
    return Array.isArray(parsed) ? parsed.filter((x): x is number => typeof x === 'number') : []
  }
  catch {
    return []
  }
}

function saveIdSet(prefix: string, ids: number[]) {
  try {
    const unique = Array.from(new Set(ids)).slice(-200)
    localStorage.setItem(readStorageKey(prefix), JSON.stringify(unique))
  }
  catch {
    // 忽略受限存储环境
  }
}

const unreadCount = computed(() => {
  const seen = new Set(readIds.value)
  return notices.value.filter(n => !seen.has(n.id)).length
})

async function fetchNotices() {
  if (!authStore.isAgent || !authStore.isLogin) {
    notices.value = []
    popupItems.value = []
    popupOpen.value = false
    return
  }
  readIds.value = loadIdSet('read_notices')
  const ackedPopups = new Set(loadIdSet('ack_popups'))
  try {
    const list = await consoleApi.get<ActiveAgentNotice[]>('/agent-notices/active')
    notices.value = Array.isArray(list) ? list : []
    const pendingPopups = notices.value.filter(n => n.type === 'popup' && !ackedPopups.has(n.id))
    if (pendingPopups.length > 0) {
      popupItems.value = pendingPopups
      popupOpen.value = true
    }
  }
  catch {
    // 静默忽略，不影响主工作流
  }
}

function openDrawer() {
  drawerOpen.value = true
  if (notices.value.length > 0) {
    const merged = Array.from(new Set([...readIds.value, ...notices.value.map(n => n.id)]))
    readIds.value = merged
    saveIdSet('read_notices', merged)
  }
}

function acknowledgePopups() {
  const ids = popupItems.value.map(n => n.id)
  if (ids.length > 0) {
    const nextAck = Array.from(new Set([...loadIdSet('ack_popups'), ...ids]))
    saveIdSet('ack_popups', nextAck)
    const nextRead = Array.from(new Set([...readIds.value, ...ids]))
    readIds.value = nextRead
    saveIdSet('read_notices', nextRead)
  }
  popupOpen.value = false
}

function syncReadIdsFromStorage() {
  if (!authStore.isAgent)
    return
  readIds.value = loadIdSet('read_notices')
}

onMounted(() => {
  window.addEventListener('mixrauth:notices-read', syncReadIdsFromStorage)
})

onUnmounted(() => {
  window.removeEventListener('mixrauth:notices-read', syncReadIdsFromStorage)
})

watch(
  () => [authStore.isAgent, authStore.userInfo?.id] as const,
  () => {
    fetchNotices()
  },
  { immediate: true },
)
</script>

<template>
  <template v-if="authStore.isAgent">
    <n-tooltip trigger="hover">
      <template #trigger>
        <n-badge :value="unreadCount" :max="99" :show="unreadCount > 0" :offset="[-4, 4]">
          <n-button quaternary circle size="small" aria-label="平台公告" @click="openDrawer">
            <template #icon>
              <n-icon :size="15">
                <Bell />
              </n-icon>
            </template>
          </n-button>
        </n-badge>
      </template>
      平台公告{{ unreadCount > 0 ? `（${unreadCount} 条未读）` : '' }}
    </n-tooltip>

    <!-- 代理端公告抽屉（手机端底部 Sheet） -->
    <n-drawer
      v-model:show="drawerOpen"
      :placement="appStore.isMobile ? 'bottom' : 'right'"
      :width="appStore.isMobile ? undefined : 420"
      :height="appStore.isMobile ? '78vh' : undefined"
      style="max-width: 100vw;"
    >
      <n-drawer-content title="平台公告" closable>
        <div v-if="notices.length > 0" class="flex-col" style="gap: 12px;">
          <div v-for="n in notices" :key="n.id" class="soft-panel" style="padding: 12px 14px;">
            <div class="flex-between" style="gap: 8px;">
              <div class="flex-row" style="gap: 6px; min-width: 0;">
                <n-tag
                  size="tiny"
                  :bordered="false"
                  :type="(TYPE_META[n.type] ?? TYPE_META.info).tagType"
                >
                  {{ (TYPE_META[n.type] ?? TYPE_META.info).label }}
                </n-tag>
                <strong class="truncate" style="font-size: 13.5px; color: var(--yq-ink);">{{ n.title }}</strong>
              </div>
              <span class="mono muted" style="font-size: 11px; flex-shrink: 0;">{{ fmtTime(n.created_at) }}</span>
            </div>
            <p
              v-if="n.content"
              class="text-secondary"
              style="margin: 8px 0 0; font-size: 12.5px; line-height: 1.6; white-space: pre-line;"
            >
              {{ n.content }}
            </p>
          </div>
        </div>
        <n-empty v-else description="暂无平台公告" style="padding: 48px 0;" />
      </n-drawer-content>
    </n-drawer>

    <!-- 代理端强弹窗公告（每条仅自动提醒一次） -->
    <n-modal
      v-model:show="popupOpen"
      preset="card"
      :mask-closable="false"
      style="width: 500px; max-width: 92vw;"
      @close="acknowledgePopups"
    >
      <template #header>
        <div class="flex-row" style="gap: 8px;">
          <n-icon :size="17" class="text-danger"><Megaphone /></n-icon>
          <span>平台重要公告</span>
        </div>
      </template>

      <div class="flex-col" style="gap: 12px; max-height: 55vh; overflow-y: auto;">
        <div v-for="n in popupItems" :key="n.id" class="soft-panel" style="padding: 12px 14px;">
          <div class="flex-between" style="gap: 8px;">
            <strong style="font-size: 14px; color: var(--yq-ink);">{{ n.title }}</strong>
            <span class="mono muted" style="font-size: 11.5px; flex-shrink: 0;">{{ fmtTime(n.created_at) }}</span>
          </div>
          <p
            v-if="n.content"
            class="text-secondary"
            style="margin: 8px 0 0; font-size: 13px; line-height: 1.65; white-space: pre-line;"
          >
            {{ n.content }}
          </p>
        </div>
      </div>

      <template #footer>
        <div style="display: flex; justify-content: flex-end;">
          <n-button type="primary" @click="acknowledgePopups">我已知晓</n-button>
        </div>
      </template>
    </n-modal>
  </template>
</template>

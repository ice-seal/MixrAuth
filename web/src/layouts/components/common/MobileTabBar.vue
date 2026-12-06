<script setup lang="ts">
import type { Component } from 'vue'
import {
  Boxes,
  KeyRound,
  LayoutDashboard,
  Menu,
  PlusCircle,
  ReceiptText,
  ShieldCheck,
  Users,
} from 'lucide-vue-next'
import { useAuthStore } from '@/store'

const emit = defineEmits<{
  (e: 'open-more'): void
}>()

const route = useRoute()
const router = useRouter()
const authStore = useAuthStore()

interface TabItem {
  key: string
  path?: string
  label: string
  icon: Component
  isMore?: boolean
}

const tabs = computed<TabItem[]>(() => {
  const list: TabItem[] = []
  if (authStore.isAgent) {
    list.push({ key: '/dashboard', path: '/dashboard', label: '工作台', icon: LayoutDashboard })
    if (authStore.hasPerm('cards:make'))
      list.push({ key: '/make-cards', path: '/make-cards', label: '制卡', icon: PlusCircle })
    if (authStore.hasPerm('agents:read'))
      list.push({ key: '/agents', path: '/agents', label: '代理', icon: Users })
    if (authStore.hasPerm('balance_logs:read'))
      list.push({ key: '/balance-logs', path: '/balance-logs', label: '流水', icon: ReceiptText })
  }
  else {
    list.push({ key: '/dashboard', path: '/dashboard', label: '概览', icon: LayoutDashboard })
    if (authStore.hasPerm('apps:read'))
      list.push({ key: '/cards', path: '/cards', label: '卡密', icon: KeyRound })
    if (authStore.hasPerm('security:read'))
      list.push({ key: '/security', path: '/security', label: '风控', icon: ShieldCheck })
    if (authStore.hasPerm('apps:read'))
      list.push({ key: '/apps', path: '/apps', label: '应用', icon: Boxes })
  }
  list.push({ key: '__more__', label: '更多', icon: Menu, isMore: true })
  return list
})

const pinnedPaths = computed(() => new Set(tabs.value.map(t => t.path).filter(Boolean)))

function isActive(t: TabItem): boolean {
  if (t.isMore)
    return !pinnedPaths.value.has(route.path)
  return route.path === t.path
}

function handleTap(t: TabItem) {
  if (t.isMore) {
    emit('open-more')
    return
  }
  if (t.path && route.path !== t.path)
    router.push(t.path)
}
</script>

<template>
  <nav class="sf-ios-tabbar" aria-label="移动端主导航">
    <button
      v-for="t in tabs"
      :key="t.key"
      type="button"
      class="sf-ios-tab"
      :class="{ 'is-active': isActive(t) }"
      @click="handleTap(t)"
    >
      <component :is="t.icon" :size="20" :stroke-width="isActive(t) ? 2.2 : 1.85" />
      <span class="sf-ios-tab-label">{{ t.label }}</span>
    </button>
  </nav>
</template>

<style scoped>
.sf-ios-tabbar {
  position: fixed;
  left: 0;
  right: 0;
  bottom: 0;
  z-index: 40;
  display: flex;
  align-items: stretch;
  justify-content: space-around;
  min-height: calc(56px + env(safe-area-inset-bottom, 0px));
  padding: 5px 6px calc(5px + env(safe-area-inset-bottom, 0px));
  background-color: var(--yq-topbar-glass);
  backdrop-filter: blur(28px) saturate(185%);
  -webkit-backdrop-filter: blur(28px) saturate(185%);
  border-top: 0.5px solid var(--yq-border);
  box-shadow: 0 -2px 12px rgba(0, 0, 0, 0.04);
}

.sf-ios-tab {
  flex: 1;
  min-width: 0;
  border: none;
  background: transparent;
  display: flex;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  gap: 3px;
  padding: 3px 2px;
  border-radius: 10px;
  color: var(--yq-ink-3);
  cursor: pointer;
  user-select: none;
  -webkit-tap-highlight-color: transparent;
  transition: color 150ms ease, transform 110ms ease;
}

.sf-ios-tab:active {
  transform: scale(0.92);
}

.sf-ios-tab.is-active {
  color: var(--yq-primary);
}

.sf-ios-tab-label {
  font-size: 11px;
  font-weight: 500;
  line-height: 1.1;
  letter-spacing: 0.01em;
}

.sf-ios-tab.is-active .sf-ios-tab-label {
  font-weight: 600;
}
</style>

<script setup lang="ts">
import { useAppStore, useAuthStore } from '@/store'

const route = useRoute()
const appStore = useAppStore()
const authStore = useAuthStore()

const groupTitle = computed(() => {
  if (authStore.isAgent)
    return '代理工作台'
  const grp = (route.meta as any)?.group
  if (grp === 'workspace')
    return '应用工作区'
  if (grp === 'platform')
    return '平台管理'
  return '控制台'
})

const pageTitle = computed(() => {
  if (authStore.isAgent && route.path === '/dashboard')
    return '工作台概览'
  const rawTitle = (route.meta as any)?.title as string | undefined
  if (route.name)
    return String(rawTitle || route.name)
  return '控制台'
})
</script>

<template>
  <nav v-if="appStore.showBreadcrumb" class="yq-crumb" aria-label="面包屑导航">
    <span class="yq-crumb-group">{{ groupTitle }}</span>
    <span class="yq-crumb-sep">/</span>
    <span class="yq-crumb-current">
      <nova-icon v-if="appStore.showBreadcrumbIcon && route.meta?.icon" :icon="String(route.meta.icon)" :size="15" />
      <span>{{ pageTitle }}</span>
    </span>
  </nav>
</template>

<style scoped>
.yq-crumb {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  font-size: 13.5px;
  line-height: 1;
  white-space: nowrap;
}

.yq-crumb-group {
  color: var(--yq-ink-3);
}

.yq-crumb-sep {
  color: var(--yq-border);
  font-size: 13px;
}

.yq-crumb-current {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  color: var(--yq-ink);
  font-weight: 500;
}
</style>

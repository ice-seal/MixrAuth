<script setup lang="ts">
import { useAppStore, useRouteStore } from '@/store'

const appStore = useAppStore()
const routeStore = useRouteStore()
</script>

<template>
  <n-el
    class="h-full min-h-0 flex flex-col overflow-auto yq-content-shell"
    :class="[
      appStore.layoutMode === 'full-content'
        ? 'p-0'
        : appStore.isMobile
          ? 'p-14px'
          : 'sf-content-pad',
    ]"
  >
    <router-view v-slot="{ Component, route }">
      <transition :name="appStore.transitionAnimation" mode="out-in">
        <keep-alive :include="routeStore.cacheRoutes">
          <component :is="Component" v-if="appStore.loadFlag" :key="route.fullPath" />
        </keep-alive>
      </transition>
    </router-view>
  </n-el>
</template>

<style scoped>
.yq-content-shell {
  background-color: var(--yq-canvas);
}

.sf-content-pad {
  padding: 22px 26px;
}
</style>

<script setup lang="ts">
import { useAppStore, useRouteStore } from '@/store'

const route = useRoute()
const appStore = useAppStore()
const routeStore = useRouteStore()
const shellRef = ref<{ $el?: HTMLElement } | null>(null)

watch(
  () => route.fullPath,
  () => {
    nextTick(() => {
      shellRef.value?.$el?.scrollTo({ top: 0 })
    })
  },
)
</script>

<template>
  <n-el
    ref="shellRef"
    class="h-full min-h-0 flex flex-col overflow-auto yq-content-shell"
    :class="[
      appStore.layoutMode === 'full-content'
        ? 'p-0'
        : appStore.isMobile
          ? 'sf-content-mobile'
          : 'sf-content-pad',
    ]"
  >
    <router-view v-slot="{ Component, route: currentRoute }">
      <transition :name="appStore.transitionAnimation" mode="out-in">
        <keep-alive :include="routeStore.cacheRoutes">
          <component :is="Component" v-if="appStore.loadFlag" :key="currentRoute.fullPath" />
        </keep-alive>
      </transition>
    </router-view>
  </n-el>
</template>

<style scoped>
.yq-content-shell {
  background-color: var(--yq-canvas);
  -webkit-overflow-scrolling: touch;
}

.sf-content-pad {
  padding: 22px 26px;
}

.sf-content-mobile {
  padding: 14px 14px calc(76px + env(safe-area-inset-bottom, 0px));
}
</style>

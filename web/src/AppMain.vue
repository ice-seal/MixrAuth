<script setup lang="ts">
import type { App } from 'vue'
import { darkTheme } from 'naive-ui'
import { installRouter } from '@/router'
import { installPinia, useAppStore } from '@/store'
import { syncYingqingCssVars } from '@/theme/yingqing'
import { naiveI18nOptions } from '@/utils'

const initializationPromise = (async () => {
  const app = getCurrentInstance()?.appContext.app
  if (!app)
    throw new Error('Failed to get app instance')

  await installPinia(app)
  await installRouter(app)

  const modules = import.meta.glob<{ install: (app: App) => void }>('./modules/*.ts', { eager: true })
  Object.values(modules).forEach(module => app.use(module))

  return true
})()

await initializationPromise

const appStore = useAppStore()
appStore.applyShellDefaultsOnce()

watch(
  () => [appStore.dark, appStore.primaryColor] as const,
  ([isDark, color]) => {
    syncYingqingCssVars(isDark, color)
  },
  { immediate: true },
)

const naiveLocale = computed(() => {
  return naiveI18nOptions[appStore.lang] ? naiveI18nOptions[appStore.lang] : naiveI18nOptions.zhCN
})
</script>

<template>
  <n-config-provider
    class="wh-full"
    inline-theme-disabled
    :theme="appStore.dark ? darkTheme : null"
    :locale="naiveLocale.locale"
    :date-locale="naiveLocale.dateLocale"
    :theme-overrides="appStore.theme"
  >
    <n-global-style />
    <naive-provider>
      <router-view />
      <Watermark :show-watermark="appStore.showWatermark" />
    </naive-provider>
  </n-config-provider>
</template>

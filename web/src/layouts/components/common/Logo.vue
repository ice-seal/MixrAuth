<script setup lang="ts">
import { useAppStore } from '@/store'

const router = useRouter()
const appStore = useAppStore()

const hideLogoText = computed(() => {
  if (['sidebar', 'mixed-sidebar', 'horizontal'].includes(appStore.layoutMode))
    return false
  if (['two-column', 'mixed-two-column'].includes(appStore.layoutMode))
    return true
  return appStore.collapsed
})
</script>

<template>
  <div
    class="h-56px flex-center cursor-pointer gap-2.5 p-x-3 select-none"
    @click="router.push('/dashboard')"
  >
    <div
      class="w-28px h-28px rounded-6px flex-center shrink-0 font-bold text-13px text-white"
      style="background: linear-gradient(135deg, var(--yq-primary), var(--yq-primary-hover));"
    >
      M
    </div>
    <span
      v-show="!hideLogoText"
      class="text-16px font-600 tracking-tight text-ellipsis overflow-hidden whitespace-nowrap"
    >
      {{ appStore.brandName }}
    </span>
  </div>
</template>

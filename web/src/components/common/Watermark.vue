<script setup lang="ts">
import { useAppStore, useAuthStore } from '@/store'

interface Props {
  showWatermark: boolean
  text?: string
}

const props = defineProps<Props>()
const appStore = useAppStore()
const authStore = useAuthStore()

const content = computed(() =>
  props.text || `${appStore.brandName} · ${authStore.userInfo?.username || ''}`.trim(),
)
</script>

<template>
  <n-watermark
    v-if="props.showWatermark"
    :content="content"
    cross
    fullscreen
    :font-size="15"
    :line-height="16"
    :width="360"
    :height="360"
    :x-offset="12"
    :y-offset="60"
    :rotate="-15"
  />
</template>

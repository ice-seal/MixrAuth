<script setup lang="ts">
import { resolveIconComponent } from '@/utils/icon'

interface IconProps {
  /* 图标名称 */
  icon?: string
  /* 图标颜色 */
  color?: string
  /* 图标大小 */
  size?: number
  /* 图标深度 */
  depth?: 1 | 2 | 3 | 4 | 5
}
const { size = 18, icon } = defineProps<IconProps>()

const staticComp = computed(() => resolveIconComponent(icon))
</script>

<template>
  <n-icon
    v-if="icon && staticComp"
    :size="size"
    :depth="depth"
    :color="color"
  >
    <component :is="staticComp" />
  </n-icon>
</template>

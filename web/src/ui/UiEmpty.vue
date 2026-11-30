<script setup lang="ts">
import { Inbox } from 'lucide-vue-next';
defineProps<{ title?: string; description?: string }>();
</script>

<template>
  <div class="flex flex-col items-center justify-center py-14 text-center">
    <div class="flex h-11 w-11 items-center justify-center rounded-xl border border-zinc-200 bg-zinc-50 text-zinc-400 dark:border-zinc-800 dark:bg-zinc-900">
      <Inbox class="h-5 w-5" />
    </div>
    <p class="mt-3 text-sm font-medium text-zinc-700 dark:text-zinc-300">{{ title || '暂无数据' }}</p>
    <p v-if="description" class="mt-1 text-xs text-zinc-500 dark:text-zinc-400">{{ description }}</p>
    <div v-if="$slots.default" class="mt-4">
      <slot />
    </div>
  </div>
</template>

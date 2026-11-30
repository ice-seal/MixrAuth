<script setup lang="ts">
import { Inbox } from 'lucide-vue-next';
defineProps<{ title?: string; description?: string }>();
</script>

<template>
  <div class="flex flex-col items-center justify-center px-6 py-14 text-center">
    <div class="flex h-10 w-10 items-center justify-center rounded-[10px] border border-[var(--mx-border)] bg-[var(--mx-surface-subtle)] text-[var(--mx-ink-muted)]">
      <Inbox class="h-4.5 w-4.5" />
    </div>
    <p class="mt-3 text-[13px] font-medium text-[var(--mx-ink)]">{{ title || '暂无数据' }}</p>
    <p v-if="description" class="mt-1 max-w-xs text-xs leading-relaxed text-[var(--mx-ink-muted)]">{{ description }}</p>
    <div v-if="$slots.default" class="mt-4">
      <slot />
    </div>
  </div>
</template>

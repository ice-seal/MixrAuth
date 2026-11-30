<script setup lang="ts">
import { computed } from 'vue';
import { ChevronLeft, ChevronRight } from 'lucide-vue-next';

const props = defineProps<{ page: number; pageSize: number; total: number }>();
const emit = defineEmits<{ change: [page: number] }>();

const totalPages = computed(() => Math.max(1, Math.ceil(props.total / props.pageSize)));
</script>

<template>
  <div v-if="total > 0" class="flex items-center justify-between border-t border-zinc-100 px-4 py-3 text-xs text-zinc-500 dark:border-zinc-800/80 dark:text-zinc-400">
    <span>共 {{ total }} 条 · 第 {{ page }} / {{ totalPages }} 页</span>
    <div class="flex items-center gap-1.5">
      <button
        class="ui-btn ui-btn-secondary !px-2 !py-1 text-xs"
        :disabled="page <= 1"
        @click="emit('change', page - 1)"
      >
        <ChevronLeft class="h-3.5 w-3.5" /> 上一页
      </button>
      <button
        class="ui-btn ui-btn-secondary !px-2 !py-1 text-xs"
        :disabled="page >= totalPages"
        @click="emit('change', page + 1)"
      >
        下一页 <ChevronRight class="h-3.5 w-3.5" />
      </button>
    </div>
  </div>
</template>

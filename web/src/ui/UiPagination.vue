<script setup lang="ts">
import { computed } from 'vue';
import { ChevronLeft, ChevronRight } from 'lucide-vue-next';

const props = defineProps<{ page: number; pageSize: number; total: number }>();
const emit = defineEmits<{ change: [page: number] }>();

const totalPages = computed(() => Math.max(1, Math.ceil(props.total / props.pageSize)));
const rangeStart = computed(() => (props.page - 1) * props.pageSize + 1);
const rangeEnd = computed(() => Math.min(props.total, props.page * props.pageSize));
</script>

<template>
  <div v-if="total > 0" class="ui-card-footer text-xs text-[var(--mx-ink-secondary)]">
    <span class="tabular-nums">
      显示 <strong class="font-mono font-medium text-[var(--mx-ink)]">{{ rangeStart }}–{{ rangeEnd }}</strong> 条，共
      <strong class="font-mono font-medium text-[var(--mx-ink)]">{{ total }}</strong> 条
    </span>
    <div class="flex items-center gap-1.5">
      <button
        type="button"
        class="ui-btn ui-btn-secondary ui-btn-sm"
        :disabled="page <= 1"
        @click="emit('change', page - 1)"
      >
        <ChevronLeft class="h-3.5 w-3.5" /> 上一页
      </button>
      <span class="px-2 font-mono text-xs text-[var(--mx-ink-secondary)]">
        {{ page }} / {{ totalPages }}
      </span>
      <button
        type="button"
        class="ui-btn ui-btn-secondary ui-btn-sm"
        :disabled="page >= totalPages"
        @click="emit('change', page + 1)"
      >
        下一页 <ChevronRight class="h-3.5 w-3.5" />
      </button>
    </div>
  </div>
</template>

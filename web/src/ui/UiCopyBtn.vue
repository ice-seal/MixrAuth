<script setup lang="ts">
import { ref } from 'vue';
import { Copy, Check } from 'lucide-vue-next';
import { copyText } from '@/lib/format';

const props = withDefaults(
  defineProps<{
    text: string;
    toast?: string;
    label?: string;
    size?: 'xs' | 'sm' | 'md';
    variant?: 'ghost' | 'secondary';
  }>(),
  { toast: '已复制到剪贴板', size: 'sm', variant: 'ghost' },
);

const copied = ref(false);
let timer: number | undefined;

async function handleCopy() {
  if (!props.text) return;
  await copyText(props.text, props.toast);
  copied.value = true;
  if (timer) window.clearTimeout(timer);
  timer = window.setTimeout(() => {
    copied.value = false;
  }, 1500);
}
</script>

<template>
  <button
    type="button"
    class="ui-btn"
    :class="[
      variant === 'secondary' ? 'ui-btn-secondary' : 'ui-btn-ghost',
      size === 'xs' ? '!h-6 !w-6 !p-0 !rounded-[5px]' : size === 'sm' ? (label ? 'ui-btn-sm' : 'ui-btn-sm ui-btn-icon') : (label ? '' : 'ui-btn-icon'),
      copied ? '!text-[#15803D] dark:!text-[#34D399]' : '',
    ]"
    :title="copied ? '已复制' : toast"
    @click.stop="handleCopy"
  >
    <Check v-if="copied" class="h-3.5 w-3.5 shrink-0" />
    <Copy v-else class="h-3.5 w-3.5 shrink-0" />
    <span v-if="label">{{ copied ? '已复制' : label }}</span>
  </button>
</template>

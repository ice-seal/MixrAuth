<script setup lang="ts">
import { ref } from 'vue';
import { NButton, NIcon, NTooltip } from 'naive-ui';
import { Check, Copy } from 'lucide-vue-next';
import { copyText } from '@/lib/format';

const props = withDefaults(
  defineProps<{
    text: string;
    label?: string;
    tooltip?: string;
    buttonText?: string;
    size?: 'tiny' | 'small' | 'medium';
    secondary?: boolean;
  }>(),
  {
    label: '已复制到剪贴板',
    tooltip: '复制',
    buttonText: '',
    size: 'tiny',
    secondary: false,
  },
);

const copied = ref(false);
let timer: ReturnType<typeof setTimeout> | null = null;

async function handleCopy() {
  await copyText(props.text, props.label);
  copied.value = true;
  if (timer) clearTimeout(timer);
  timer = setTimeout(() => {
    copied.value = false;
  }, 1500);
}
</script>

<template>
  <NTooltip :disabled="Boolean(buttonText)">
    <template #trigger>
      <NButton
        :size="size"
        :quaternary="!secondary && !buttonText"
        :secondary="secondary"
        :type="copied ? 'success' : 'default'"
        @click.stop="handleCopy"
      >
        <template #icon>
          <NIcon :size="14">
            <Check v-if="copied" />
            <Copy v-else />
          </NIcon>
        </template>
        <template v-if="buttonText">{{ copied ? '已复制' : buttonText }}</template>
      </NButton>
    </template>
    {{ copied ? '已复制' : tooltip }}
  </NTooltip>
</template>

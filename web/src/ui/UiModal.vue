<script setup lang="ts">
import { onMounted, onUnmounted, watch } from 'vue';
import { X } from 'lucide-vue-next';

const props = withDefaults(
  defineProps<{
    open: boolean;
    title: string;
    subtitle?: string;
    size?: 'sm' | 'md' | 'lg' | 'xl';
  }>(),
  { size: 'md' },
);
const emit = defineEmits<{ close: [] }>();

/* 严格三档宽度：compact 420px / standard 540px / editor 720px */
const widthClass: Record<string, string> = {
  sm: 'max-w-[420px]',
  md: 'max-w-[540px]',
  lg: 'max-w-[720px]',
  xl: 'max-w-[820px]',
};

function onKey(e: KeyboardEvent) {
  if (e.key === 'Escape' && props.open) emit('close');
}

watch(
  () => props.open,
  (isOpen) => {
    document.body.style.overflow = isOpen ? 'hidden' : '';
  },
);

onMounted(() => window.addEventListener('keydown', onKey));
onUnmounted(() => {
  window.removeEventListener('keydown', onKey);
  document.body.style.overflow = '';
});
</script>

<template>
  <Teleport to="body">
    <Transition name="fade">
      <div
        v-if="open"
        class="fixed inset-0 z-50 flex items-center justify-center bg-[#0B0C0F]/45 p-4 backdrop-blur-[2px]"
        @click.self="emit('close')"
      >
        <div
          class="flex max-h-[88vh] w-full flex-col overflow-hidden rounded-[12px] border border-[var(--mx-border)] bg-[var(--mx-surface)] shadow-[var(--mx-shadow-popover)]"
          :class="widthClass[size]"
        >
          <div class="flex min-h-[52px] items-center justify-between gap-4 border-b border-[var(--mx-border-subtle)] px-5 py-3">
            <div class="min-w-0">
              <h3 class="truncate text-[15px] font-semibold tracking-[-0.01em] text-[var(--mx-ink)]">{{ title }}</h3>
              <p v-if="subtitle" class="mt-0.5 truncate text-xs text-[var(--mx-ink-muted)]">{{ subtitle }}</p>
            </div>
            <button
              type="button"
              class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon"
              aria-label="关闭"
              @click="emit('close')"
            >
              <X class="h-4 w-4" />
            </button>
          </div>
          <div class="flex-1 overflow-y-auto p-5">
            <slot />
          </div>
          <div
            v-if="$slots.footer"
            class="flex min-h-[56px] items-center justify-end gap-2 border-t border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] px-5 py-3"
          >
            <slot name="footer" />
          </div>
        </div>
      </div>
    </Transition>
  </Teleport>
</template>

<script setup lang="ts">
import { onMounted, onUnmounted, watch } from 'vue';
import { X } from 'lucide-vue-next';

const props = withDefaults(
  defineProps<{
    open: boolean;
    title: string;
    subtitle?: string;
    width?: string;
  }>(),
  { width: 'max-w-[480px]' },
);
const emit = defineEmits<{ close: [] }>();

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
    <Transition name="drawer">
      <div
        v-if="open"
        class="fixed inset-0 z-50 flex justify-end bg-[#0B0C0F]/30 backdrop-blur-[1px]"
        @click.self="emit('close')"
      >
        <aside
          class="drawer-panel flex h-full w-full flex-col border-l border-[var(--mx-border)] bg-[var(--mx-surface)] shadow-[var(--mx-shadow-popover)]"
          :class="width"
        >
          <div class="flex min-h-[56px] items-center justify-between gap-3 border-b border-[var(--mx-border-subtle)] px-5 py-3">
            <div class="min-w-0 flex-1">
              <div class="flex items-center gap-2">
                <h3 class="truncate text-[15px] font-semibold tracking-[-0.01em] text-[var(--mx-ink)]">{{ title }}</h3>
                <slot name="badge" />
              </div>
              <p v-if="subtitle" class="mt-0.5 truncate font-mono text-xs text-[var(--mx-ink-muted)]">{{ subtitle }}</p>
            </div>
            <button
              type="button"
              class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon"
              aria-label="关闭抽屉"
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
            class="flex min-h-[52px] items-center justify-between gap-2 border-t border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] px-5 py-2.5"
          >
            <slot name="footer" />
          </div>
        </aside>
      </div>
    </Transition>
  </Teleport>
</template>

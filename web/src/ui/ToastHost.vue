<script setup lang="ts">
import { onMounted, onUnmounted, watch } from 'vue';
import { CheckCircle2, AlertCircle, Info, X } from 'lucide-vue-next';
import { confirmState, resolveConfirm, toastState } from './toast';

function dismiss(id: number) {
  const i = toastState.items.findIndex((x) => x.id === id);
  if (i >= 0) toastState.items.splice(i, 1);
}

function onKey(e: KeyboardEvent) {
  if (e.key === 'Escape' && confirmState.open) {
    resolveConfirm(false);
  }
}

watch(
  () => confirmState.open,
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
  <!-- 轻提示栈 -->
  <div class="pointer-events-none fixed right-4 bottom-4 z-[90] flex w-80 max-w-[calc(100vw-2rem)] flex-col gap-2">
    <div
      v-for="item in toastState.items"
      :key="item.id"
      class="pointer-events-auto flex items-start gap-2.5 rounded-[10px] border bg-[var(--mx-surface)] px-3.5 py-2.5 text-[13px] shadow-[var(--mx-shadow-popover)] transition"
      :class="
        item.tone === 'success'
          ? 'border-[#15803D]/25 dark:border-emerald-400/25'
          : item.tone === 'error'
            ? 'border-[#BE123C]/30 dark:border-rose-400/30'
            : 'border-[var(--mx-border)]'
      "
    >
      <CheckCircle2 v-if="item.tone === 'success'" class="mt-0.5 h-4 w-4 shrink-0 text-[#15803D] dark:text-[#34D399]" />
      <AlertCircle v-else-if="item.tone === 'error'" class="mt-0.5 h-4 w-4 shrink-0 text-[#BE123C] dark:text-[#FB7185]" />
      <Info v-else class="mt-0.5 h-4 w-4 shrink-0 text-[var(--mx-accent)]" />
      <span class="flex-1 leading-relaxed break-words text-[var(--mx-ink)]">{{ item.message }}</span>
      <button type="button" class="mt-0.5 text-[var(--mx-ink-muted)] hover:text-[var(--mx-ink)] cursor-pointer" @click="dismiss(item.id)">
        <X class="h-3.5 w-3.5" />
      </button>
    </div>
  </div>

  <!-- 全局确认弹窗（统一 420px 宽 + 固定底栏） -->
  <Transition name="fade">
    <div
      v-if="confirmState.open"
      class="fixed inset-0 z-[100] flex items-center justify-center bg-[#0B0C0F]/45 p-4 backdrop-blur-[2px]"
      @click.self="resolveConfirm(false)"
    >
      <div class="w-full max-w-[420px] overflow-hidden rounded-[12px] border border-[var(--mx-border)] bg-[var(--mx-surface)] shadow-[var(--mx-shadow-popover)]">
        <div class="p-5">
          <h3 class="text-[15px] font-semibold tracking-[-0.01em] text-[var(--mx-ink)]">{{ confirmState.title }}</h3>
          <p class="mt-2 whitespace-pre-line text-[13px] leading-relaxed text-[var(--mx-ink-secondary)]">{{ confirmState.message }}</p>
        </div>
        <div class="flex min-h-[54px] items-center justify-end gap-2 border-t border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] px-5 py-2.5">
          <button type="button" class="ui-btn ui-btn-secondary" @click="resolveConfirm(false)">取消</button>
          <button type="button" class="ui-btn" :class="confirmState.danger ? 'ui-btn-danger' : 'ui-btn-primary'" @click="resolveConfirm(true)">
            {{ confirmState.confirmText }}
          </button>
        </div>
      </div>
    </div>
  </Transition>
</template>

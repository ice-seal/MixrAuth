<script setup lang="ts">
import { CheckCircle2, AlertCircle, Info, X } from 'lucide-vue-next';
import { confirmState, resolveConfirm, toastState } from './toast';

function dismiss(id: number) {
  const i = toastState.items.findIndex((x) => x.id === id);
  if (i >= 0) toastState.items.splice(i, 1);
}
</script>

<template>
  <!-- 轻提示栈 -->
  <div class="pointer-events-none fixed right-4 bottom-4 z-[90] flex w-80 max-w-[calc(100vw-2rem)] flex-col gap-2">
    <div
      v-for="item in toastState.items"
      :key="item.id"
      class="pointer-events-auto flex items-start gap-2.5 rounded-xl border px-3.5 py-2.5 text-sm shadow-lg backdrop-blur-md transition"
      :class="
        item.tone === 'success'
          ? 'border-emerald-200 bg-white/95 text-zinc-900 dark:border-emerald-900/60 dark:bg-zinc-900/95 dark:text-zinc-100'
          : item.tone === 'error'
            ? 'border-rose-200 bg-white/95 text-zinc-900 dark:border-rose-900/60 dark:bg-zinc-900/95 dark:text-zinc-100'
            : 'border-zinc-200 bg-white/95 text-zinc-900 dark:border-zinc-800 dark:bg-zinc-900/95 dark:text-zinc-100'
      "
    >
      <CheckCircle2 v-if="item.tone === 'success'" class="mt-0.5 h-4 w-4 shrink-0 text-emerald-600 dark:text-emerald-400" />
      <AlertCircle v-else-if="item.tone === 'error'" class="mt-0.5 h-4 w-4 shrink-0 text-rose-600 dark:text-rose-400" />
      <Info v-else class="mt-0.5 h-4 w-4 shrink-0 text-zinc-500" />
      <span class="flex-1 leading-relaxed break-words">{{ item.message }}</span>
      <button class="text-zinc-400 hover:text-zinc-600 dark:hover:text-zinc-200 cursor-pointer" @click="dismiss(item.id)">
        <X class="h-3.5 w-3.5" />
      </button>
    </div>
  </div>

  <!-- 全局确认弹窗 -->
  <div
    v-if="confirmState.open"
    class="fixed inset-0 z-[100] flex items-center justify-center bg-zinc-950/50 p-4 backdrop-blur-xs"
    @click.self="resolveConfirm(false)"
  >
    <div class="w-full max-w-md rounded-2xl border border-zinc-200 bg-white p-5 shadow-2xl dark:border-zinc-800 dark:bg-zinc-900">
      <h3 class="text-base font-semibold text-zinc-900 dark:text-zinc-100">{{ confirmState.title }}</h3>
      <p class="mt-2 text-sm leading-relaxed text-zinc-600 dark:text-zinc-400 whitespace-pre-line">{{ confirmState.message }}</p>
      <div class="mt-5 flex justify-end gap-2">
        <button class="ui-btn ui-btn-secondary" @click="resolveConfirm(false)">取消</button>
        <button class="ui-btn" :class="confirmState.danger ? 'ui-btn-danger' : 'ui-btn-primary'" @click="resolveConfirm(true)">
          {{ confirmState.confirmText }}
        </button>
      </div>
    </div>
  </div>
</template>

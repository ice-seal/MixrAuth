<script setup lang="ts">
withDefaults(
  defineProps<{
    tone?: 'emerald' | 'amber' | 'rose' | 'zinc' | 'blue' | 'violet' | 'cobalt';
    dot?: boolean;
  }>(),
  { tone: 'zinc', dot: true },
);

const bgMap: Record<string, string> = {
  emerald: 'bg-[#ECFDF5] text-[#15803D] ring-[#15803D]/15 dark:bg-emerald-500/12 dark:text-[#34D399] dark:ring-emerald-400/20',
  amber: 'bg-[#FFFBEB] text-[#B45309] ring-[#B45309]/15 dark:bg-amber-500/12 dark:text-[#FBBF24] dark:ring-amber-400/20',
  rose: 'bg-[#FFF1F2] text-[#BE123C] ring-[#BE123C]/15 dark:bg-rose-500/12 dark:text-[#FB7185] dark:ring-rose-400/20',
  blue: 'bg-[#F0F9FF] text-[#0369A1] ring-[#0369A1]/15 dark:bg-sky-500/12 dark:text-[#38BDF8] dark:ring-sky-400/20',
  cobalt: 'bg-[#EEF3FC] text-[#2F5FD0] ring-[#2F5FD0]/18 dark:bg-[#4F7DF3]/15 dark:text-[#7BA2FF] dark:ring-[#4F7DF3]/25',
  violet: 'bg-[#EEF3FC] text-[#2F5FD0] ring-[#2F5FD0]/18 dark:bg-[#4F7DF3]/15 dark:text-[#7BA2FF] dark:ring-[#4F7DF3]/25',
  zinc: 'bg-[#F3F4F6] text-[#5C6470] ring-[#111318]/8 dark:bg-white/[0.06] dark:text-[#9CA3AF] dark:ring-white/10',
};

const dotMap: Record<string, string> = {
  emerald: 'bg-[#15803D] dark:bg-[#34D399]',
  amber: 'bg-[#B45309] dark:bg-[#FBBF24]',
  rose: 'bg-[#BE123C] dark:bg-[#FB7185]',
  blue: 'bg-[#0369A1] dark:bg-[#38BDF8]',
  cobalt: 'bg-[#2F5FD0] dark:bg-[#4F7DF3]',
  violet: 'bg-[#2F5FD0] dark:bg-[#4F7DF3]',
  zinc: 'bg-[#8B929E] dark:bg-[#6B7280]',
};
</script>

<template>
  <span
    class="inline-flex h-[22px] items-center gap-1.5 rounded-[6px] px-2 text-[11px] font-medium leading-none whitespace-nowrap ring-1 ring-inset"
    :class="bgMap[tone] ?? bgMap.zinc"
  >
    <span v-if="dot" class="h-1.5 w-1.5 shrink-0 rounded-full" :class="dotMap[tone] ?? dotMap.zinc" />
    <slot />
  </span>
</template>

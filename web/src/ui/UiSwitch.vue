<script setup lang="ts">
const props = withDefaults(
  defineProps<{
    modelValue: boolean;
    label?: string;
    description?: string;
    disabled?: boolean;
  }>(),
  { disabled: false },
);
const emit = defineEmits<{ 'update:modelValue': [value: boolean] }>();

function toggle() {
  if (props.disabled) return;
  emit('update:modelValue', !props.modelValue);
}
</script>

<template>
  <button
    type="button"
    role="switch"
    :aria-checked="modelValue"
    :disabled="disabled"
    class="group inline-flex items-center gap-2.5 text-left disabled:cursor-not-allowed disabled:opacity-50 cursor-pointer"
    @click="toggle"
  >
    <span
      class="relative inline-flex h-[20px] w-[34px] shrink-0 items-center rounded-full border transition-colors duration-150"
      :class="
        modelValue
          ? 'border-transparent bg-[var(--mx-accent)]'
          : 'border-[var(--mx-border)] bg-[var(--mx-rail)]'
      "
    >
      <span
        class="inline-block h-[14px] w-[14px] rounded-full bg-white shadow-xs transition-transform duration-150"
        :class="modelValue ? 'translate-x-[17px]' : 'translate-x-[2px]'"
      />
    </span>
    <span v-if="label || description" class="min-w-0">
      <span v-if="label" class="block text-[13px] font-medium leading-tight text-[var(--mx-ink)]">{{ label }}</span>
      <span v-if="description" class="mt-0.5 block text-[11px] leading-snug text-[var(--mx-ink-muted)]">{{ description }}</span>
    </span>
  </button>
</template>

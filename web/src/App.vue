<script setup lang="ts">
import { computed } from 'vue';
import {
  NConfigProvider,
  NGlobalStyle,
  NMessageProvider,
  NDialogProvider,
  NLoadingBarProvider,
  darkTheme,
  zhCN,
  dateZhCN,
} from 'naive-ui';
import { useAppStore } from '@/stores/app';
import { YINGQING_DARK, YINGQING_LIGHT } from '@/theme/yingqing';

const store = useAppStore();
const theme = computed(() => (store.dark ? darkTheme : null));
const themeOverrides = computed(() => (store.dark ? YINGQING_DARK : YINGQING_LIGHT));
</script>

<template>
  <NConfigProvider :theme="theme" :theme-overrides="themeOverrides" :locale="zhCN" :date-locale="dateZhCN">
    <NGlobalStyle />
    <NLoadingBarProvider>
      <NMessageProvider>
        <NDialogProvider>
          <RouterView />
        </NDialogProvider>
      </NMessageProvider>
    </NLoadingBarProvider>
  </NConfigProvider>
</template>

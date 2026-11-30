<script setup lang="ts">
import { onMounted, onUnmounted, ref, watch } from 'vue';
import * as echarts from 'echarts/core';
import { LineChart, BarChart, PieChart } from 'echarts/charts';
import { GridComponent, TooltipComponent, LegendComponent } from 'echarts/components';
import { CanvasRenderer } from 'echarts/renderers';
import type { EChartsCoreOption } from 'echarts/core';

echarts.use([LineChart, BarChart, PieChart, GridComponent, TooltipComponent, LegendComponent, CanvasRenderer]);

const props = withDefaults(
  defineProps<{
    option: EChartsCoreOption;
    height?: string;
  }>(),
  {
    height: '100%',
  },
);

const elRef = ref<HTMLDivElement | null>(null);
let chart: echarts.ECharts | null = null;
let ro: ResizeObserver | null = null;

function initOrUpdate() {
  if (!elRef.value) return;
  if (!chart) {
    chart = echarts.init(elRef.value, undefined, { renderer: 'canvas' });
  }
  chart.setOption(props.option, { notMerge: true });
}

watch(
  () => props.option,
  () => {
    initOrUpdate();
  },
  { deep: true },
);

onMounted(() => {
  initOrUpdate();
  if (elRef.value && typeof ResizeObserver !== 'undefined') {
    ro = new ResizeObserver(() => {
      chart?.resize();
    });
    ro.observe(elRef.value);
  }
});

onUnmounted(() => {
  ro?.disconnect();
  ro = null;
  chart?.dispose();
  chart = null;
});
</script>

<template>
  <div ref="elRef" :style="{ width: '100%', height: props.height, minHeight: '120px' }" />
</template>

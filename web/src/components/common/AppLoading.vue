<script setup lang="ts">
import { Shield } from 'lucide-vue-next'
</script>

<template>
  <naive-provider>
    <div id="loading-container">
      <div class="sf-boot-card">
        <div class="sf-boot-mark">
          <Shield :size="22" color="#ffffff" />
        </div>
        <div class="sf-boot-spinner" aria-label="正在加载" />
      </div>
    </div>
  </naive-provider>
</template>

<style scoped>
#loading-container {
  width: 100vw;
  height: 100vh;
  display: flex;
  align-items: center;
  justify-content: center;
  position: fixed;
  inset: 0;
  background-color: var(--yq-canvas, #f2f2f7);
  z-index: 1;
}

.sf-boot-card {
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 18px;
}

.sf-boot-mark {
  width: 48px;
  height: 48px;
  border-radius: 14px;
  display: flex;
  align-items: center;
  justify-content: center;
  background: linear-gradient(150deg, #0a84ff, #0062cc);
  box-shadow: 0 10px 26px rgba(0, 122, 255, 0.28);
}

.sf-boot-spinner {
  width: 22px;
  height: 22px;
  border-radius: 50%;
  border: 2.2px solid rgba(142, 142, 147, 0.26);
  border-top-color: var(--yq-primary, #007aff);
  animation: sf-spin 0.72s linear infinite;
}

@keyframes sf-spin {
  to {
    transform: rotate(360deg);
  }
}
</style>

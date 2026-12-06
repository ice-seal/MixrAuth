<script setup lang="ts">
import { Shield } from 'lucide-vue-next'
import { useAppStore, useAuthStore } from '@/store'

const router = useRouter()
const appStore = useAppStore()
const authStore = useAuthStore()

const hideLogoText = computed(() => {
  if (['sidebar', 'mixed-sidebar', 'horizontal'].includes(appStore.layoutMode))
    return false
  if (['two-column', 'mixed-two-column'].includes(appStore.layoutMode))
    return true
  return appStore.collapsed
})
</script>

<template>
  <div
    class="yq-brand"
    :class="{ 'is-collapsed': hideLogoText }"
    @click="router.push('/dashboard')"
  >
    <div class="yq-brand-mark">
      <n-icon :size="15" color="#ffffff">
        <Shield />
      </n-icon>
    </div>
    <template v-if="!hideLogoText">
      <span class="yq-brand-name">{{ appStore.brandName }}</span>
      <n-tag
        v-if="authStore.isAgent"
        size="tiny"
        type="primary"
        :bordered="false"
        class="yq-brand-badge"
      >
        代理端
      </n-tag>
      <n-tag
        v-else
        size="tiny"
        :bordered="false"
        class="yq-brand-badge mono"
      >
        v{{ authStore.userInfo?.version || '1.0.0' }}
      </n-tag>
    </template>
  </div>
</template>

<style scoped>
.yq-brand {
  height: 52px;
  padding: 0 14px;
  display: flex;
  align-items: center;
  gap: 9px;
  cursor: pointer;
  user-select: none;
  flex-shrink: 0;
}

.yq-brand.is-collapsed {
  justify-content: center;
  padding: 0;
}

.yq-brand-mark {
  width: 27px;
  height: 27px;
  border-radius: 8px;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  flex-shrink: 0;
  background: linear-gradient(145deg, var(--yq-primary-hover), var(--yq-primary));
  box-shadow: 0 2px 6px rgba(0, 122, 255, 0.28);
}

.yq-brand-name {
  font-size: 15px;
  font-weight: 600;
  color: var(--yq-ink);
  letter-spacing: -0.02em;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.yq-brand-badge {
  margin-left: auto;
  flex-shrink: 0;
  font-size: 11px;
}

@media (max-width: 768px) {
  .yq-brand {
    padding: 0 6px 0 12px;
    gap: 8px;
  }
  .yq-brand-badge {
    display: none;
  }
}
</style>

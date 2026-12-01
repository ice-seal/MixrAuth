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
      <n-icon :size="16" color="#ffffff">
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
  height: 56px;
  padding: 0 16px;
  display: flex;
  align-items: center;
  gap: 10px;
  cursor: pointer;
  user-select: none;
  flex-shrink: 0;
}

.yq-brand.is-collapsed {
  justify-content: center;
  padding: 0;
}

.yq-brand-mark {
  width: 28px;
  height: 28px;
  border-radius: 7px;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  flex-shrink: 0;
  background: linear-gradient(135deg, var(--yq-primary), var(--yq-primary-hover));
  box-shadow: 0 2px 6px rgba(43, 122, 140, 0.22);
}

.yq-brand-name {
  font-size: 15px;
  font-weight: 600;
  color: var(--yq-ink);
  letter-spacing: -0.015em;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.yq-brand-badge {
  margin-left: auto;
  flex-shrink: 0;
  font-size: 11px;
}
</style>

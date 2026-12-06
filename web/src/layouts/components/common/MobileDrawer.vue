<script setup lang="ts">
import { Moon, SlidersHorizontal, Sun } from 'lucide-vue-next'
import { useAppStore } from '@/store'
import UserCenter from '../header/UserCenter.vue'

const showDrawer = defineModel<boolean>('show', { default: false })
const appStore = useAppStore()

function openSettings() {
  showDrawer.value = false
  appStore.showSetting = true
}
</script>

<template>
  <n-drawer
    v-model:show="showDrawer"
    :width="292"
    style="max-width: 86vw;"
    placement="right"
    :mask-closable="true"
    :close-on-esc="true"
  >
    <n-drawer-content :native-scrollbar="false" :body-content-style="{ padding: '0' }">
      <template #header>
        <div class="flex items-center">
          <UserCenter />
        </div>
      </template>

      <slot />

      <template #footer>
        <div class="flex-between" style="width: 100%;">
          <n-button quaternary size="small" @click="appStore.toggleColorMode()">
            <template #icon>
              <n-icon :size="15">
                <Sun v-if="appStore.dark" />
                <Moon v-else />
              </n-icon>
            </template>
            {{ appStore.dark ? '浅色外观' : '深色外观' }}
          </n-button>
          <n-button quaternary size="small" @click="openSettings">
            <template #icon>
              <n-icon :size="15">
                <SlidersHorizontal />
              </n-icon>
            </template>
            界面外观
          </n-button>
        </div>
      </template>
    </n-drawer-content>
  </n-drawer>
</template>

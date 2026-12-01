<script setup lang="ts">
import { useAuthStore } from '@/store'
import IconLogout from '~icons/icon-park-outline/logout'
import IconUser from '~icons/icon-park-outline/user'

const { t } = useI18n()
const authStore = useAuthStore()
const router = useRouter()

const options = computed(() => [
  {
    label: t('app.userCenter'),
    key: 'userCenter',
    icon: () => h(IconUser),
  },
  {
    type: 'divider',
    key: 'd1',
  },
  {
    label: t('app.loginOut'),
    key: 'loginOut',
    icon: () => h(IconLogout),
  },
])

function handleSelect(key: string | number) {
  if (key === 'userCenter') {
    router.push('/user-center')
  }
  else if (key === 'loginOut') {
    window.$dialog?.info({
      title: t('app.loginOutTitle'),
      content: t('app.loginOutContent'),
      positiveText: t('common.confirm'),
      negativeText: t('common.cancel'),
      onPositiveClick: () => {
        authStore.logout()
      },
    })
  }
}

const initial = computed(() =>
  (authStore.userInfo?.nickname || authStore.userInfo?.username || 'U').slice(0, 1).toUpperCase(),
)
</script>

<template>
  <n-dropdown trigger="click" :options="options" @select="handleSelect">
    <div class="flex-y-center gap-2 cursor-pointer px-2 py-1 rounded-6px hover:bg-[var(--yq-surface-soft)] transition-colors">
      <n-avatar
        round
        :size="28"
        style="background-color: var(--yq-primary); color: #fff; font-size: 12px; font-weight: 600;"
      >
        {{ initial }}
      </n-avatar>
      <div class="flex flex-col leading-tight">
        <span class="text-13px font-500">{{ authStore.userInfo?.nickname || authStore.userInfo?.username }}</span>
        <span class="text-11px muted">{{ authStore.roleLabel }}</span>
      </div>
    </div>
  </n-dropdown>
</template>

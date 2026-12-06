<script setup lang="ts">
import { LogOut, User } from 'lucide-vue-next'
import { NIcon } from 'naive-ui'
import { useAuthStore } from '@/store'

const { t } = useI18n()
const authStore = useAuthStore()
const router = useRouter()

const options = computed(() => [
  {
    type: 'render',
    key: 'role-header',
    render: () =>
      h('div', { style: 'padding: 6px 12px 8px; border-bottom: 1px solid var(--yq-divider); min-width: 152px;' }, [
        h('div', { style: 'font-size: 13px; font-weight: 600; color: var(--yq-ink);' }, authStore.userInfo?.nickname || authStore.userInfo?.username || ''),
        h('div', { style: 'font-size: 11.5px; color: var(--yq-ink-3); margin-top: 2px;' }, authStore.roleLabel),
      ]),
  },
  {
    label: t('app.userCenter'),
    key: 'userCenter',
    icon: () => h(NIcon, { size: 15 }, { default: () => h(User) }),
  },
  {
    type: 'divider',
    key: 'd1',
  },
  {
    label: t('app.loginOut'),
    key: 'loginOut',
    icon: () => h(NIcon, { size: 15 }, { default: () => h(LogOut) }),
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
    <button type="button" class="yq-user-trigger">
      <n-avatar
        round
        :size="26"
        style="background: linear-gradient(135deg, #5856D6, var(--yq-primary)); color: #fff; font-size: 12px; font-weight: 600; flex-shrink: 0;"
      >
        {{ initial }}
      </n-avatar>
      <span class="yq-user-name">{{ authStore.userInfo?.nickname || authStore.userInfo?.username }}</span>
    </button>
  </n-dropdown>
</template>

<style scoped>
.yq-user-trigger {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  padding: 3px 9px 3px 4px;
  border: 1px solid transparent;
  border-radius: 999px;
  background: transparent;
  color: var(--yq-ink);
  cursor: pointer;
  transition: background-color 140ms ease, border-color 140ms ease;
}

.yq-user-trigger:hover {
  background-color: var(--yq-surface-soft);
  border-color: var(--yq-divider);
}

.yq-user-name {
  font-size: 13px;
  font-weight: 500;
  color: var(--yq-ink);
  max-width: 112px;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}
</style>

<script setup lang="ts">
import { ProLayout, useLayoutMenu } from 'pro-naive-ui'
import { fmtYuan } from '@/lib/format'
import { useAppStore, useAuthStore, useRouteStore } from '@/store'
import {
  BackTop,
  Breadcrumb,
  CollapaseButton,
  FullScreen,
  Logo,
  MobileDrawer,
  Search,
  Setting,
  SettingDrawer,
  TabBar,
  UserCenter,
} from './components'
import Content from './Content.vue'

const route = useRoute()
const router = useRouter()
const appStore = useAppStore()
const authStore = useAuthStore()
const routeStore = useRouteStore()

const { layoutMode } = storeToRefs(appStore)

const { layout, activeKey } = useLayoutMenu({
  mode: layoutMode,
  accordion: true,
  menus: computed(() => routeStore.menus as any),
})

watch(
  () => [route.path, routeStore.activeMenu],
  () => {
    activeKey.value = routeStore.activeMenu || route.path
  },
  { immediate: true },
)

const showMobileDrawer = ref(false)
watch(() => route.fullPath, () => {
  showMobileDrawer.value = false
})
const sidebarWidth = ref(220)
const sidebarCollapsedWidth = ref(64)

const hasHorizontalMenu = computed(() =>
  ['horizontal', 'mixed-two-column', 'mixed-sidebar'].includes(layoutMode.value),
)
const hideCollapseButton = computed(() => layoutMode.value === 'horizontal' || appStore.isMobile)

const showAppSelector = computed(() => {
  if (!authStore.isAdmin || appStore.apps.length === 0)
    return false
  return ['/dashboard', '/cards', '/card-types', '/cloud', '/security', '/sessions'].includes(route.path)
})

const appOptions = computed(() =>
  appStore.apps.map(a => ({
    label: a.name ? `${a.name} (${a.app_id})` : a.app_id,
    value: a.app_id,
  })),
)
</script>

<template>
  <ProLayout
    v-model:collapsed="appStore.collapsed"
    :mode="layoutMode"
    :is-mobile="appStore.isMobile"
    :show-logo="appStore.showLogo && !appStore.isMobile"
    :show-footer="appStore.showFooter"
    :show-tabbar="appStore.showTabs"
    nav-fixed
    show-nav
    show-sidebar
    :nav-height="56"
    :tabbar-height="42"
    :footer-height="36"
    :sidebar-width="sidebarWidth"
    :sidebar-collapsed-width="sidebarCollapsedWidth"
  >
    <template #logo>
      <Logo />
    </template>

    <template #nav-left>
      <template v-if="appStore.isMobile">
        <Logo />
      </template>
      <template v-else>
        <div v-if="!hasHorizontalMenu || !hideCollapseButton" class="h-full flex-y-center gap-1 p-x-sm">
          <CollapaseButton v-if="!hideCollapseButton" />
          <Breadcrumb v-if="!hasHorizontalMenu" />
        </div>
      </template>
    </template>

    <template #nav-center>
      <div class="h-full flex-y-center gap-1">
        <n-menu v-if="hasHorizontalMenu" v-bind="layout.horizontalMenuProps" />
      </div>
    </template>

    <template #nav-right>
      <div class="h-full flex-y-center gap-2 p-x-4">
        <template v-if="appStore.isMobile">
          <n-button quaternary @click="showMobileDrawer = true">
            <template #icon>
              <n-icon size="18">
                <icon-park-outline-hamburger-button />
              </n-icon>
            </template>
          </n-button>
        </template>

        <template v-else>
          <!-- 管理员应用上下文切换 -->
          <n-select
            v-if="showAppSelector"
            :value="appStore.currentAppId"
            :options="appOptions"
            size="small"
            style="width: 176px;"
            @update:value="(v: string) => appStore.setCurrentAppId(v)"
          />

          <!-- 代理实时余额快捷入口 -->
          <n-tag
            v-if="authStore.isAgent && authStore.userInfo?.agent_profile"
            size="small"
            type="primary"
            :bordered="false"
            class="cursor-pointer mono"
            @click="router.push('/balance-logs')"
          >
            余额 {{ fmtYuan(authStore.userInfo.agent_profile.balance) }}
          </n-tag>

          <Search />
          <FullScreen />
          <DarkModeSwitch />
          <Setting />
          <UserCenter />
        </template>
      </div>
    </template>

    <template #sidebar>
      <n-menu v-bind="layout.verticalMenuProps" :collapsed-width="sidebarCollapsedWidth" />
    </template>

    <template #sidebar-extra>
      <n-scrollbar class="flex-[1_0_0]">
        <n-menu v-bind="layout.verticalExtraMenuProps" :collapsed-width="sidebarCollapsedWidth" />
      </n-scrollbar>
    </template>

    <template #tabbar>
      <TabBar />
    </template>

    <template #footer>
      <div class="flex-center h-full text-12px muted">
        {{ appStore.footerText }}
      </div>
    </template>

    <Content />
    <BackTop />
    <SettingDrawer />

    <MobileDrawer v-model:show="showMobileDrawer">
      <div v-if="showAppSelector || (authStore.isAgent && authStore.userInfo?.agent_profile)" class="p-3 b-b b-[--divider-color] flex-col gap-2">
        <n-select
          v-if="showAppSelector"
          :value="appStore.currentAppId"
          :options="appOptions"
          size="small"
          @update:value="(v: string) => appStore.setCurrentAppId(v)"
        />
        <n-tag
          v-if="authStore.isAgent && authStore.userInfo?.agent_profile"
          size="small"
          type="primary"
          :bordered="false"
          class="cursor-pointer mono"
          @click="showMobileDrawer = false; router.push('/balance-logs')"
        >
          余额 {{ fmtYuan(authStore.userInfo.agent_profile.balance) }}
        </n-tag>
      </div>
      <n-menu v-bind="layout.verticalMenuProps" />
    </MobileDrawer>
  </ProLayout>
</template>

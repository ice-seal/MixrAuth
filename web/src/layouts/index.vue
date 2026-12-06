<script setup lang="ts">
import type { MenuOption, SelectOption } from 'naive-ui'
import type { AppItem } from '@/store/app'
import {
  Check,
  Copy,
  Menu as MenuIcon,
  Moon,
  PanelLeftClose,
  PanelLeftOpen,
  RefreshCw,
  SlidersHorizontal,
  Sun,
} from 'lucide-vue-next'
import { ProLayout, useLayoutMenu } from 'pro-naive-ui'
import { copyText, fmtYuan } from '@/lib/format'
import { useAppStore, useAuthStore, useRouteStore } from '@/store'
import {
  BackTop,
  Breadcrumb,
  Logo,
  MobileDrawer,
  SettingDrawer,
  TabBar,
  UserCenter,
} from './components'
import AgentNoticeBell from './components/header/AgentNoticeBell.vue'
import MobileTabBar from './components/common/MobileTabBar.vue'
import Content from './Content.vue'

const route = useRoute()
const router = useRouter()
const appStore = useAppStore()
const authStore = useAuthStore()
const routeStore = useRouteStore()

const { layoutMode } = storeToRefs(appStore)

const hasHorizontalMenu = computed(() =>
  ['horizontal', 'mixed-two-column', 'mixed-sidebar'].includes(layoutMode.value),
)

const effectiveMenus = computed<MenuOption[]>(() => {
  const raw = routeStore.menus as MenuOption[]
  if (hasHorizontalMenu.value || appStore.collapsed) {
    return raw.flatMap((item: any) => (item?.type === 'group' && Array.isArray(item.children) ? item.children : [item]))
  }
  return raw
})

const { layout, activeKey } = useLayoutMenu({
  mode: layoutMode,
  accordion: true,
  menus: effectiveMenus as any,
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

const sidebarWidth = ref(236)
const sidebarCollapsedWidth = ref(64)

const layoutBuiltinTheme = computed(() =>
  appStore.dark
    ? {
        color: 'rgba(28, 28, 30, 0.86)',
        borderColor: 'rgba(255, 255, 255, 0.09)',
        layoutColor: '#121214',
        textColor: '#F5F5F7',
      }
    : {
        color: 'rgba(246, 246, 249, 0.86)',
        borderColor: 'rgba(60, 60, 67, 0.12)',
        layoutColor: '#F2F2F7',
        textColor: '#1D1D1F',
      },
)

const hasAdminApps = computed(() => authStore.isAdmin && appStore.apps.length > 0)

const showAppSelector = computed(() => {
  if (!hasAdminApps.value)
    return false
  return ['/dashboard', '/cards', '/card-types', '/cloud', '/security', '/sessions'].includes(route.path)
})

const showSidebarScopeCard = computed(() =>
  hasAdminApps.value && !appStore.collapsed && !hasHorizontalMenu.value,
)

function appDotColor(a?: AppItem | null): string {
  if (!a)
    return '#8E8E93'
  if (a.frozen_at)
    return '#007AFF'
  if (a.status === 'maintenance')
    return '#FF9500'
  if (a.status === 'disabled')
    return '#FF3B30'
  return '#28CD41'
}

const appOptions = computed<SelectOption[]>(() =>
  appStore.apps.map(a => ({
    label: a.name ? `${a.name} (${a.app_id})` : a.app_id,
    value: a.app_id,
    raw: a,
  })),
)

function renderAppOptionLabel(option: SelectOption) {
  const a = option.raw as AppItem | undefined
  if (!a)
    return String(option.label ?? '')
  return h(
    'div',
    { style: 'display:flex;align-items:center;gap:8px;min-width:0;' },
    [
      h('span', {
        style: `width:7px;height:7px;border-radius:50%;flex-shrink:0;background:${appDotColor(a)};`,
      }),
      h(
        'span',
        { style: 'flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;font-size:13px;font-weight:500;' },
        a.name || a.app_id,
      ),
      h(
        'span',
        { class: 'mono', style: 'font-size:11px;opacity:0.55;flex-shrink:0;' },
        a.app_id,
      ),
    ],
  )
}

const copiedPub = ref(false)
async function copyActivePubKey() {
  if (!appStore.activeApp?.sign_pub)
    return
  await copyText(appStore.activeApp.sign_pub, '已复制当前应用 ECDSA P-256 公钥')
  copiedPub.value = true
  setTimeout(() => {
    copiedPub.value = false
  }, 1500)
}
</script>

<template>
  <ProLayout
    v-model:collapsed="appStore.collapsed"
    :mode="layoutMode"
    :is-mobile="appStore.isMobile"
    :show-logo="appStore.showLogo && !appStore.isMobile"
    :show-footer="appStore.showFooter"
    :show-tabbar="appStore.showTabs"
    :builtin-theme-overrides="layoutBuiltinTheme"
    nav-fixed
    show-nav
    show-sidebar
    :nav-height="52"
    :tabbar-height="40"
    :footer-height="36"
    :sidebar-width="sidebarWidth"
    :sidebar-collapsed-width="sidebarCollapsedWidth"
  >
    <template #logo>
      <Logo />
    </template>

    <template #nav-left>
      <template v-if="appStore.isMobile">
        <div class="sf-mobile-nav-left">
          <Logo />
          <button
            v-if="hasAdminApps && appStore.activeApp"
            type="button"
            class="sf-mobile-app-pill"
            @click="showMobileDrawer = true"
          >
            <span class="sf-mobile-app-dot" :style="{ backgroundColor: appDotColor(appStore.activeApp) }" />
            <span class="truncate">{{ appStore.activeApp.name || appStore.activeApp.app_id }}</span>
          </button>
        </div>
      </template>
      <template v-else>
        <div class="yq-nav-left">
          <Breadcrumb v-if="!hasHorizontalMenu" />
          <template v-if="showAppSelector && !showSidebarScopeCard">
            <span class="yq-header-divider" />
            <n-select
              :value="appStore.currentAppId"
              :options="appOptions"
              :render-label="renderAppOptionLabel"
              size="small"
              class="yq-app-select"
              @update:value="(v: string) => appStore.setCurrentAppId(v)"
            />
            <n-tooltip v-if="appStore.activeApp?.sign_pub" trigger="hover">
              <template #trigger>
                <n-button quaternary circle size="small" @click="copyActivePubKey">
                  <template #icon>
                    <n-icon :size="15">
                      <Check v-if="copiedPub" />
                      <Copy v-else />
                    </n-icon>
                  </template>
                </n-button>
              </template>
              复制当前应用 ECDSA P-256 公钥
            </n-tooltip>
          </template>
          <n-tag
            v-if="showAppSelector && appStore.activeApp?.heartbeat_interval"
            size="small"
            type="success"
            :bordered="false"
            class="mono yq-hb-tag"
          >
            心跳 {{ appStore.activeApp.heartbeat_interval }}s
          </n-tag>
        </div>
      </template>
    </template>

    <template #nav-center>
      <div class="h-full flex-y-center gap-1">
        <n-menu v-if="hasHorizontalMenu" v-bind="layout.horizontalMenuProps" />
      </div>
    </template>

    <template #nav-right>
      <div class="yq-nav-right">
        <template v-if="appStore.isMobile">
          <AgentNoticeBell v-if="authStore.isAgent" />
          <n-button quaternary circle size="small" aria-label="切换深浅色" @click="appStore.toggleColorMode()">
            <template #icon>
              <n-icon :size="16">
                <Sun v-if="appStore.dark" />
                <Moon v-else />
              </n-icon>
            </template>
          </n-button>
          <n-button quaternary circle size="small" aria-label="更多菜单" @click="showMobileDrawer = true">
            <template #icon>
              <n-icon :size="18">
                <MenuIcon />
              </n-icon>
            </template>
          </n-button>
        </template>

        <template v-else>
          <!-- 代理实时余额快捷胶囊 -->
          <n-tag
            v-if="authStore.isAgent && authStore.userInfo?.agent_profile"
            size="small"
            type="primary"
            :bordered="false"
            class="cursor-pointer mono yq-balance-pill"
            @click="router.push('/balance-logs')"
          >
            可用余额 {{ fmtYuan(authStore.userInfo.agent_profile.balance) }}
          </n-tag>

          <AgentNoticeBell v-if="authStore.isAgent" />

          <n-tooltip trigger="hover">
            <template #trigger>
              <n-button quaternary circle size="small" @click="appStore.reloadPage(160)">
                <template #icon>
                  <n-icon :size="15">
                    <RefreshCw />
                  </n-icon>
                </template>
              </n-button>
            </template>
            刷新当前视图
          </n-tooltip>

          <n-tooltip trigger="hover">
            <template #trigger>
              <n-button quaternary circle size="small" @click="appStore.toggleColorMode()">
                <template #icon>
                  <n-icon :size="15">
                    <Sun v-if="appStore.dark" />
                    <Moon v-else />
                  </n-icon>
                </template>
              </n-button>
            </template>
            {{ appStore.dark ? '切换为浅色外观' : '切换为深色外观' }}
          </n-tooltip>

          <n-tooltip trigger="hover">
            <template #trigger>
              <n-button quaternary circle size="small" @click="appStore.showSetting = true">
                <template #icon>
                  <n-icon :size="15">
                    <SlidersHorizontal />
                  </n-icon>
                </template>
              </n-button>
            </template>
            界面外观与布局
          </n-tooltip>

          <UserCenter />
        </template>
      </div>
    </template>

    <template #sidebar>
      <div class="yq-sidebar-body">
        <!-- SwiftUI 侧栏顶部应用作用域切换胶囊 -->
        <div v-if="showSidebarScopeCard" class="sf-scope-wrap">
          <div class="sf-scope-card">
            <div class="sf-scope-head">
              <span class="sf-scope-label">当前应用作用域</span>
              <button
                v-if="appStore.activeApp?.sign_pub"
                type="button"
                class="sf-scope-copy"
                @click="copyActivePubKey"
              >
                {{ copiedPub ? '已复制' : '复制公钥' }}
              </button>
            </div>
            <n-select
              :value="appStore.currentAppId"
              :options="appOptions"
              :render-label="renderAppOptionLabel"
              size="small"
              class="sf-scope-select"
              @update:value="(v: string) => appStore.setCurrentAppId(v)"
            />
          </div>
        </div>

        <n-scrollbar class="yq-sidebar-scroll">
          <div class="yq-sidebar-menu-wrap">
            <n-menu
              v-bind="layout.verticalMenuProps"
              :indent="16"
              :root-indent="12"
              :collapsed="appStore.collapsed"
              :collapsed-width="sidebarCollapsedWidth"
              :collapsed-icon-size="18"
            />
          </div>
        </n-scrollbar>

        <div class="yq-sidebar-foot" :class="{ 'is-collapsed': appStore.collapsed }">
          <template v-if="!appStore.collapsed">
            <div v-if="authStore.isAgent && authStore.userInfo?.agent_profile" class="yq-sidebar-status mono muted">
              L{{ authStore.userInfo.agent_profile.level }} · {{ fmtYuan(authStore.userInfo.agent_profile.balance) }}
            </div>
            <div v-else class="yq-sidebar-status">
              <span class="yq-status-dot" />
              <span class="muted">服务运行正常</span>
            </div>
          </template>
          <n-tooltip placement="right" trigger="hover">
            <template #trigger>
              <n-button quaternary circle size="tiny" @click="appStore.toggleCollapse()">
                <template #icon>
                  <n-icon :size="15">
                    <PanelLeftOpen v-if="appStore.collapsed" />
                    <PanelLeftClose v-else />
                  </n-icon>
                </template>
              </n-button>
            </template>
            {{ appStore.collapsed ? '展开侧栏' : '收起侧栏' }}
          </n-tooltip>
        </div>
      </div>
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
    <MobileTabBar v-if="appStore.isMobile" @open-more="showMobileDrawer = true" />

    <MobileDrawer v-model:show="showMobileDrawer">
      <div v-if="hasAdminApps || (authStore.isAgent && authStore.userInfo?.agent_profile)" class="sf-mobile-drawer-top">
        <div v-if="hasAdminApps" class="sf-scope-card">
          <div class="sf-scope-head">
            <span class="sf-scope-label">当前应用作用域</span>
            <button
              v-if="appStore.activeApp?.sign_pub"
              type="button"
              class="sf-scope-copy"
              @click="copyActivePubKey"
            >
              {{ copiedPub ? '已复制' : '复制公钥' }}
            </button>
          </div>
          <n-select
            :value="appStore.currentAppId"
            :options="appOptions"
            :render-label="renderAppOptionLabel"
            size="small"
            class="sf-scope-select"
            @update:value="(v: string) => appStore.setCurrentAppId(v)"
          />
        </div>
        <n-tag
          v-if="authStore.isAgent && authStore.userInfo?.agent_profile"
          size="small"
          type="primary"
          :bordered="false"
          class="cursor-pointer mono"
          @click="showMobileDrawer = false; router.push('/balance-logs')"
        >
          可用余额 {{ fmtYuan(authStore.userInfo.agent_profile.balance) }}
        </n-tag>
      </div>
      <div class="yq-sidebar-menu-wrap" style="padding: 6px 8px 14px;">
        <n-menu v-bind="layout.verticalMenuProps" :indent="16" :root-indent="12" />
      </div>
    </MobileDrawer>
  </ProLayout>
</template>

<style scoped>
.yq-nav-left {
  height: 100%;
  display: flex;
  align-items: center;
  gap: 10px;
  padding-left: 20px;
  min-width: 0;
}

.yq-hb-tag {
  flex-shrink: 0;
}

.yq-nav-right {
  height: 100%;
  display: flex;
  align-items: center;
  gap: 6px;
  padding-right: 18px;
  flex-shrink: 0;
}

.yq-header-divider {
  width: 0.5px;
  height: 16px;
  background-color: var(--yq-border);
  flex-shrink: 0;
}

.yq-app-select {
  width: 216px;
}

.yq-balance-pill {
  padding: 0 10px;
  font-weight: 500;
}

.yq-sidebar-body {
  height: 100%;
  display: flex;
  flex-direction: column;
  min-height: 0;
}

.sf-scope-wrap {
  padding: 6px 12px 8px;
  flex-shrink: 0;
}

.sf-scope-card {
  padding: 9px 10px 10px;
  border-radius: 12px;
  background-color: var(--yq-fill);
}

.sf-scope-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 6px;
  padding: 0 2px 6px;
}

.sf-scope-label {
  font-size: 11.5px;
  font-weight: 600;
  color: var(--yq-ink-2);
}

.sf-scope-copy {
  border: none;
  background: transparent;
  padding: 0;
  font-size: 11.5px;
  font-weight: 600;
  color: var(--yq-primary);
  cursor: pointer;
}

.sf-scope-copy:hover {
  text-decoration: underline;
}

.sf-scope-select :deep(.n-base-selection) {
  background-color: var(--yq-surface) !important;
  box-shadow: var(--yq-card-shadow);
  border-radius: 8px !important;
}

.yq-sidebar-scroll {
  flex: 1;
  min-height: 0;
}

.yq-sidebar-menu-wrap {
  padding: 2px 6px 12px;
}

.yq-sidebar-menu-wrap :deep(.n-menu-item-group-title) {
  font-size: 11.5px;
  font-weight: 600;
  letter-spacing: 0.02em;
  height: 28px;
  padding-left: 12px !important;
  margin-top: 6px;
  color: var(--yq-ink-3);
}

.yq-sidebar-menu-wrap :deep(.n-menu-item-content) {
  margin-bottom: 2px;
}

.yq-sidebar-foot {
  height: 44px;
  padding: 0 14px;
  border-top: 0.5px solid var(--yq-divider);
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  flex-shrink: 0;
}

.yq-sidebar-foot.is-collapsed {
  justify-content: center;
  padding: 0;
}

.yq-sidebar-status {
  display: inline-flex;
  align-items: center;
  gap: 7px;
  font-size: 12px;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}

.yq-status-dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background-color: var(--yq-success-dot);
  flex-shrink: 0;
}

.sf-mobile-nav-left {
  display: flex;
  align-items: center;
  gap: 4px;
  min-width: 0;
  max-width: calc(100vw - 116px);
}

.sf-mobile-app-pill {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  max-width: 132px;
  padding: 4px 10px;
  border: none;
  border-radius: 999px;
  background-color: var(--yq-fill);
  color: var(--yq-ink);
  font-size: 12px;
  font-weight: 500;
  cursor: pointer;
}

.sf-mobile-app-dot {
  width: 6px;
  height: 6px;
  border-radius: 50%;
  flex-shrink: 0;
}

.sf-mobile-drawer-top {
  padding: 12px;
  border-bottom: 0.5px solid var(--yq-divider);
  display: flex;
  flex-direction: column;
  gap: 8px;
}
</style>

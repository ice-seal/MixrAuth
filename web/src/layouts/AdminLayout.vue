<script setup lang="ts">
import { computed, h, onMounted, onUnmounted, ref, type Component } from 'vue';
import { useRoute, useRouter } from 'vue-router';
import {
  NLayout,
  NLayoutSider,
  NLayoutHeader,
  NLayoutContent,
  NMenu,
  NBreadcrumb,
  NBreadcrumbItem,
  NSelect,
  NButton,
  NIcon,
  NTag,
  NAvatar,
  NDropdown,
  NTooltip,
  NDrawer,
  NDrawerContent,
  NScrollbar,
  type MenuOption,
  type SelectOption,
} from 'naive-ui';
import {
  LayoutDashboard,
  KeyRound,
  Tags,
  Radio,
  Cloud,
  ShieldCheck,
  Boxes,
  Users,
  UserCog,
  Settings,
  Sun,
  Moon,
  LogOut,
  Menu as MenuIcon,
  Shield,
  RefreshCw,
  PanelLeftClose,
  PanelLeftOpen,
  ExternalLink,
  Copy,
  Check,
} from 'lucide-vue-next';
import { useAppStore, type AppItem } from '@/stores/app';
import { copyText } from '@/lib/format';

const route = useRoute();
const router = useRouter();
const store = useAppStore();

const isMobile = ref(false);
const mobileDrawer = ref(false);
const copiedPub = ref(false);

function updateViewport() {
  isMobile.value = window.innerWidth < 1024;
}

onMounted(() => {
  updateViewport();
  window.addEventListener('resize', updateViewport);
});
onUnmounted(() => {
  window.removeEventListener('resize', updateViewport);
});

function renderIcon(icon: Component) {
  return () => h(NIcon, { size: 17 }, { default: () => h(icon) });
}

const appRoutes = ['/dashboard', '/cards', '/card-types', '/sessions', '/cloud', '/security'];
const platformRoutes = ['/apps', '/agents', '/admins', '/settings'];

const routeTitles: Record<string, string> = {
  '/dashboard': '概览',
  '/cards': '卡密管理',
  '/card-types': '卡种规则',
  '/sessions': '在线会话',
  '/cloud': '云端配置',
  '/security': '安全风控',
  '/apps': '应用管理',
  '/agents': '代理分销',
  '/admins': '管理员',
  '/settings': '系统设置',
};

const isPlatformRoute = computed(() => platformRoutes.includes(route.path));
const currentTitle = computed(() => routeTitles[route.path] ?? '控制台');

const menuOptions = computed<MenuOption[]>(() => [
  {
    type: 'group',
    label: '应用工作区',
    key: 'grp-app',
    children: [
      { label: '概览', key: '/dashboard', icon: renderIcon(LayoutDashboard) },
      { label: '卡密管理', key: '/cards', icon: renderIcon(KeyRound) },
      { label: '卡种规则', key: '/card-types', icon: renderIcon(Tags) },
      { label: '在线会话', key: '/sessions', icon: renderIcon(Radio) },
      { label: '云端配置', key: '/cloud', icon: renderIcon(Cloud) },
      { label: '安全风控', key: '/security', icon: renderIcon(ShieldCheck) },
    ],
  },
  {
    type: 'group',
    label: '平台管理',
    key: 'grp-platform',
    children: [
      { label: '应用管理', key: '/apps', icon: renderIcon(Boxes) },
      { label: '代理分销', key: '/agents', icon: renderIcon(Users) },
      ...(store.isSuper ? [{ label: '管理员', key: '/admins', icon: renderIcon(UserCog) }] : []),
      { label: '系统设置', key: '/settings', icon: renderIcon(Settings) },
    ],
  },
]);

function handleMenuSelect(key: string) {
  if (key !== route.path) router.push(key);
  mobileDrawer.value = false;
}

function appDotColor(a?: AppItem | null): string {
  if (!a) return '#8795A1';
  if (a.frozen_at) return '#3B82F6';
  if (a.status === 'maintenance') return '#D97706';
  if (a.status === 'disabled') return '#D03050';
  return '#18A058';
}

const appSelectOptions = computed<SelectOption[]>(() =>
  store.apps.map((a) => ({
    label: `${a.name} (${a.app_id})`,
    value: a.app_id,
    raw: a,
  })),
);

function renderAppOptionLabel(option: SelectOption) {
  const a = option.raw as AppItem | undefined;
  if (!a) return String(option.label ?? '');
  return h(
    'div',
    { style: 'display:flex;align-items:center;gap:8px;min-width:0;' },
    [
      h('span', {
        style: `width:7px;height:7px;border-radius:50%;flex-shrink:0;background:${appDotColor(a)};`,
      }),
      h(
        'span',
        { style: 'flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;font-size:13px;' },
        a.name,
      ),
      h(
        'span',
        {
          class: 'mono',
          style: 'font-size:11px;opacity:0.6;flex-shrink:0;',
        },
        a.app_id,
      ),
    ],
  );
}

async function copyActivePubKey() {
  if (!store.activeApp?.sign_pub) return;
  await copyText(store.activeApp.sign_pub, '已复制当前应用 ECDSA P-256 公钥');
  copiedPub.value = true;
  setTimeout(() => (copiedPub.value = false), 1500);
}

const roleLabel = computed(() => {
  const r = store.admin?.role;
  if (r === 'super_admin') return '超级管理员';
  if (r === 'admin') return '管理员';
  return '只读观察者';
});

const userMenuOptions = computed(() => [
  { label: `${store.admin?.username || 'admin'}（${roleLabel.value}）`, key: 'role', disabled: true },
  { type: 'divider', key: 'd1' },
  { label: '前往代理商入口', key: 'agent', icon: renderIcon(ExternalLink) },
  { label: '退出登录', key: 'logout', icon: renderIcon(LogOut) },
]);

function handleUserMenu(key: string) {
  if (key === 'agent') {
    router.push('/agent/login');
  } else if (key === 'logout') {
    store.logoutAdmin();
    router.push('/login');
  }
}

const isAppRoute = computed(() => appRoutes.includes(route.path));
</script>

<template>
  <NLayout has-sider position="absolute" class="shell-root">
    <!-- 桌面端可折叠洁净侧边栏（220px ↔ 64px） -->
    <NLayoutSider
      v-if="!isMobile"
      bordered
      collapse-mode="width"
      :collapsed-width="64"
      :width="220"
      :collapsed="store.siderCollapsed"
      :native-scrollbar="false"
      class="shell-sider"
      content-style="display:flex;flex-direction:column;height:100%;"
    >
      <RouterLink to="/dashboard" class="sider-brand" :class="{ collapsed: store.siderCollapsed }">
        <div class="brand-mark">
          <Shield :size="16" />
        </div>
        <template v-if="!store.siderCollapsed">
          <span class="brand-title truncate">{{ store.brandName }}</span>
          <NTag size="small" :bordered="false" style="margin-left: auto; font-size: 11px; height: 20px; padding: 0 6px;">
            v1.0
          </NTag>
        </template>
      </RouterLink>

      <div class="sider-menu-wrap">
        <NScrollbar>
          <NMenu
            :value="route.path"
            :options="menuOptions"
            :collapsed="store.siderCollapsed"
            :collapsed-width="64"
            :collapsed-icon-size="18"
            :indent="18"
            :root-indent="16"
            @update:value="handleMenuSelect"
          />
        </NScrollbar>
      </div>

      <div class="sider-footer" :class="{ collapsed: store.siderCollapsed }">
        <div v-if="!store.siderCollapsed" class="sider-status">
          <span class="status-dot" />
          <span>服务运行正常</span>
        </div>
        <NTooltip placement="right">
          <template #trigger>
            <NButton
              quaternary
              size="small"
              :aria-label="store.siderCollapsed ? '展开侧边栏' : '收起侧边栏'"
              @click="store.setSiderCollapsed(!store.siderCollapsed)"
            >
              <template #icon>
                <NIcon :size="16">
                  <PanelLeftOpen v-if="store.siderCollapsed" />
                  <PanelLeftClose v-else />
                </NIcon>
              </template>
            </NButton>
          </template>
          {{ store.siderCollapsed ? '展开侧边栏' : '收起侧边栏' }}
        </NTooltip>
      </div>
    </NLayoutSider>

    <!-- 移动端抽屉导航 -->
    <NDrawer v-model:show="mobileDrawer" placement="left" :width="236">
      <NDrawerContent :body-content-style="{ padding: '8px 0' }">
        <template #header>
          <div class="flex-row">
            <div class="brand-mark">
              <Shield :size="15" />
            </div>
            <span class="brand-title">{{ store.brandName }}</span>
          </div>
        </template>
        <NMenu :value="route.path" :options="menuOptions" :indent="18" @update:value="handleMenuSelect" />
      </NDrawerContent>
    </NDrawer>

    <!-- 右侧主区：56px 顶栏 + 一屏锁定内容容器 -->
    <NLayout position="static" style="height: 100%; display: flex; flex-direction: column;">
      <NLayoutHeader bordered class="shell-header">
        <div class="header-left">
          <NButton
            v-if="isMobile"
            quaternary
            size="small"
            aria-label="打开菜单"
            @click="mobileDrawer = true"
          >
            <template #icon>
              <NIcon :size="18"><MenuIcon /></NIcon>
            </template>
          </NButton>

          <NBreadcrumb>
            <NBreadcrumbItem>{{ isPlatformRoute ? '平台管理' : '应用工作区' }}</NBreadcrumbItem>
            <NBreadcrumbItem>{{ currentTitle }}</NBreadcrumbItem>
          </NBreadcrumb>

          <!-- 作用域感知应用切换器：仅在应用工作区显示 -->
          <template v-if="isAppRoute && store.apps.length > 0">
            <div class="header-divider" />
            <NSelect
              :value="store.activeApp?.app_id ?? null"
              :options="appSelectOptions"
              :render-label="renderAppOptionLabel"
              :consistent-menu-width="false"
              :menu-props="{ style: 'min-width: 240px;' }"
              size="medium"
              placeholder="选择应用"
              class="app-switcher-select"
              @update:value="(v: string) => store.setActiveApp(v)"
            />
            <NTooltip>
              <template #trigger>
                <NButton
                  quaternary
                  size="small"
                  :type="copiedPub ? 'success' : 'default'"
                  aria-label="复制应用公钥"
                  @click="copyActivePubKey"
                >
                  <template #icon>
                    <NIcon :size="15">
                      <Check v-if="copiedPub" />
                      <Copy v-else />
                    </NIcon>
                  </template>
                </NButton>
              </template>
              {{ copiedPub ? '已复制公钥' : '复制当前应用验签公钥' }}
            </NTooltip>
          </template>
        </div>

        <div class="header-right">
          <NTag
            v-if="isAppRoute && store.activeApp && !isMobile && (store.activeApp.frozen_at || store.activeApp.status !== 'enabled')"
            size="small"
            :bordered="false"
            type="warning"
          >
            {{ store.activeApp.frozen_at ? '应用已冻结' : '应用已停用' }}
          </NTag>

          <NTooltip>
            <template #trigger>
              <NButton quaternary circle size="small" aria-label="刷新当前视图" @click="store.triggerRefresh">
                <template #icon>
                  <NIcon :size="16"><RefreshCw /></NIcon>
                </template>
              </NButton>
            </template>
            刷新数据
          </NTooltip>

          <NTooltip>
            <template #trigger>
              <NButton
                quaternary
                circle
                size="small"
                :aria-label="store.dark ? '切换到浅色模式' : '切换到暗色模式'"
                @click="store.toggleTheme"
              >
                <template #icon>
                  <NIcon :size="16">
                    <Sun v-if="store.dark" />
                    <Moon v-else />
                  </NIcon>
                </template>
              </NButton>
            </template>
            {{ store.dark ? '切换至宋韵影青（亮色）' : '切换至月映影青（暗色）' }}
          </NTooltip>

          <NDropdown trigger="click" :options="userMenuOptions" @select="handleUserMenu">
            <button type="button" class="user-trigger">
              <NAvatar round :size="28" color="#2B7A8C" style="font-size: 12px; font-weight: 600;">
                {{ (store.admin?.username || 'A').slice(0, 1).toUpperCase() }}
              </NAvatar>
              <span v-if="!isMobile" class="user-name">{{ store.admin?.username }}</span>
            </button>
          </NDropdown>
        </div>
      </NLayoutHeader>

      <NLayoutContent class="shell-content" content-style="height:100%;padding:16px 20px;overflow:hidden;">
        <RouterView v-slot="{ Component: ViewComp }">
          <Transition name="page-fade" mode="out-in">
            <component :is="ViewComp" :key="`${route.path}-${store.refreshTick}`" />
          </Transition>
        </RouterView>
      </NLayoutContent>
    </NLayout>
  </NLayout>
</template>

<style scoped>
.shell-root {
  height: 100dvh;
}

.sider-brand {
  height: 56px;
  padding: 0 16px;
  display: flex;
  align-items: center;
  gap: 10px;
  border-bottom: 1px solid var(--yq-divider);
  flex-shrink: 0;
}

.sider-brand.collapsed {
  justify-content: center;
  padding: 0;
}

.brand-mark {
  width: 28px;
  height: 28px;
  border-radius: 6px;
  background-color: var(--yq-primary);
  color: #ffffff;
  display: flex;
  align-items: center;
  justify-content: center;
  flex-shrink: 0;
}

.brand-title {
  font-size: 15px;
  font-weight: 600;
  letter-spacing: -0.01em;
  color: var(--yq-ink);
}

.sider-menu-wrap {
  flex: 1;
  min-height: 0;
  padding: 8px 0;
}

.sider-footer {
  height: 44px;
  padding: 0 12px 0 16px;
  border-top: 1px solid var(--yq-divider);
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-shrink: 0;
}

.sider-footer.collapsed {
  justify-content: center;
  padding: 0;
}

.sider-status {
  display: flex;
  align-items: center;
  gap: 7px;
  font-size: 12px;
  color: var(--yq-ink-3);
}

.status-dot {
  width: 7px;
  height: 7px;
  border-radius: 50%;
  background-color: var(--yq-success);
}

.shell-header {
  height: 56px;
  padding: 0 20px;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  flex-shrink: 0;
}

.header-left,
.header-right {
  display: flex;
  align-items: center;
  gap: 10px;
  min-width: 0;
}

.header-divider {
  width: 1px;
  height: 16px;
  background-color: var(--yq-border);
  margin: 0 2px;
}

.app-switcher-select {
  width: 224px;
}

.user-trigger {
  display: inline-flex;
  align-items: center;
  gap: 8px;
  padding: 3px 8px 3px 4px;
  border: 1px solid transparent;
  border-radius: 999px;
  background: transparent;
  color: var(--yq-ink);
  cursor: pointer;
  transition: background-color 140ms ease;
}

.user-trigger:hover {
  background-color: var(--yq-surface-soft);
}

.user-name {
  font-size: 13px;
  font-weight: 500;
}

.shell-content {
  height: calc(100dvh - 56px);
  background-color: var(--yq-canvas);
}
</style>

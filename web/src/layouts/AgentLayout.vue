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
} from 'naive-ui';
import {
  LayoutDashboard,
  PlusCircle,
  KeyRound,
  Users,
  ReceiptText,
  UserCircle,
  Sun,
  Moon,
  LogOut,
  Menu as MenuIcon,
  Shield,
  RefreshCw,
  PanelLeftClose,
  PanelLeftOpen,
  ExternalLink,
} from 'lucide-vue-next';
import { useAppStore } from '@/stores/app';
import { fmtYuan } from '@/lib/format';

const route = useRoute();
const router = useRouter();
const store = useAppStore();

const isMobile = ref(false);
const mobileDrawer = ref(false);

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

const routeTitles: Record<string, string> = {
  '/agent/dashboard': '工作台概览',
  '/agent/make': '制卡中心',
  '/agent/cards': '代理与卡密',
  '/agent/balance-logs': '余额流水',
  '/agent/account': '账号安全',
};

const currentTitle = computed(() => {
  if (route.path === '/agent/cards') {
    const caps = new Set(store.agent?.caps ?? []);
    return caps.has('sub_agent') ? '代理与卡密' : '卡密与销量';
  }
  return routeTitles[route.path] ?? '代理工作台';
});

const menuOptions = computed<MenuOption[]>(() => {
  const caps = new Set(store.agent?.caps ?? []);
  return [
    {
      type: 'group',
      label: '渠道工作台',
      key: 'grp-agent',
      children: [
        { label: '工作台概览', key: '/agent/dashboard', icon: renderIcon(LayoutDashboard) },
        { label: '制卡中心', key: '/agent/make', icon: renderIcon(PlusCircle) },
        {
          label: caps.has('sub_agent') ? '代理与卡密' : '卡密与销量',
          key: '/agent/cards',
          icon: renderIcon(caps.has('sub_agent') ? Users : KeyRound),
        },
        { label: '余额流水', key: '/agent/balance-logs', icon: renderIcon(ReceiptText) },
        { label: '账号安全', key: '/agent/account', icon: renderIcon(UserCircle) },
      ],
    },
  ];
});

function handleMenuSelect(key: string) {
  if (key !== route.path) router.push(key);
  mobileDrawer.value = false;
}

const userMenuOptions = computed(() => [
  {
    label: `${store.agent?.nickname || store.agent?.username || '代理商'}（L${store.agent?.level ?? 1} 代理）`,
    key: 'info',
    disabled: true,
  },
  { type: 'divider', key: 'd1' },
  { label: '管理端入口', key: 'admin', icon: renderIcon(ExternalLink) },
  { label: '退出登录', key: 'logout', icon: renderIcon(LogOut) },
]);

function handleUserMenu(key: string) {
  if (key === 'admin') {
    router.push('/login');
  } else if (key === 'logout') {
    store.logoutAgent();
    router.push('/agent/login');
  }
}
</script>

<template>
  <NLayout has-sider position="absolute" class="shell-root">
    <NLayoutSider
      v-if="!isMobile"
      bordered
      collapse-mode="width"
      :collapsed-width="64"
      :width="220"
      :collapsed="store.siderCollapsed"
      :native-scrollbar="false"
      content-style="display:flex;flex-direction:column;height:100%;"
    >
      <RouterLink to="/agent/dashboard" class="sider-brand" :class="{ collapsed: store.siderCollapsed }">
        <div class="brand-mark">
          <Shield :size="16" />
        </div>
        <template v-if="!store.siderCollapsed">
          <span class="brand-title truncate">{{ store.brandName }}</span>
          <NTag size="small" :bordered="false" type="info" style="margin-left: auto; font-size: 11px; height: 20px; padding: 0 6px;">
            代理端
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
        <span v-if="!store.siderCollapsed" class="mono muted" style="font-size: 12px;">
          L{{ store.agent?.level ?? 1 }} · {{ fmtYuan(store.agent?.balance) }}
        </span>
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

    <NDrawer v-model:show="mobileDrawer" placement="left" :width="236">
      <NDrawerContent :body-content-style="{ padding: '8px 0' }">
        <template #header>
          <div class="flex-row">
            <div class="brand-mark"><Shield :size="15" /></div>
            <span class="brand-title">{{ store.brandName }} · 代理端</span>
          </div>
        </template>
        <NMenu :value="route.path" :options="menuOptions" :indent="18" @update:value="handleMenuSelect" />
      </NDrawerContent>
    </NDrawer>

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
            <NBreadcrumbItem>代理工作台</NBreadcrumbItem>
            <NBreadcrumbItem>{{ currentTitle }}</NBreadcrumbItem>
          </NBreadcrumb>
        </div>

        <div class="header-right">
          <NTag v-if="!isMobile" size="medium" :bordered="false" type="info" class="mono">
            可用余额 {{ fmtYuan(store.agent?.balance) }}
          </NTag>

          <NTooltip>
            <template #trigger>
              <NButton quaternary circle size="small" aria-label="刷新数据" @click="store.triggerRefresh">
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
            {{ store.dark ? '切换至亮色模式' : '切换至暗色模式' }}
          </NTooltip>

          <NDropdown trigger="click" :options="userMenuOptions" @select="handleUserMenu">
            <button type="button" class="user-trigger">
              <NAvatar round :size="28" color="#2B7A8C" style="font-size: 12px; font-weight: 600;">
                {{ (store.agent?.nickname || store.agent?.username || 'A').slice(0, 1).toUpperCase() }}
              </NAvatar>
              <span v-if="!isMobile" class="user-name">{{ store.agent?.nickname || store.agent?.username }}</span>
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

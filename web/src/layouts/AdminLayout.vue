<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref } from 'vue';
import { useRoute, useRouter } from 'vue-router';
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
  Menu,
  X,
  Shield,
  ChevronsUpDown,
  Check,
  Copy,
  Plus,
  Search,
} from 'lucide-vue-next';
import { useAppStore, type AppItem } from '@/stores/app';
import { copyText } from '@/lib/format';
import UiBadge from '@/ui/UiBadge.vue';

const route = useRoute();
const router = useRouter();
const store = useAppStore();
const mobileNavOpen = ref(false);
const switcherOpen = ref(false);
const appSearch = ref('');
const switcherRef = ref<HTMLElement | null>(null);

const appNav = [
  { to: '/dashboard', label: '概览', icon: LayoutDashboard },
  { to: '/cards', label: '卡密管理', icon: KeyRound },
  { to: '/card-types', label: '卡种规则', icon: Tags },
  { to: '/sessions', label: '在线会话', icon: Radio },
  { to: '/cloud', label: '云端配置', icon: Cloud },
  { to: '/security', label: '安全风控', icon: ShieldCheck },
];

const platformNav = computed(() => [
  { to: '/apps', label: '应用管理', icon: Boxes },
  { to: '/agents', label: '代理分销', icon: Users },
  ...(store.isSuper ? [{ to: '/admins', label: '管理员', icon: UserCog }] : []),
  { to: '/settings', label: '系统设置', icon: Settings },
]);

const isPlatformRoute = computed(() => platformNav.value.some((n) => n.to === route.path));

const currentPageLabel = computed(() => {
  const found = [...appNav, ...platformNav.value].find((n) => n.to === route.path);
  return found?.label ?? '控制台';
});

const filteredApps = computed(() => {
  const q = appSearch.value.trim().toLowerCase();
  if (!q) return store.apps;
  return store.apps.filter((a) => a.name.toLowerCase().includes(q) || a.app_id.toLowerCase().includes(q));
});

const roleLabel = computed(() => {
  const r = store.admin?.role;
  if (r === 'super_admin') return '超级管理员';
  if (r === 'admin') return '管理员';
  return '只读观察者';
});

function appDotClass(a: AppItem | null | undefined) {
  if (!a) return 'bg-[#8B929E]';
  if (a.frozen_at) return 'bg-[#0369A1] dark:bg-[#38BDF8]';
  if (a.status === 'maintenance') return 'bg-[#B45309] dark:bg-[#FBBF24]';
  if (a.status === 'disabled') return 'bg-[#BE123C] dark:bg-[#FB7185]';
  return 'bg-[#15803D] dark:bg-[#34D399]';
}

function selectApp(appId: string) {
  store.setActiveApp(appId);
  switcherOpen.value = false;
  appSearch.value = '';
}

function onDocClick(e: MouseEvent) {
  if (switcherOpen.value && switcherRef.value && !switcherRef.value.contains(e.target as Node)) {
    switcherOpen.value = false;
  }
}

function onKey(e: KeyboardEvent) {
  if (e.key === 'Escape' && switcherOpen.value) switcherOpen.value = false;
}

onMounted(() => {
  document.addEventListener('click', onDocClick);
  window.addEventListener('keydown', onKey);
});
onUnmounted(() => {
  document.removeEventListener('click', onDocClick);
  window.removeEventListener('keydown', onKey);
});

function logout() {
  store.logoutAdmin();
  router.push('/login');
}
</script>

<template>
  <div class="flex min-h-[100dvh] bg-[var(--mx-canvas)] text-[var(--mx-ink)]">
    <!-- 纯净左侧导航栏（224px 桌面常驻 + 移动端抽屉） -->
    <aside
      class="fixed inset-y-0 left-0 z-40 flex w-[224px] shrink-0 flex-col border-r border-[var(--mx-border)] bg-[var(--mx-rail)] transition-transform duration-200 lg:static lg:translate-x-0"
      :class="mobileNavOpen ? 'translate-x-0' : '-translate-x-full'"
    >
      <!-- 顶部品牌栏（52px 与顶栏严格齐平） -->
      <div class="flex h-[52px] items-center justify-between border-b border-[var(--mx-border-subtle)] px-4">
        <RouterLink to="/dashboard" class="flex min-w-0 items-center gap-2.5">
          <div class="flex h-7 w-7 shrink-0 items-center justify-center rounded-[7px] bg-[var(--mx-accent)] text-white">
            <Shield class="h-4 w-4" />
          </div>
          <span class="truncate text-[14px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">{{ store.brandName }}</span>
        </RouterLink>
        <button
          type="button"
          class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon lg:hidden"
          aria-label="关闭菜单"
          @click="mobileNavOpen = false"
        >
          <X class="h-4 w-4" />
        </button>
      </div>

      <!-- 纯净分组导航 -->
      <nav class="flex-1 space-y-5 overflow-y-auto px-3 py-4">
        <div>
          <p class="mb-1.5 px-2.5 text-[11px] font-medium tracking-[0.04em] text-[var(--mx-ink-muted)]">应用工作区</p>
          <div class="space-y-0.5">
            <RouterLink
              v-for="item in appNav"
              :key="item.to"
              :to="item.to"
              class="flex h-[34px] items-center gap-2.5 rounded-[8px] px-2.5 text-[13px] font-medium transition-colors"
              :class="
                route.path === item.to
                  ? 'bg-[var(--mx-accent-wash)] text-[var(--mx-accent)]'
                  : 'text-[var(--mx-ink-secondary)] hover:bg-[var(--mx-surface-hover)] hover:text-[var(--mx-ink)]'
              "
              @click="mobileNavOpen = false"
            >
              <component :is="item.icon" class="h-4 w-4 shrink-0" />
              <span class="truncate">{{ item.label }}</span>
            </RouterLink>
          </div>
        </div>

        <div>
          <p class="mb-1.5 px-2.5 text-[11px] font-medium tracking-[0.04em] text-[var(--mx-ink-muted)]">平台管理</p>
          <div class="space-y-0.5">
            <RouterLink
              v-for="item in platformNav"
              :key="item.to"
              :to="item.to"
              class="flex h-[34px] items-center gap-2.5 rounded-[8px] px-2.5 text-[13px] font-medium transition-colors"
              :class="
                route.path === item.to
                  ? 'bg-[var(--mx-accent-wash)] text-[var(--mx-accent)]'
                  : 'text-[var(--mx-ink-secondary)] hover:bg-[var(--mx-surface-hover)] hover:text-[var(--mx-ink)]'
              "
              @click="mobileNavOpen = false"
            >
              <component :is="item.icon" class="h-4 w-4 shrink-0" />
              <span class="truncate">{{ item.label }}</span>
            </RouterLink>
          </div>
        </div>
      </nav>

      <!-- 底部紧凑操作员账号栏（56px） -->
      <div class="flex h-[56px] items-center justify-between gap-2 border-t border-[var(--mx-border-subtle)] px-3.5">
        <div class="flex min-w-0 items-center gap-2.5">
          <div class="flex h-7 w-7 shrink-0 items-center justify-center rounded-full bg-[var(--mx-accent)] text-xs font-semibold text-white uppercase">
            {{ (store.admin?.username || 'A').slice(0, 1) }}
          </div>
          <div class="min-w-0">
            <p class="truncate text-xs font-semibold leading-tight text-[var(--mx-ink)]">{{ store.admin?.username }}</p>
            <p class="mt-0.5 truncate text-[11px] leading-tight text-[var(--mx-ink-muted)]">{{ roleLabel }}</p>
          </div>
        </div>
        <button
          type="button"
          class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon"
          title="退出登录"
          @click="logout"
        >
          <LogOut class="h-3.5 w-3.5" />
        </button>
      </div>
    </aside>

    <!-- 移动端遮罩 -->
    <Transition name="fade">
      <div v-if="mobileNavOpen" class="fixed inset-0 z-30 bg-[#0B0C0F]/40 lg:hidden" @click="mobileNavOpen = false" />
    </Transition>

    <!-- 右侧主工作区 -->
    <div class="flex min-w-0 flex-1 flex-col">
      <!-- 顶部栏（52px 毛玻璃 + Vercel 风格作用域面包屑切换器） -->
      <header class="sticky top-0 z-20 flex h-[52px] items-center justify-between gap-3 border-b border-[var(--mx-border)] bg-white/85 px-4 backdrop-blur-md lg:px-6 dark:bg-[#0B0C0F]/85">
        <div class="flex min-w-0 items-center gap-2">
          <button
            type="button"
            class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon lg:hidden"
            aria-label="打开菜单"
            @click="mobileNavOpen = true"
          >
            <Menu class="h-4.5 w-4.5" />
          </button>

          <!-- 平台管理路由：明确显示全局作用域面包屑 -->
          <div v-if="isPlatformRoute" class="flex min-w-0 items-center gap-2 text-[13px]">
            <span class="text-[var(--mx-ink-muted)]">平台管理</span>
            <span class="text-[var(--mx-border)]">/</span>
            <span class="truncate font-medium text-[var(--mx-ink)]">{{ currentPageLabel }}</span>
          </div>

          <!-- 应用工作区路由：Vercel 行内面包屑应用切换器 -->
          <div v-else class="flex min-w-0 items-center gap-1.5 text-[13px]">
            <div v-if="store.apps.length > 0" ref="switcherRef" class="relative">
              <button
                type="button"
                class="flex h-[32px] max-w-[240px] items-center gap-2 rounded-[7px] px-2 text-left transition-colors hover:bg-[var(--mx-surface-hover)] cursor-pointer"
                :class="switcherOpen ? 'bg-[var(--mx-surface-hover)]' : ''"
                @click="switcherOpen = !switcherOpen"
              >
                <span class="h-2 w-2 shrink-0 rounded-full" :class="appDotClass(store.activeApp)" />
                <span class="truncate font-medium text-[var(--mx-ink)]">{{ store.activeApp?.name }}</span>
                <span class="hidden rounded bg-[var(--mx-rail)] px-1.5 py-0.5 font-mono text-[11px] text-[var(--mx-ink-secondary)] sm:inline">
                  {{ store.activeApp?.app_id }}
                </span>
                <ChevronsUpDown class="h-3.5 w-3.5 shrink-0 text-[var(--mx-ink-muted)]" />
              </button>

              <!-- 自定义应用切换浮层 Popover -->
              <Transition name="fade">
                <div
                  v-if="switcherOpen"
                  class="absolute top-[calc(100%+6px)] left-0 z-50 w-[290px] overflow-hidden rounded-[10px] border border-[var(--mx-border)] bg-[var(--mx-surface)] shadow-[var(--mx-shadow-popover)]"
                >
                  <div v-if="store.apps.length > 4" class="border-b border-[var(--mx-border-subtle)] p-2">
                    <div class="relative">
                      <Search class="pointer-events-none absolute top-2.5 left-2.5 h-3.5 w-3.5 text-[var(--mx-ink-muted)]" />
                      <input
                        v-model="appSearch"
                        class="ui-input !h-[30px] !pl-8 !text-xs"
                        placeholder="搜索应用名或标识…"
                      />
                    </div>
                  </div>

                  <div class="max-h-64 overflow-y-auto p-1.5">
                    <p class="px-2 py-1 text-[11px] font-medium text-[var(--mx-ink-muted)]">切换当前应用 ({{ store.apps.length }})</p>
                    <div
                      v-for="a in filteredApps"
                      :key="a.app_id"
                      class="group flex items-center justify-between gap-2 rounded-[7px] px-2 py-1.5 transition-colors hover:bg-[var(--mx-surface-hover)]"
                      :class="a.app_id === store.activeAppId ? 'bg-[var(--mx-accent-wash)]' : ''"
                    >
                      <button
                        type="button"
                        class="flex min-w-0 flex-1 items-center gap-2 text-left cursor-pointer"
                        @click="selectApp(a.app_id)"
                      >
                        <span class="h-2 w-2 shrink-0 rounded-full" :class="appDotClass(a)" />
                        <div class="min-w-0 flex-1">
                          <p
                            class="truncate text-[13px] font-medium leading-tight"
                            :class="a.app_id === store.activeAppId ? 'text-[var(--mx-accent)]' : 'text-[var(--mx-ink)]'"
                          >
                            {{ a.name }}
                          </p>
                          <p class="mt-0.5 truncate font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ a.app_id }}</p>
                        </div>
                        <Check v-if="a.app_id === store.activeAppId" class="h-3.5 w-3.5 shrink-0 text-[var(--mx-accent)]" />
                      </button>
                      <button
                        type="button"
                        class="ui-btn ui-btn-ghost !h-6 !w-6 !p-0 opacity-60 hover:opacity-100"
                        title="复制该应用 ECDSA P-256 验签公钥"
                        @click.stop="copyText(a.sign_pub, `已复制 ${a.app_id} 验签公钥`)"
                      >
                        <Copy class="h-3 w-3" />
                      </button>
                    </div>
                  </div>

                  <div class="border-t border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-1.5">
                    <RouterLink
                      to="/apps"
                      class="flex h-[30px] items-center gap-2 rounded-[6px] px-2 text-xs font-medium text-[var(--mx-ink-secondary)] transition-colors hover:bg-[var(--mx-surface-hover)] hover:text-[var(--mx-ink)]"
                      @click="switcherOpen = false"
                    >
                      <Plus class="h-3.5 w-3.5" /> 管理 / 新建应用
                    </RouterLink>
                  </div>
                </div>
              </Transition>
            </div>

            <RouterLink v-else to="/apps" class="flex h-[32px] items-center gap-1.5 rounded-[7px] px-2 text-xs font-medium text-[var(--mx-accent)] hover:bg-[var(--mx-accent-wash)]">
              <Plus class="h-3.5 w-3.5" /> 创建首个应用
            </RouterLink>

            <span class="text-[var(--mx-border)]">/</span>
            <span class="truncate font-medium text-[var(--mx-ink)]">{{ currentPageLabel }}</span>

            <UiBadge v-if="store.activeApp?.frozen_at" tone="blue" class="ml-1 hidden sm:inline-flex">应用已冻结</UiBadge>
            <UiBadge v-else-if="store.activeApp?.status === 'maintenance'" tone="amber" class="ml-1 hidden sm:inline-flex">维护中</UiBadge>
            <UiBadge v-else-if="store.activeApp?.status === 'disabled'" tone="rose" class="ml-1 hidden sm:inline-flex">已停用</UiBadge>
          </div>
        </div>

        <!-- 顶栏右侧统一控件（34px 基准线） -->
        <div class="flex items-center gap-2">
          <span
            v-if="!isPlatformRoute && store.activeApp && !store.activeApp.frozen_at && store.activeApp.status === 'enabled'"
            class="hidden items-center gap-1.5 text-xs text-[var(--mx-ink-muted)] md:inline-flex"
          >
            <span class="h-1.5 w-1.5 rounded-full bg-[#15803D] dark:bg-[#34D399]" />
            <span>心跳 <strong class="font-mono font-medium text-[var(--mx-ink-secondary)]">{{ store.activeApp.heartbeat_interval }}s</strong></span>
          </span>
          <span v-if="!isPlatformRoute && store.activeApp" class="hidden h-3.5 w-px bg-[var(--mx-border)] md:inline-block" />
          <RouterLink to="/agent/login" class="ui-btn ui-btn-ghost hidden !h-[32px] !px-2.5 !text-xs sm:inline-flex">
            代理入口
          </RouterLink>
          <button
            type="button"
            class="ui-btn ui-btn-ghost ui-btn-icon !h-[32px] !w-[32px]"
            :title="store.dark ? '切换到浅色模式' : '切换到暗色模式'"
            @click="store.toggleTheme"
          >
            <Sun v-if="store.dark" class="h-4 w-4" />
            <Moon v-else class="h-4 w-4" />
          </button>
        </div>
      </header>

      <!-- 页面主容器（统一最大宽度 1320px） -->
      <main class="mx-auto w-full max-w-[1320px] flex-1 px-4 py-5 lg:px-6 lg:py-6">
        <RouterView />
      </main>
    </div>
  </div>
</template>

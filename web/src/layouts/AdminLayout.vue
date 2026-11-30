<script setup lang="ts">
import { computed, ref } from 'vue';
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
  Copy,
  Menu,
  X,
  Shield,
} from 'lucide-vue-next';
import { useAppStore } from '@/stores/app';
import { copyText } from '@/lib/format';
import UiBadge from '@/ui/UiBadge.vue';

const route = useRoute();
const router = useRouter();
const store = useAppStore();
const mobileNavOpen = ref(false);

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

const roleLabel = computed(() => {
  const r = store.admin?.role;
  if (r === 'super_admin') return '超级管理员';
  if (r === 'admin') return '管理员';
  return '只读观察者';
});

function logout() {
  store.logoutAdmin();
  router.push('/login');
}
</script>

<template>
  <div class="flex min-h-screen bg-zinc-50 text-zinc-900 dark:bg-zinc-950 dark:text-zinc-100">
    <!-- 侧边栏（桌面常驻 + 移动抽屉） -->
    <aside
      class="fixed inset-y-0 left-0 z-40 flex w-60 flex-col border-r border-zinc-200/80 bg-white transition-transform lg:static lg:translate-x-0 dark:border-zinc-800/80 dark:bg-zinc-950"
      :class="mobileNavOpen ? 'translate-x-0' : '-translate-x-full'"
    >
      <!-- 品牌头 -->
      <div class="flex h-14 items-center justify-between border-b border-zinc-100 px-4 dark:border-zinc-900">
        <div class="flex items-center gap-2.5">
          <div class="flex h-7 w-7 items-center justify-center rounded-lg bg-zinc-900 text-white dark:bg-zinc-100 dark:text-zinc-900">
            <Shield class="h-4 w-4" />
          </div>
          <div class="flex items-baseline gap-1.5">
            <span class="text-sm font-semibold tracking-tight">MixrAuth</span>
            <span class="rounded bg-zinc-100 px-1.5 py-0.5 font-mono text-[10px] font-medium text-zinc-500 dark:bg-zinc-800 dark:text-zinc-400">MixrNet</span>
          </div>
        </div>
        <button class="rounded-lg p-1 text-zinc-400 lg:hidden" @click="mobileNavOpen = false">
          <X class="h-4 w-4" />
        </button>
      </div>

      <!-- 导航列表 -->
      <nav class="flex-1 space-y-5 overflow-y-auto px-3 py-4">
        <div>
          <p class="mb-1.5 px-2.5 text-[11px] font-medium tracking-wider text-zinc-400 uppercase">应用工作区</p>
          <div class="space-y-0.5">
            <RouterLink
              v-for="item in appNav"
              :key="item.to"
              :to="item.to"
              class="flex items-center gap-2.5 rounded-lg px-2.5 py-2 text-sm font-medium transition"
              :class="
                route.path === item.to
                  ? 'bg-zinc-900 text-white dark:bg-zinc-100 dark:text-zinc-900'
                  : 'text-zinc-600 hover:bg-zinc-100 hover:text-zinc-900 dark:text-zinc-400 dark:hover:bg-zinc-900 dark:hover:text-zinc-100'
              "
              @click="mobileNavOpen = false"
            >
              <component :is="item.icon" class="h-4 w-4 shrink-0" />
              <span>{{ item.label }}</span>
            </RouterLink>
          </div>
        </div>

        <div>
          <p class="mb-1.5 px-2.5 text-[11px] font-medium tracking-wider text-zinc-400 uppercase">平台管理</p>
          <div class="space-y-0.5">
            <RouterLink
              v-for="item in platformNav"
              :key="item.to"
              :to="item.to"
              class="flex items-center gap-2.5 rounded-lg px-2.5 py-2 text-sm font-medium transition"
              :class="
                route.path === item.to
                  ? 'bg-zinc-900 text-white dark:bg-zinc-100 dark:text-zinc-900'
                  : 'text-zinc-600 hover:bg-zinc-100 hover:text-zinc-900 dark:text-zinc-400 dark:hover:bg-zinc-900 dark:hover:text-zinc-100'
              "
              @click="mobileNavOpen = false"
            >
              <component :is="item.icon" class="h-4 w-4 shrink-0" />
              <span>{{ item.label }}</span>
            </RouterLink>
          </div>
        </div>
      </nav>

      <!-- 底部账号卡 -->
      <div class="border-t border-zinc-100 p-3 dark:border-zinc-900">
        <div class="flex items-center justify-between gap-2 rounded-lg bg-zinc-50 px-2.5 py-2 dark:bg-zinc-900/80">
          <div class="min-w-0">
            <p class="truncate text-xs font-semibold text-zinc-900 dark:text-zinc-100">{{ store.admin?.username }}</p>
            <p class="text-[11px] text-zinc-500">{{ roleLabel }}</p>
          </div>
          <button
            class="rounded-md p-1.5 text-zinc-400 hover:bg-zinc-200/70 hover:text-zinc-700 dark:hover:bg-zinc-800 dark:hover:text-zinc-200 cursor-pointer"
            title="退出登录"
            @click="logout"
          >
            <LogOut class="h-4 w-4" />
          </button>
        </div>
      </div>
    </aside>

    <!-- 移动端遮罩 -->
    <div v-if="mobileNavOpen" class="fixed inset-0 z-30 bg-zinc-950/40 lg:hidden" @click="mobileNavOpen = false" />

    <!-- 主内容区 -->
    <div class="flex min-w-0 flex-1 flex-col">
      <!-- 顶部栏：纯选择应用切换器 + 一键复制公钥 + 主题切换 -->
      <header class="sticky top-0 z-20 flex h-14 items-center justify-between gap-3 border-b border-zinc-200/80 bg-white/85 px-4 backdrop-blur-md lg:px-6 dark:border-zinc-800/80 dark:bg-zinc-950/85">
        <div class="flex min-w-0 items-center gap-3">
          <button class="rounded-lg p-1.5 text-zinc-500 hover:bg-zinc-100 lg:hidden dark:hover:bg-zinc-800" @click="mobileNavOpen = true">
            <Menu class="h-5 w-5" />
          </button>

          <div v-if="store.apps.length > 0" class="flex items-center gap-2">
            <select
              :value="store.activeAppId"
              class="rounded-lg border border-zinc-200 bg-zinc-50 px-2.5 py-1.5 text-sm font-medium text-zinc-900 outline-none transition hover:border-zinc-300 focus:border-zinc-900 dark:border-zinc-800 dark:bg-zinc-900 dark:text-zinc-100 cursor-pointer"
              @change="store.setActiveApp(($event.target as HTMLSelectElement).value)"
            >
              <option v-for="a in store.apps" :key="a.app_id" :value="a.app_id">
                {{ a.name }} ({{ a.app_id }})
              </option>
            </select>

            <button
              v-if="store.activeApp"
              class="hidden items-center gap-1.5 rounded-lg border border-zinc-200/90 bg-white px-2.5 py-1.5 text-xs text-zinc-600 transition hover:bg-zinc-50 sm:inline-flex dark:border-zinc-800 dark:bg-zinc-900 dark:text-zinc-400 dark:hover:bg-zinc-800 cursor-pointer"
              title="点击复制该应用的 ECDSA P-256 验签公钥"
              @click="copyText(store.activeApp.sign_pub, '已复制应用验签公钥')"
            >
              <Copy class="h-3.5 w-3.5" />
              <span class="font-mono">公钥 {{ store.activeApp.sign_pub.slice(0, 10) }}…</span>
            </button>

            <UiBadge v-if="store.activeApp?.frozen_at" tone="blue">应用已冻结</UiBadge>
            <UiBadge v-else-if="store.activeApp?.status === 'maintenance'" tone="amber">维护中</UiBadge>
            <UiBadge v-else-if="store.activeApp?.status === 'disabled'" tone="rose">已停用</UiBadge>
          </div>
          <RouterLink v-else to="/apps" class="text-xs font-medium text-zinc-500 hover:text-zinc-900 dark:hover:text-zinc-100">
            + 创建第一个应用
          </RouterLink>
        </div>

        <div class="flex items-center gap-2">
          <RouterLink
            to="/agent/login"
            class="hidden rounded-lg px-2.5 py-1.5 text-xs font-medium text-zinc-500 hover:bg-zinc-100 hover:text-zinc-900 sm:inline-flex dark:hover:bg-zinc-800 dark:hover:text-zinc-100"
          >
            代理入口
          </RouterLink>
          <button
            class="rounded-lg p-2 text-zinc-500 transition hover:bg-zinc-100 hover:text-zinc-900 dark:text-zinc-400 dark:hover:bg-zinc-800 dark:hover:text-zinc-100 cursor-pointer"
            :title="store.dark ? '切换到浅色模式' : '切换到深色模式'"
            @click="store.toggleTheme"
          >
            <Sun v-if="store.dark" class="h-4 w-4" />
            <Moon v-else class="h-4 w-4" />
          </button>
        </div>
      </header>

      <main class="mx-auto w-full max-w-7xl flex-1 p-4 lg:p-6">
        <RouterView />
      </main>
    </div>
  </div>
</template>

<script setup lang="ts">
import { computed, ref } from 'vue';
import { useRoute, useRouter } from 'vue-router';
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
  Menu,
  X,
  Shield,
} from 'lucide-vue-next';
import { useAppStore } from '@/stores/app';
import { fmtYuan } from '@/lib/format';
import UiBadge from '@/ui/UiBadge.vue';

const route = useRoute();
const router = useRouter();
const store = useAppStore();
const mobileNavOpen = ref(false);

const navItems = computed(() => {
  const caps = new Set(store.agent?.caps ?? []);
  return [
    { to: '/agent/dashboard', label: '概览', icon: LayoutDashboard },
    { to: '/agent/make', label: '制卡中心', icon: PlusCircle },
    { to: '/agent/cards', label: '名下卡密', icon: KeyRound },
    ...(caps.has('sub_agent') ? [{ to: '/agent/sub-agents', label: '下级代理', icon: Users }] : []),
    { to: '/agent/balance-logs', label: '余额流水', icon: ReceiptText },
    { to: '/agent/account', label: '账号安全', icon: UserCircle },
  ];
});

const currentLabel = computed(() => navItems.value.find((i) => i.to === route.path)?.label ?? '代理工作台');

function logout() {
  store.logoutAgent();
  router.push('/agent/login');
}
</script>

<template>
  <div class="flex min-h-[100dvh] bg-[var(--mx-canvas)] text-[var(--mx-ink)]">
    <!-- 纯净代理端侧边栏（224px） -->
    <aside
      class="fixed inset-y-0 left-0 z-40 flex w-[224px] shrink-0 flex-col border-r border-[var(--mx-border)] bg-[var(--mx-rail)] transition-transform duration-200 lg:static lg:translate-x-0"
      :class="mobileNavOpen ? 'translate-x-0' : '-translate-x-full'"
    >
      <div class="flex h-[52px] items-center justify-between border-b border-[var(--mx-border-subtle)] px-4">
        <RouterLink to="/agent/dashboard" class="flex min-w-0 items-center gap-2.5">
          <div class="flex h-7 w-7 shrink-0 items-center justify-center rounded-[7px] bg-[var(--mx-accent)] text-white">
            <Shield class="h-4 w-4" />
          </div>
          <div class="min-w-0">
            <span class="block truncate text-[14px] font-semibold leading-none tracking-[-0.02em]">{{ store.brandName }}</span>
            <span class="mt-0.5 block text-[10px] font-medium text-[var(--mx-ink-muted)]">代理端</span>
          </div>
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

      <nav class="flex-1 space-y-0.5 overflow-y-auto px-3 py-4">
        <p class="mb-1.5 px-2.5 text-[11px] font-medium tracking-[0.04em] text-[var(--mx-ink-muted)]">渠道工作台</p>
        <RouterLink
          v-for="item in navItems"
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
      </nav>

      <div class="flex h-[56px] items-center justify-between gap-2 border-t border-[var(--mx-border-subtle)] px-3.5">
        <div class="flex min-w-0 items-center gap-2.5">
          <div class="flex h-7 w-7 shrink-0 items-center justify-center rounded-full bg-[var(--mx-accent)] text-xs font-semibold text-white uppercase">
            {{ (store.agent?.nickname || store.agent?.username || 'A').slice(0, 1) }}
          </div>
          <div class="min-w-0">
            <p class="truncate text-xs font-semibold leading-tight text-[var(--mx-ink)]">{{ store.agent?.nickname || store.agent?.username }}</p>
            <p class="mt-0.5 truncate font-mono text-[11px] leading-tight text-[var(--mx-ink-muted)]">L{{ store.agent?.level }} · {{ fmtYuan(store.agent?.balance) }}</p>
          </div>
        </div>
        <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon" title="退出登录" @click="logout">
          <LogOut class="h-3.5 w-3.5" />
        </button>
      </div>
    </aside>

    <Transition name="fade">
      <div v-if="mobileNavOpen" class="fixed inset-0 z-30 bg-[#0B0C0F]/40 lg:hidden" @click="mobileNavOpen = false" />
    </Transition>

    <div class="flex min-w-0 flex-1 flex-col">
      <header class="sticky top-0 z-20 flex h-[52px] items-center justify-between gap-3 border-b border-[var(--mx-border)] bg-white/85 px-4 backdrop-blur-md lg:px-6 dark:bg-[#0B0C0F]/85">
        <div class="flex min-w-0 items-center gap-2 text-[13px]">
          <button
            type="button"
            class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon lg:hidden"
            aria-label="打开菜单"
            @click="mobileNavOpen = true"
          >
            <Menu class="h-4.5 w-4.5" />
          </button>
          <span class="text-[var(--mx-ink-muted)]">代理工作台</span>
          <span class="text-[var(--mx-border)]">/</span>
          <span class="truncate font-medium text-[var(--mx-ink)]">{{ currentLabel }}</span>
          <UiBadge tone="emerald" class="ml-2 hidden sm:inline-flex">
            <span class="font-mono">可用余额 {{ fmtYuan(store.agent?.balance) }}</span>
          </UiBadge>
        </div>

        <div class="flex items-center gap-2">
          <RouterLink to="/login" class="ui-btn ui-btn-ghost hidden !h-[32px] !px-2.5 !text-xs sm:inline-flex">
            管理端入口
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

      <main class="mx-auto w-full max-w-[1320px] flex-1 px-4 py-5 lg:px-6 lg:py-6">
        <RouterView />
      </main>
    </div>
  </div>
</template>

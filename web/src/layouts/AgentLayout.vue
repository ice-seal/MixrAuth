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

function logout() {
  store.logoutAgent();
  router.push('/agent/login');
}
</script>

<template>
  <div class="flex min-h-screen bg-zinc-50 text-zinc-900 dark:bg-zinc-950 dark:text-zinc-100">
    <aside
      class="fixed inset-y-0 left-0 z-40 flex w-60 flex-col border-r border-zinc-200/80 bg-white transition-transform lg:static lg:translate-x-0 dark:border-zinc-800/80 dark:bg-zinc-950"
      :class="mobileNavOpen ? 'translate-x-0' : '-translate-x-full'"
    >
      <div class="flex h-14 items-center justify-between border-b border-zinc-100 px-4 dark:border-zinc-900">
        <div class="flex min-w-0 items-center gap-2.5">
          <div class="flex h-7 w-7 shrink-0 items-center justify-center rounded-lg bg-zinc-900 text-white dark:bg-zinc-100 dark:text-zinc-900">
            <Shield class="h-4 w-4" />
          </div>
          <span class="truncate text-sm font-semibold">{{ store.brandName }} 代理端</span>
        </div>
        <button class="rounded-lg p-1 text-zinc-400 lg:hidden" @click="mobileNavOpen = false">
          <X class="h-4 w-4" />
        </button>
      </div>

      <nav class="flex-1 space-y-0.5 px-3 py-4">
        <RouterLink
          v-for="item in navItems"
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
      </nav>

      <div class="border-t border-zinc-100 p-3 dark:border-zinc-900">
        <div class="flex items-center justify-between gap-2 rounded-lg bg-zinc-50 px-2.5 py-2 dark:bg-zinc-900/80">
          <div class="min-w-0">
            <p class="truncate text-xs font-semibold">{{ store.agent?.nickname || store.agent?.username }}</p>
            <p class="text-[11px] text-zinc-500">{{ store.agent?.level }} 级代理 · 余额 {{ fmtYuan(store.agent?.balance) }}</p>
          </div>
          <button class="rounded-md p-1.5 text-zinc-400 hover:bg-zinc-200/70 hover:text-zinc-700 dark:hover:bg-zinc-800 cursor-pointer" @click="logout">
            <LogOut class="h-4 w-4" />
          </button>
        </div>
      </div>
    </aside>

    <div v-if="mobileNavOpen" class="fixed inset-0 z-30 bg-zinc-950/40 lg:hidden" @click="mobileNavOpen = false" />

    <div class="flex min-w-0 flex-1 flex-col">
      <header class="sticky top-0 z-20 flex h-14 items-center justify-between border-b border-zinc-200/80 bg-white/85 px-4 backdrop-blur-md lg:px-6 dark:border-zinc-800/80 dark:bg-zinc-950/85">
        <div class="flex items-center gap-3">
          <button class="rounded-lg p-1.5 text-zinc-500 lg:hidden" @click="mobileNavOpen = true">
            <Menu class="h-5 w-5" />
          </button>
          <div class="flex items-center gap-2 text-sm">
            <span class="text-zinc-500">当前余额</span>
            <span class="font-mono font-semibold text-emerald-600 dark:text-emerald-400">{{ fmtYuan(store.agent?.balance) }}</span>
          </div>
        </div>
        <button
          class="rounded-lg p-2 text-zinc-500 hover:bg-zinc-100 dark:hover:bg-zinc-800 cursor-pointer"
          @click="store.toggleTheme"
        >
          <Sun v-if="store.dark" class="h-4 w-4" />
          <Moon v-else class="h-4 w-4" />
        </button>
      </header>
      <main class="mx-auto w-full max-w-6xl flex-1 p-4 lg:p-6">
        <RouterView />
      </main>
    </div>
  </div>
</template>

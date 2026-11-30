import { createRouter, createWebHistory } from 'vue-router';
import { getToken, installApi } from '@/lib/http';
import { useAppStore } from '@/stores/app';
import { loadingBar } from '@/ui/toast';

import InstallView from '@/views/InstallView.vue';
import AdminLayout from '@/layouts/AdminLayout.vue';
import AgentLayout from '@/layouts/AgentLayout.vue';

import LoginView from '@/views/admin/LoginView.vue';
import DashboardView from '@/views/admin/DashboardView.vue';
import AppsView from '@/views/admin/AppsView.vue';
import CardsView from '@/views/admin/CardsView.vue';
import CardTypesView from '@/views/admin/CardTypesView.vue';
import SessionsView from '@/views/admin/SessionsView.vue';
import CloudConfigView from '@/views/admin/CloudConfigView.vue';
import SecurityView from '@/views/admin/SecurityView.vue';
import AgentsView from '@/views/admin/AgentsView.vue';
import AdminsView from '@/views/admin/AdminsView.vue';
import SettingsView from '@/views/admin/SettingsView.vue';

import AgentLoginView from '@/views/agent/AgentLoginView.vue';
import AgentDashboardView from '@/views/agent/AgentDashboardView.vue';
import AgentMakeCardsView from '@/views/agent/AgentMakeCardsView.vue';
import AgentCardsView from '@/views/agent/AgentCardsView.vue';
import AgentSubAgentsView from '@/views/agent/AgentSubAgentsView.vue';
import AgentBalanceLogsView from '@/views/agent/AgentBalanceLogsView.vue';
import AgentAccountView from '@/views/agent/AgentAccountView.vue';

let installChecked = false;
let isSystemInstalled = true;

export function markSystemInstalled() {
  installChecked = true;
  isSystemInstalled = true;
}

const router = createRouter({
  history: createWebHistory(),
  routes: [
    { path: '/install', name: 'install', component: InstallView, meta: { public: true } },
    { path: '/login', name: 'admin-login', component: LoginView, meta: { public: true } },
    {
      path: '/',
      component: AdminLayout,
      meta: { realm: 'admin' },
      children: [
        { path: '', redirect: '/dashboard' },
        { path: 'dashboard', name: 'dashboard', component: DashboardView },
        { path: 'cards', name: 'cards', component: CardsView },
        { path: 'card-types', name: 'card-types', component: CardTypesView },
        { path: 'sessions', name: 'sessions', component: SessionsView },
        { path: 'cloud', name: 'cloud', component: CloudConfigView },
        { path: 'security', name: 'security', component: SecurityView },
        { path: 'apps', name: 'apps', component: AppsView },
        { path: 'agents', name: 'agents', component: AgentsView },
        { path: 'admins', name: 'admins', component: AdminsView },
        { path: 'settings', name: 'settings', component: SettingsView },
      ],
    },
    { path: '/agent/login', name: 'agent-login', component: AgentLoginView, meta: { public: true } },
    {
      path: '/agent',
      component: AgentLayout,
      meta: { realm: 'agent' },
      children: [
        { path: '', redirect: '/agent/dashboard' },
        { path: 'dashboard', name: 'agent-dashboard', component: AgentDashboardView },
        { path: 'make', name: 'agent-make', component: AgentMakeCardsView },
        { path: 'cards', name: 'agent-cards', component: AgentCardsView },
        { path: 'sub-agents', name: 'agent-sub-agents', component: AgentSubAgentsView },
        { path: 'balance-logs', name: 'agent-balance-logs', component: AgentBalanceLogsView },
        { path: 'account', name: 'agent-account', component: AgentAccountView },
      ],
    },
    { path: '/:pathMatch(.*)*', redirect: '/dashboard' },
  ],
});

router.beforeEach(async (to) => {
  loadingBar.start();
  const store = useAppStore();
  if (!installChecked) {
    try {
      const st = await installApi.get<{ installed: boolean; brand_name?: string }>('/status');
      isSystemInstalled = st.installed;
      if (st.brand_name) store.setBrandName(st.brand_name);
      installChecked = true;
    } catch {
      isSystemInstalled = true;
    }
  }

  if (!isSystemInstalled) {
    if (to.path !== '/install') return '/install';
    return true;
  }
  if (to.path === '/install') return '/login';

  if (to.meta.realm === 'admin') {
    if (!getToken('admin')) return '/login';
    if (!store.admin) {
      const ok = await store.loadAdminSession();
      if (!ok) return '/login';
    }
  } else if (to.meta.realm === 'agent') {
    if (!getToken('agent')) return '/agent/login';
    if (!store.agent) {
      const ok = await store.loadAgentSession();
      if (!ok) return '/agent/login';
    }
  }
  return true;
});

router.afterEach((to) => {
  loadingBar.finish();
  useAppStore().syncTitle(to.path);
});

router.onError(() => {
  loadingBar.error();
});

export default router;

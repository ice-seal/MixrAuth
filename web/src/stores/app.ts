import { defineStore } from 'pinia';
import { ref, computed } from 'vue';
import { adminApi, agentApi, getToken, setToken } from '@/lib/http';
import { syncDiscreteTheme } from '@/ui/toast';

export interface AdminUser {
  id: number;
  username: string;
  role: 'super_admin' | 'admin' | 'viewer';
  last_login_at: number | null;
}

export interface AgentUser {
  id: number;
  username: string;
  nickname: string;
  level: number;
  balance: number;
  max_sub_agents: number;
  expire_at: number | null;
  caps: string[];
  last_login_at?: number | null;
}

export interface AppItem {
  id: number;
  app_id: string;
  name: string;
  status: 'enabled' | 'disabled' | 'maintenance';
  maintenance_msg: string;
  sign_pub: string;
  sign_pub_next: string | null;
  has_standby_key: boolean;
  latest_version: string;
  min_version: string;
  force_update: number;
  update_url: string;
  update_notes: string;
  update_md5: string;
  heartbeat_interval: number;
  allow_multi_login: number;
  max_unbinds: number;
  unbind_deduct_hours: number;
  trial_enabled: number;
  trial_seconds: number;
  frozen_at: number | null;
  vars_version: number;
  integrity_mode: 'off' | 'log' | 'enforce';
  card_count?: number;
  online_count?: number;
  created_at: number;
}

export const useAppStore = defineStore('app', () => {
  const dark = ref(localStorage.getItem('mixrauth_theme') === 'dark');
  const siderCollapsed = ref(localStorage.getItem('mixrauth_sider_collapsed') === '1');
  const admin = ref<AdminUser | null>(null);
  const agent = ref<AgentUser | null>(null);
  const apps = ref<AppItem[]>([]);
  const activeAppId = ref<string>(localStorage.getItem('mixrauth_active_app') || '');
  const siteUrl = ref<string>('');
  const brandName = ref<string>(localStorage.getItem('mixrauth_brand') || 'MixrAuth');
  const refreshTick = ref(0);

  function setSiderCollapsed(val: boolean) {
    siderCollapsed.value = val;
    localStorage.setItem('mixrauth_sider_collapsed', val ? '1' : '0');
  }

  function triggerRefresh() {
    refreshTick.value += 1;
  }

  function syncTitle(path?: string) {
    const p = path ?? window.location.pathname;
    document.title = p.startsWith('/agent') ? `${brandName.value} · 代理端` : brandName.value;
  }

  function setBrandName(name?: string) {
    const clean = (name || '').trim() || 'MixrAuth';
    brandName.value = clean;
    localStorage.setItem('mixrauth_brand', clean);
    syncTitle();
  }
  syncTitle();

  function applyTheme(isDark: boolean) {
    dark.value = isDark;
    document.documentElement.classList.toggle('dark', isDark);
    localStorage.setItem('mixrauth_theme', isDark ? 'dark' : 'light');
    syncDiscreteTheme(isDark);
  }
  applyTheme(dark.value);

  function toggleTheme() {
    applyTheme(!dark.value);
  }

  const activeApp = computed(() => apps.value.find((a) => a.app_id === activeAppId.value) ?? apps.value[0] ?? null);
  const canWrite = computed(() => admin.value?.role === 'super_admin' || admin.value?.role === 'admin');
  const isSuper = computed(() => admin.value?.role === 'super_admin');

  function setActiveApp(appId: string) {
    activeAppId.value = appId;
    localStorage.setItem('mixrauth_active_app', appId);
  }

  async function loadAdminSession() {
    if (!getToken('admin')) return false;
    try {
      admin.value = await adminApi.get<AdminUser>('/me');
      await Promise.all([loadApps(), loadSiteUrl()]);
      return true;
    } catch {
      admin.value = null;
      return false;
    }
  }

  async function loadApps() {
    apps.value = await adminApi.get<AppItem[]>('/apps');
    if (apps.value.length > 0 && !apps.value.some((a) => a.app_id === activeAppId.value)) {
      setActiveApp(apps.value[0]!.app_id);
    }
  }

  async function loadSiteUrl() {
    try {
      const s = await adminApi.get<{ site_url: string; brand_name?: string }>('/settings');
      siteUrl.value = s.site_url || '';
      if (s.brand_name) setBrandName(s.brand_name);
    } catch {
      /* ignore */
    }
  }

  function logoutAdmin() {
    setToken('admin', '');
    admin.value = null;
    apps.value = [];
  }

  async function loadAgentSession() {
    if (!getToken('agent')) return false;
    try {
      agent.value = await agentApi.get<AgentUser>('/me');
      return true;
    } catch {
      agent.value = null;
      return false;
    }
  }

  function logoutAgent() {
    setToken('agent', '');
    agent.value = null;
  }

  return {
    dark,
    toggleTheme,
    siderCollapsed,
    setSiderCollapsed,
    refreshTick,
    triggerRefresh,
    admin,
    agent,
    apps,
    activeAppId,
    activeApp,
    siteUrl,
    brandName,
    setBrandName,
    syncTitle,
    canWrite,
    isSuper,
    setActiveApp,
    loadAdminSession,
    loadApps,
    loadSiteUrl,
    logoutAdmin,
    loadAgentSession,
    logoutAgent,
  };
});

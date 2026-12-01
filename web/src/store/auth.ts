import { router } from '@/router'
import { consoleApi, getConsoleToken, setConsoleToken } from '@/service'
import { local } from '@/utils'
import { useAppStore } from './app'
import { useRouteStore } from './router'
import { useTabStore } from './tab'

interface AuthStatus {
  userInfo: Entity.ConsoleUser | null
  token: string
  sessionLoaded: boolean
}

export const useAuthStore = defineStore('auth-store', {
  state: (): AuthStatus => ({
    userInfo: local.get('userInfo'),
    token: getConsoleToken(),
    sessionLoaded: false,
  }),
  getters: {
    isLogin(state): boolean {
      return Boolean(state.token)
    },
    isAdmin(state): boolean {
      return state.userInfo?.kind === 'admin'
    },
    isAgent(state): boolean {
      return state.userInfo?.kind === 'agent'
    },
    isSuperAdmin(state): boolean {
      return state.userInfo?.role === 'super_admin'
    },
    canWrite(state): boolean {
      return state.userInfo?.role === 'super_admin' || state.userInfo?.role === 'admin'
    },
    permSet(state): Set<string> {
      return new Set(state.userInfo?.permissions ?? [])
    },
    roleLabel(state): string {
      const r = state.userInfo?.role
      if (r === 'super_admin')
        return '超级管理员'
      if (r === 'admin')
        return '管理员'
      if (r === 'viewer')
        return '只读观察者'
      if (r === 'agent')
        return `L${state.userInfo?.agent_profile?.level ?? 1} 代理商`
      return '未登录'
    },
  },
  actions: {
    hasPerm(perm?: Entity.PermissionCode | Entity.PermissionCode[]): boolean {
      if (!perm)
        return true
      if (!this.userInfo)
        return false
      const set = new Set<string>(this.userInfo.permissions ?? [])
      if (Array.isArray(perm)) {
        return perm.some(p => set.has(p))
      }
      return set.has(perm)
    },

    hasAllPerms(perms: Entity.PermissionCode[]): boolean {
      if (!this.userInfo)
        return false
      const set = new Set<string>(this.userInfo.permissions ?? [])
      return perms.every(p => set.has(p))
    },

    async loadSession(): Promise<boolean> {
      const tok = getConsoleToken()
      if (!tok) {
        this.clearAuthStorage()
        return false
      }
      this.token = tok
      try {
        const user = await consoleApi.get<Entity.ConsoleUser>('/auth/me')
        this.userInfo = user
        this.sessionLoaded = true
        local.set('userInfo', user)
        const appStore = useAppStore()
        if (user.brand_name)
          appStore.setBrandName(user.brand_name)
        appStore.setSiteUrl(user.site_url)
        if (user.permissions.includes('apps:read')) {
          await appStore.loadApps()
        }
        else {
          appStore.clearAppContext()
        }
        const tabStore = useTabStore()
        tabStore.pruneTabsByPermissions(perm => this.hasPerm(perm))
        return true
      }
      catch {
        this.clearAuthStorage()
        return false
      }
    },

    async login(payload: {
      username: string
      password: string
      account_type?: 'auto' | 'admin' | 'agent'
      captcha_id?: string
      captcha_code?: string
    }) {
      const data = await consoleApi.publicPost<{ token: string, user: Entity.ConsoleUser }>('/auth/login', payload)
      await this.applyLoginResult(data.token, data.user)
      return data.user
    },

    async applyLoginResult(token: string, user: Entity.ConsoleUser) {
      setConsoleToken(token)
      local.set('userInfo', user)
      this.token = token
      this.userInfo = user
      this.sessionLoaded = true

      const appStore = useAppStore()
      if (user.brand_name)
        appStore.setBrandName(user.brand_name)
      appStore.setSiteUrl(user.site_url)
      if (user.permissions.includes('apps:read')) {
        await appStore.loadApps()
      }
      else {
        appStore.clearAppContext()
      }

      const tabStore = useTabStore()
      tabStore.clearAllTabs()

      const routeStore = useRouteStore()
      routeStore.resetRouteStore()
      await routeStore.initAuthRoute()
    },

    syncAgentBalance(balance: number) {
      if (this.userInfo?.agent_profile) {
        this.userInfo.agent_profile.balance = balance
        local.set('userInfo', this.userInfo)
      }
    },

    clearAuthStorage() {
      setConsoleToken('')
      local.remove('userInfo')
      this.token = ''
      this.userInfo = null
      this.sessionLoaded = false
    },

    async logout(redirectToCurrent = false) {
      const route = unref(router.currentRoute)
      this.clearAuthStorage()
      const routeStore = useRouteStore()
      routeStore.resetRouteStore()
      const tabStore = useTabStore()
      tabStore.clearAllTabs()
      const appStore = useAppStore()
      appStore.clearAppContext()

      await router.replace({
        name: 'login',
        query: redirectToCurrent && route.fullPath && route.fullPath !== '/login'
          ? { redirect: route.fullPath }
          : undefined,
      })
    },
  },
})

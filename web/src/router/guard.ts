import type { Router } from 'vue-router'
import { getConsoleToken, installApi } from '@/service'
import { useAppStore, useAuthStore, useRouteStore, useTabStore } from '@/store'

let installChecked = false
let isSystemInstalled = true

export function markSystemInstalled() {
  installChecked = true
  isSystemInstalled = true
}

export function setupRouterGuard(router: Router) {
  const appStore = useAppStore()
  const authStore = useAuthStore()
  const routeStore = useRouteStore()
  const tabStore = useTabStore()

  router.beforeEach(async (to, _from, next) => {
    if (to.meta.href) {
      window.open(to.meta.href as string)
      next(false)
      return
    }
    if (appStore.showProgress)
      window.$loadingBar?.start()

    // 1. 首次启动检测是否已完成安装初始化
    if (!installChecked) {
      try {
        const st = await installApi.get<{ installed: boolean, brand_name?: string }>('/status')
        isSystemInstalled = st.installed
        if (st.brand_name)
          appStore.setBrandName(st.brand_name)
        installChecked = true
      }
      catch {
        isSystemInstalled = true
      }
    }

    if (!isSystemInstalled) {
      if (to.path !== '/install')
        return next({ path: '/install', replace: true })
      return next()
    }
    if (to.path === '/install') {
      return next({ path: '/login', replace: true })
    }

    const isLogin = Boolean(getConsoleToken())

    // 2. 根路径重定向
    if (to.name === 'root') {
      return next({ path: isLogin ? (import.meta.env.VITE_HOME_PATH || '/dashboard') : '/login', replace: true })
    }

    // 3. 登录页处理
    if (to.name === 'login') {
      if (isLogin) {
        if (!authStore.sessionLoaded) {
          const ok = await authStore.loadSession()
          if (!ok)
            return next()
        }
        if (!routeStore.isInitAuthRoute) {
          await routeStore.initAuthRoute()
        }
        return next({ path: import.meta.env.VITE_HOME_PATH || '/dashboard', replace: true })
      }
      return next()
    }

    // 4. 非登录页必须有有效令牌
    if (!isLogin) {
      const redirect = to.path && to.path !== '/' && to.name !== 'not-found' && to.name !== 'not-found-catchall' ? to.fullPath : undefined
      return next({ path: '/login', query: redirect ? { redirect } : undefined })
    }

    // 5. 刷新后先恢复服务端最新 Principal 权限，再按权限初始化动态路由
    if (!authStore.sessionLoaded) {
      const ok = await authStore.loadSession()
      if (!ok) {
        return next({ path: '/login', query: { redirect: to.fullPath } })
      }
    }

    if (!routeStore.isInitAuthRoute) {
      await routeStore.initAuthRoute()
      if (to.name === 'not-found' || to.name === 'not-found-catchall') {
        const resolved = router.resolve(to.fullPath)
        if (resolved.name && resolved.name !== 'not-found' && resolved.name !== 'not-found-catchall') {
          return next({ path: to.fullPath, replace: true, query: to.query, hash: to.hash })
        }
        // 已登录但无权访问目标路径 -> 回到首页
        return next({ path: import.meta.env.VITE_HOME_PATH || '/dashboard', replace: true })
      }
    }

    next()
  })

  router.beforeResolve((to) => {
    routeStore.setActiveMenu((to.meta.activeMenu as string) ?? to.fullPath)
    if (!to.meta.withoutTab) {
      tabStore.addTab(to)
      tabStore.setCurrentTab(to.fullPath)
    }
  })

  router.afterEach((to) => {
    const pageTitle = to.meta.title ? `${to.meta.title} · ${appStore.brandName}` : appStore.brandName
    document.title = pageTitle
    if (appStore.showProgress)
      window.$loadingBar?.finish()
  })

  router.onError(() => {
    if (appStore.showProgress)
      window.$loadingBar?.error()
  })
}

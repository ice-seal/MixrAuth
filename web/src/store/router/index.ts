import type { MenuOption } from 'naive-ui'
import { router } from '@/router'
import { staticRoutes } from '@/router/routes.static'
import { createMenus, createRoutes, generateCacheRoutes } from './helper'

interface RoutesStatus {
  isInitAuthRoute: boolean
  menus: MenuOption[]
  rowRoutes: AppRoute.RowRoute[]
  activeMenu: string | null
  cacheRoutes: string[]
}

export const useRouteStore = defineStore('route-store', {
  state: (): RoutesStatus => ({
    isInitAuthRoute: false,
    activeMenu: null,
    menus: [],
    rowRoutes: [],
    cacheRoutes: [],
  }),
  actions: {
    resetRouteStore() {
      this.resetRoutes()
      this.$reset()
    },
    resetRoutes() {
      if (router.hasRoute('appRoot'))
        router.removeRoute('appRoot')
    },
    setActiveMenu(key: string) {
      this.activeMenu = key
    },
    async initAuthRoute() {
      this.isInitAuthRoute = false
      this.resetRoutes()
      const rowRoutes = staticRoutes
      this.rowRoutes = rowRoutes

      const routes = createRoutes(rowRoutes)
      router.addRoute(routes)
      this.menus = markRaw(createMenus(rowRoutes)) as any
      this.cacheRoutes = generateCacheRoutes(rowRoutes)
      this.isInitAuthRoute = true
    },
  },
})

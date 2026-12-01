import type { MenuOption } from 'naive-ui'
import type { RouteRecordRaw } from 'vue-router'
import { clone, min, omit, pick } from 'radash'
import { RouterLink } from 'vue-router'
import { usePermission } from '@/hooks'
import Layout from '@/layouts/index.vue'
import { $t, arrayToTree, renderIcon } from '@/utils'

const metaFields: AppRoute.MetaKeys[] = [
  'title',
  'icon',
  'requiresAuth',
  'roles',
  'permissions',
  'keepAlive',
  'hide',
  'order',
  'href',
  'activeMenu',
  'withoutTab',
  'pinTab',
  'menuType',
]

function standardizedRoutes(route: AppRoute.RowRoute[]) {
  return clone(route).map((i) => {
    const r = omit(i, metaFields)
    Reflect.set(r, 'meta', pick(i, metaFields))
    return r
  }) as AppRoute.Route[]
}

export function createRoutes(routes: AppRoute.RowRoute[]) {
  const { canAccessRoute } = usePermission()

  let resultRouter = standardizedRoutes(routes)
  resultRouter = resultRouter.filter(i => canAccessRoute(i.meta))

  const modules = import.meta.glob('@/views/**/*.vue')
  resultRouter = resultRouter.map((item: AppRoute.Route) => {
    if (item.componentPath && !item.redirect)
      item.component = modules[`/src/views${item.componentPath}`]
    return item
  })

  resultRouter = arrayToTree(resultRouter) as AppRoute.Route[]

  const appRootRoute: RouteRecordRaw = {
    path: '/appRoot',
    name: 'appRoot',
    redirect: import.meta.env.VITE_HOME_PATH || '/dashboard',
    component: Layout,
    meta: {
      title: '控制台',
      icon: 'icon-park-outline:home',
    },
    children: [],
  }

  setRedirect(resultRouter)
  appRootRoute.children = resultRouter as unknown as RouteRecordRaw[]
  return appRootRoute
}

export function generateCacheRoutes(routes: AppRoute.RowRoute[]) {
  return routes.filter(i => i.keepAlive).map(i => i.name)
}

function setRedirect(routes: AppRoute.Route[]) {
  routes.forEach((route) => {
    if (route.children) {
      if (!route.redirect) {
        const visibleChilds = route.children.filter(child => !child.meta.hide)
        let target = visibleChilds[0]
        const orderChilds = visibleChilds.filter(child => child.meta.order)
        if (orderChilds.length > 0)
          target = min(orderChilds, i => i.meta.order!) as AppRoute.Route
        if (target)
          route.redirect = target.path
      }
      setRedirect(route.children)
    }
  })
}

export function createMenus(userRoutes: AppRoute.RowRoute[]) {
  const resultMenus = standardizedRoutes(userRoutes)
  const visibleMenus = resultMenus.filter(route => !route.meta.hide)
  return arrayToTree(transformAuthRoutesToMenus(visibleMenus))
}

function transformAuthRoutesToMenus(userRoutes: AppRoute.Route[]) {
  const { canAccessRoute } = usePermission()
  return userRoutes
    .filter(i => canAccessRoute(i.meta))
    .sort((a, b) => (a.meta?.order ?? 999) - (b.meta?.order ?? 999))
    .map((item) => {
      const target: MenuOption = {
        id: item.id,
        pid: item.pid,
        label:
          !item.meta.menuType || item.meta.menuType === 'page'
            ? () =>
                h(
                  RouterLink,
                  { to: { path: item.path } },
                  { default: () => $t(`route.${String(item.name)}`, item.meta.title) },
                )
            : () => $t(`route.${String(item.name)}`, item.meta.title),
        key: item.path,
        icon: item.meta.icon ? renderIcon(item.meta.icon) : undefined,
      }
      return target
    })
}

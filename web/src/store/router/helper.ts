import type { MenuOption } from 'naive-ui'
import type { RouteRecordRaw } from 'vue-router'
import { clone, min, omit, pick } from 'radash'
import { RouterLink } from 'vue-router'
import { usePermission } from '@/hooks'
import Layout from '@/layouts/index.vue'
import { useAuthStore } from '@/store/auth'
import { $t, arrayToTree, renderIcon } from '@/utils'

const metaFields: AppRoute.MetaKeys[] = [
  'title',
  'icon',
  'group',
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
      icon: 'lucide:home',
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

function toMenuOption(item: AppRoute.Route, labelOverride?: string): MenuOption {
  const labelText = labelOverride || $t(`route.${String(item.name)}`, item.meta.title)
  return {
    id: item.id,
    pid: item.pid,
    label:
      !item.meta.menuType || item.meta.menuType === 'page'
        ? () =>
            h(
              RouterLink,
              { to: { path: item.path } },
              { default: () => labelText },
            )
        : () => labelText,
    key: item.path,
    icon: item.meta.icon ? renderIcon(item.meta.icon) : undefined,
  }
}

export function createMenus(userRoutes: AppRoute.RowRoute[]): MenuOption[] {
  const { canAccessRoute } = usePermission()
  const authStore = useAuthStore()
  const resultMenus = standardizedRoutes(userRoutes).filter(i => canAccessRoute(i.meta))

  // 代理身份：归入单一「代理工作台」分组，并把「账号与安全」纳入侧栏方便快捷改密
  if (authStore.isAgent) {
    const agentOrder = ['/dashboard', '/make-cards', '/agents', '/sessions', '/balance-logs', '/user-center']
    const items = resultMenus
      .filter(r => agentOrder.includes(r.path))
      .sort((a, b) => agentOrder.indexOf(a.path) - agentOrder.indexOf(b.path))
      .map(item => toMenuOption(item, item.path === '/dashboard' ? '工作台概览' : undefined))
    if (items.length === 0)
      return []
    return [
      {
        type: 'group',
        label: '代理工作台',
        key: 'grp-channel',
        children: items,
      },
    ]
  }

  // 管理员 / 观察者身份：保持「应用工作区」与「平台管理」双分组结构
  const visible = resultMenus
    .filter(r => !r.meta.hide)
    .sort((a, b) => (a.meta?.order ?? 999) - (b.meta?.order ?? 999))

  const workspaceItems = visible.filter(r => r.meta.group === 'workspace').map(r => toMenuOption(r))
  const platformItems = visible.filter(r => r.meta.group !== 'workspace').map(r => toMenuOption(r))

  const groups: MenuOption[] = []
  if (workspaceItems.length > 0) {
    groups.push({
      type: 'group',
      label: '应用工作区',
      key: 'grp-workspace',
      children: workspaceItems,
    })
  }
  if (platformItems.length > 0) {
    groups.push({
      type: 'group',
      label: '平台管理',
      key: 'grp-platform',
      children: platformItems,
    })
  }
  return groups
}

import type { RouteRecordRaw } from 'vue-router'

/**
 * 固定公共路由（安装向导、单入口登录、旧代理路径兼容跳转、404）。
 */
export const routes: RouteRecordRaw[] = [
  {
    path: '/',
    name: 'root',
    children: [],
  },
  {
    path: '/install',
    name: 'install',
    component: () => import('@/views/build-in/install/index.vue'),
    meta: {
      title: '初始化安装',
      requiresAuth: false,
      withoutTab: true,
    },
  },
  {
    path: '/login',
    name: 'login',
    component: () => import('@/views/build-in/login/index.vue'),
    meta: {
      title: '登录控制台',
      requiresAuth: false,
      withoutTab: true,
    },
  },
  // 旧代理路径重定向至统一路由
  { path: '/agent/login', redirect: '/login' },
  { path: '/agent', redirect: '/dashboard' },
  { path: '/agent/dashboard', redirect: '/dashboard' },
  { path: '/agent/make', redirect: '/make-cards' },
  { path: '/agent/cards', redirect: '/agents' },
  { path: '/agent/sub-agents', redirect: '/agents' },
  { path: '/agent/balance-logs', redirect: '/balance-logs' },
  { path: '/agent/account', redirect: '/user-center' },
  {
    path: '/not-found',
    name: 'not-found',
    component: () => import('@/views/build-in/not-found/index.vue'),
    meta: {
      title: '页面不存在',
      icon: 'icon-park-outline:ghost',
      requiresAuth: false,
      withoutTab: true,
    },
  },
  {
    path: '/:pathMatch(.*)*',
    name: 'not-found-catchall',
    component: () => import('@/views/build-in/not-found/index.vue'),
    meta: {
      title: '页面不存在',
      icon: 'icon-park-outline:ghost',
      requiresAuth: false,
      withoutTab: true,
    },
  },
]

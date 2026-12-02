import type { Component } from 'vue'
import {
  Boxes,
  Cloud,
  Ghost,
  Home,
  KeyRound,
  LayoutDashboard,
  Megaphone,
  PlusCircle,
  Radio,
  ScrollText,
  Settings,
  Shield,
  ShieldCheck,
  Tags,
  User,
  UserCog,
  Users,
  Wallet,
} from 'lucide-vue-next'
import { NIcon } from 'naive-ui'

/**
 * 全量本地静态打包的 Lucide 细线条图标映射（零外网请求，全站视觉统一 1.5px 线性美学）。
 */
const STATIC_ICONS: Record<string, Component> = {
  // 语义化键名
  'lucide:dashboard': LayoutDashboard,
  'lucide:make-cards': PlusCircle,
  'lucide:agents': Users,
  'lucide:cards': KeyRound,
  'lucide:card-types': Tags,
  'lucide:sessions': Radio,
  'lucide:balance-logs': Wallet,
  'lucide:logs': ScrollText,
  'lucide:apps': Boxes,
  'lucide:announcements': Megaphone,
  'lucide:cloud': Cloud,
  'lucide:security': ShieldCheck,
  'lucide:admins': UserCog,
  'lucide:settings': Settings,
  'lucide:user': User,
  'lucide:shield': Shield,
  'lucide:ghost': Ghost,
  'lucide:home': Home,

  // 兼容旧标签缓存中的 icon-park-outline 键名
  'icon-park-outline:dashboard-one': LayoutDashboard,
  'icon-park-outline:add-one': PlusCircle,
  'icon-park-outline:every-user': Users,
  'icon-park-outline:key-one': KeyRound,
  'icon-park-outline:tag-one': Tags,
  'icon-park-outline:online-meeting': Radio,
  'icon-park-outline:wallet': Wallet,
  'icon-park-outline:application-two': Boxes,
  'icon-park-outline:cloud-storage': Cloud,
  'icon-park-outline:shield': ShieldCheck,
  'icon-park-outline:people-safe-one': UserCog,
  'icon-park-outline:setting-two': Settings,
  'icon-park-outline:user': User,
  'icon-park-outline:ghost': Ghost,
  'icon-park-outline:home': Home,
}

export function resolveIconComponent(icon?: string): Component | undefined {
  if (!icon)
    return undefined
  return STATIC_ICONS[icon] ?? Home
}

export function renderIcon(icon?: string, props?: import('naive-ui').IconProps) {
  if (!icon)
    return

  return () => createIcon(icon, { size: 17, ...props })
}

export function createIcon(icon?: string, props?: import('naive-ui').IconProps) {
  if (!icon)
    return

  const Comp = resolveIconComponent(icon)
  if (!Comp)
    return
  return h(NIcon, { size: 17, ...props }, { default: () => h(Comp) })
}

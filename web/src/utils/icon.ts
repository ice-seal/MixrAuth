import type { Component } from 'vue'
import { NIcon } from 'naive-ui'
import IconAddOne from '~icons/icon-park-outline/add-one'
import IconApplicationTwo from '~icons/icon-park-outline/application-two'
import IconCloudStorage from '~icons/icon-park-outline/cloud-storage'
import IconDashboardOne from '~icons/icon-park-outline/dashboard-one'
import IconEveryUser from '~icons/icon-park-outline/every-user'
import IconGhost from '~icons/icon-park-outline/ghost'
import IconHome from '~icons/icon-park-outline/home'
import IconKeyOne from '~icons/icon-park-outline/key-one'
import IconOnlineMeeting from '~icons/icon-park-outline/online-meeting'
import IconPeopleSafeOne from '~icons/icon-park-outline/people-safe-one'
import IconSettingTwo from '~icons/icon-park-outline/setting-two'
import IconShield from '~icons/icon-park-outline/shield'
import IconTagOne from '~icons/icon-park-outline/tag-one'
import IconUser from '~icons/icon-park-outline/user'
import IconWallet from '~icons/icon-park-outline/wallet'

/**
 * 全量本地静态打包的路由与菜单图标表，彻底脱离外网 api.iconify.design 运行时请求。
 */
const STATIC_ICONS: Record<string, Component> = {
  'icon-park-outline:dashboard-one': IconDashboardOne,
  'icon-park-outline:add-one': IconAddOne,
  'icon-park-outline:every-user': IconEveryUser,
  'icon-park-outline:key-one': IconKeyOne,
  'icon-park-outline:tag-one': IconTagOne,
  'icon-park-outline:online-meeting': IconOnlineMeeting,
  'icon-park-outline:wallet': IconWallet,
  'icon-park-outline:application-two': IconApplicationTwo,
  'icon-park-outline:cloud-storage': IconCloudStorage,
  'icon-park-outline:shield': IconShield,
  'icon-park-outline:people-safe-one': IconPeopleSafeOne,
  'icon-park-outline:setting-two': IconSettingTwo,
  'icon-park-outline:user': IconUser,
  'icon-park-outline:ghost': IconGhost,
  'icon-park-outline:home': IconHome,
}

export function resolveIconComponent(icon?: string): Component | undefined {
  if (!icon)
    return undefined
  return STATIC_ICONS[icon] ?? IconHome
}

export function renderIcon(icon?: string, props?: import('naive-ui').IconProps) {
  if (!icon)
    return

  return () => createIcon(icon, props)
}

export function createIcon(icon?: string, props?: import('naive-ui').IconProps) {
  if (!icon)
    return

  const Comp = resolveIconComponent(icon)
  if (!Comp)
    return
  return h(NIcon, props, { default: () => h(Comp) })
}

import type { RouteLocationNormalized } from 'vue-router'
import { router } from '@/router'

export interface TabRecord {
  fullPath: string
  path: string
  name?: string
  meta: {
    title?: string
    icon?: string
    pinTab?: boolean
    withoutTab?: boolean
    keepAlive?: boolean
    permissions?: Entity.PermissionCode[]
  }
}

interface TabState {
  pinTabs: TabRecord[]
  tabs: TabRecord[]
  currentTabPath: string
}

function toTabRecord(route: RouteLocationNormalized): TabRecord {
  return {
    fullPath: route.fullPath,
    path: route.path,
    name: route.name ? String(route.name) : undefined,
    meta: {
      title: route.meta.title ? String(route.meta.title) : undefined,
      icon: route.meta.icon ? String(route.meta.icon) : undefined,
      pinTab: Boolean(route.meta.pinTab),
      withoutTab: Boolean(route.meta.withoutTab),
      keepAlive: Boolean(route.meta.keepAlive),
      permissions: Array.isArray(route.meta.permissions)
        ? [...(route.meta.permissions as Entity.PermissionCode[])]
        : undefined,
    },
  }
}

export const useTabStore = defineStore('tab-store', {
  state: (): TabState => {
    return {
      pinTabs: [],
      tabs: [],
      currentTabPath: '',
    }
  },
  getters: {
    allTabs: state => [...state.pinTabs, ...state.tabs],
  },
  actions: {
    addTab(route: RouteLocationNormalized) {
      if (route.meta.withoutTab)
        return

      if (this.hasExistTab(route.fullPath))
        return

      const rec = toTabRecord(route)
      if (rec.meta.pinTab)
        this.pinTabs.push(rec)
      else
        this.tabs.push(rec)
    },
    async closeTab(fullPath: string) {
      const tabsLength = this.tabs.length
      if (this.tabs.length > 1) {
        const index = this.getTabIndex(fullPath)
        const isLast = index + 1 === tabsLength
        if (this.currentTabPath === fullPath && !isLast && index >= 0) {
          router.push(this.tabs[index + 1].fullPath)
        }
        else if (this.currentTabPath === fullPath && isLast && index > 0) {
          router.push(this.tabs[index - 1].fullPath)
        }
      }
      this.tabs = this.tabs.filter(item => item.fullPath !== fullPath)
      if (tabsLength - 1 <= 0 && this.currentTabPath === fullPath) {
        router.push(this.pinTabs[0]?.fullPath || '/')
      }
    },

    closeOtherTabs(fullPath: string) {
      const index = this.getTabIndex(fullPath)
      this.tabs = index >= 0 ? this.tabs.filter((_item, i) => i === index) : []
      if (!this.hasExistTab(this.currentTabPath)) {
        router.push(fullPath || this.pinTabs[0]?.fullPath || '/')
      }
    },
    closeLeftTabs(fullPath: string) {
      const index = this.getTabIndex(fullPath)
      if (index > 0)
        this.tabs = this.tabs.filter((_item, i) => i >= index)
      if (!this.hasExistTab(this.currentTabPath)) {
        router.push(fullPath || this.pinTabs[0]?.fullPath || '/')
      }
    },
    closeRightTabs(fullPath: string) {
      const index = this.getTabIndex(fullPath)
      if (index >= 0)
        this.tabs = this.tabs.filter((_item, i) => i <= index)
      if (!this.hasExistTab(this.currentTabPath)) {
        router.push(fullPath || this.pinTabs[0]?.fullPath || '/')
      }
    },
    clearAllTabs() {
      this.tabs.length = 0
      this.pinTabs.length = 0
      this.currentTabPath = ''
    },
    closeAllTabs() {
      this.tabs.length = 0
      router.push(this.pinTabs[0]?.fullPath || '/')
    },

    pruneTabsByPermissions(hasPerm: (perm?: Entity.PermissionCode | Entity.PermissionCode[]) => boolean) {
      const keep = (item: TabRecord) => !item.meta?.permissions?.length || hasPerm(item.meta.permissions)
      this.pinTabs = this.pinTabs.filter(keep)
      this.tabs = this.tabs.filter(keep)
    },

    hasExistTab(fullPath: string) {
      const _tabs = [...this.tabs, ...this.pinTabs]
      return _tabs.some(item => item.fullPath === fullPath)
    },
    setCurrentTab(fullPath: string) {
      this.currentTabPath = fullPath
    },
    getTabIndex(fullPath: string) {
      return this.tabs.findIndex(item => item.fullPath === fullPath)
    },
    modifyTab(fullPath: string, modifyFn: (route: TabRecord) => void) {
      const index = this.getTabIndex(fullPath)
      if (index >= 0)
        modifyFn(this.tabs[index])
    },
  },
  persist: {
    storage: sessionStorage,
  },
})

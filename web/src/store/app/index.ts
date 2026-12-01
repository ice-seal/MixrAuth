import type { GlobalThemeOverrides } from 'naive-ui'
import type { ProLayoutMode } from 'pro-naive-ui'
import { colord } from 'colord'
import { set } from 'radash'
import { consoleApi } from '@/service'
import { local, setLocale } from '@/utils'
import themeConfig from './theme.json'

export type TransitionAnimation = '' | 'fade-slide' | 'fade-bottom' | 'fade-scale' | 'zoom-fade' | 'zoom-out' | 'fade'

export interface AppItem {
  app_id: string
  name: string
  status: string
  latest_version: string
  min_version: string
  heartbeat_interval: number
  sign_pub: string
  [key: string]: any
}

const { VITE_DEFAULT_LANG, VITE_COPYRIGHT_INFO, VITE_APP_NAME } = import.meta.env

const docEle = ref(document.documentElement)
const { isFullscreen, toggle } = useFullscreen(docEle)
const { system, store } = useColorMode({ emitAuto: true })
const isMobile = useMediaQuery('(max-width: 768px)')

export const useAppStore = defineStore('app-store', {
  state: () => ({
    brandName: VITE_APP_NAME || 'MixrAuth',
    footerText: VITE_COPYRIGHT_INFO || 'MixrAuth · 软件授权与云验证控制台',
    lang: (VITE_DEFAULT_LANG || 'zhCN') as App.lang,
    theme: JSON.parse(JSON.stringify(themeConfig)) as GlobalThemeOverrides,
    primaryColor: themeConfig.common.primaryColor,
    collapsed: false,
    grayMode: false,
    colorWeak: false,
    loadFlag: true,
    showLogo: true,
    showTabs: true,
    showFooter: false,
    showProgress: true,
    showBreadcrumb: true,
    showBreadcrumbIcon: true,
    showWatermark: false,
    showSetting: false,
    transitionAnimation: 'fade-slide' as TransitionAnimation,
    layoutMode: 'vertical' as ProLayoutMode,
    /** 管理员当前选中的应用列表与上下文（不持久化到外观设置） */
    apps: [] as AppItem[],
    currentAppId: local.get('currentAppId') || '',
    siteUrl: '',
  }),
  getters: {
    storeColorMode() {
      return store.value
    },
    colorMode() {
      return store.value === 'auto' ? system.value : store.value
    },
    dark(): boolean {
      return (store.value === 'auto' ? system.value : store.value) === 'dark'
    },
    fullScreen() {
      return isFullscreen.value
    },
    isMobile() {
      return isMobile.value
    },
    activeAppId(state): string {
      return state.currentAppId
    },
    currentApp(state): AppItem | undefined {
      return state.apps.find(a => a.app_id === state.currentAppId) ?? state.apps[0]
    },
    activeApp(state): AppItem | undefined {
      return state.apps.find(a => a.app_id === state.currentAppId) ?? state.apps[0]
    },
  },
  actions: {
    selectApp(id: string) {
      this.setCurrentAppId(id)
    },
    setBrandName(name?: string) {
      if (name && name.trim()) {
        this.brandName = name.trim()
      }
    },
    setSiteUrl(url?: string) {
      this.siteUrl = (url ?? '').trim()
    },
    clearAppContext() {
      this.apps = []
      this.setCurrentAppId('')
    },
    async loadApps() {
      try {
        const list = await consoleApi.get<AppItem[]>('/apps')
        this.apps = list
        if (list.length === 0) {
          this.setCurrentAppId('')
        }
        else if (!list.some(a => a.app_id === this.currentAppId)) {
          this.setCurrentAppId(list[0].app_id)
        }
      }
      catch {
        // 无 apps:read 权限（如代理商）静默忽略并清理残留应用上下文
        this.clearAppContext()
      }
    },
    setCurrentAppId(id: string) {
      this.currentAppId = id
      if (id)
        local.set('currentAppId', id)
      else
        local.remove('currentAppId')
    },
    resetAlltheme() {
      this.theme = JSON.parse(JSON.stringify(themeConfig))
      this.primaryColor = themeConfig.common.primaryColor
      this.collapsed = false
      this.grayMode = false
      this.colorWeak = false
      docEle.value.classList.remove('gray-mode', 'color-weak')
      this.loadFlag = true
      this.showLogo = true
      this.showTabs = true
      this.showFooter = false
      this.showBreadcrumb = true
      this.showBreadcrumbIcon = true
      this.showWatermark = false
      this.transitionAnimation = 'fade-slide'
      this.layoutMode = 'vertical'
      this.setPrimaryColor(this.primaryColor)
    },
    setAppLang(lang: App.lang) {
      setLocale(lang)
      local.set('lang', lang)
      this.lang = lang
    },
    setPrimaryColor(color: string) {
      const brightenColor = colord(color).lighten(0.05).toHex()
      const darkenColor = colord(color).darken(0.05).toHex()
      set(this.theme, 'common.primaryColor', color)
      set(this.theme, 'common.primaryColorHover', brightenColor)
      set(this.theme, 'common.primaryColorPressed', darkenColor)
      set(this.theme, 'common.primaryColorSuppl', brightenColor)
      set(this.theme, 'common.infoColor', color)
      set(this.theme, 'common.infoColorHover', brightenColor)
      set(this.theme, 'common.infoColorPressed', darkenColor)
      set(this.theme, 'common.infoColorSuppl', brightenColor)
      document.documentElement.style.setProperty('--yq-primary', color)
      document.documentElement.style.setProperty('--yq-primary-hover', brightenColor)
    },
    setColorMode(mode: 'light' | 'dark' | 'auto') {
      store.value = mode
    },
    toggleCollapse() {
      this.collapsed = !this.collapsed
    },
    toggleFullScreen() {
      toggle()
    },
    async reloadPage(delay = 350) {
      this.loadFlag = false
      await nextTick()
      if (delay) {
        setTimeout(() => {
          this.loadFlag = true
        }, delay)
      }
      else {
        this.loadFlag = true
      }
    },
    toggleColorWeak() {
      docEle.value.classList.toggle('color-weak')
      this.colorWeak = docEle.value.classList.contains('color-weak')
    },
    toggleGrayMode() {
      docEle.value.classList.toggle('gray-mode')
      this.grayMode = docEle.value.classList.contains('gray-mode')
    },
  },
  persist: {
    storage: localStorage,
    pick: [
      'lang',
      'primaryColor',
      'collapsed',
      'showLogo',
      'showTabs',
      'showFooter',
      'showProgress',
      'showBreadcrumb',
      'showBreadcrumbIcon',
      'showWatermark',
      'transitionAnimation',
      'layoutMode',
    ],
  },
})

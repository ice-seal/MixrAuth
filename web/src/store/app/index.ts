import type { GlobalThemeOverrides } from 'naive-ui'
import type { ProLayoutMode } from 'pro-naive-ui'
import { consoleApi } from '@/service'
import { buildYingqingTheme, DEFAULT_LIGHT_PRIMARY, syncYingqingCssVars } from '@/theme/yingqing'
import { local, setLocale } from '@/utils'

export type TransitionAnimation = '' | 'fade-slide' | 'fade-bottom' | 'fade-scale' | 'zoom-fade' | 'zoom-out' | 'fade'

export interface AppItem {
  app_id: string
  name: string
  status: string
  latest_version: string
  min_version: string
  heartbeat_interval: number
  sign_pub: string
  frozen_at?: number | null
  [key: string]: any
}

const { VITE_DEFAULT_LANG, VITE_COPYRIGHT_INFO, VITE_APP_NAME } = import.meta.env

const docEle = ref(document.documentElement)
const { isFullscreen, toggle } = useFullscreen(docEle)
const { system, store } = useColorMode({ emitAuto: true })
const isMobile = useMediaQuery('(max-width: 768px)')

const UI_MIGRATION_KEY = 'mixrauth_yingqing_shell_v2'

export const useAppStore = defineStore('app-store', {
  state: () => ({
    brandName: VITE_APP_NAME || 'MixrAuth',
    footerText: VITE_COPYRIGHT_INFO || 'MixrAuth · 软件授权与云验证控制台',
    lang: (VITE_DEFAULT_LANG || 'zhCN') as App.lang,
    primaryColor: DEFAULT_LIGHT_PRIMARY,
    collapsed: false,
    grayMode: false,
    colorWeak: false,
    loadFlag: true,
    showLogo: true,
    showTabs: false,
    showFooter: false,
    showProgress: true,
    showBreadcrumb: true,
    showBreadcrumbIcon: false,
    showWatermark: false,
    showSetting: false,
    transitionAnimation: 'fade' as TransitionAnimation,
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
    theme(state): GlobalThemeOverrides {
      const isDark = (store.value === 'auto' ? system.value : store.value) === 'dark'
      return buildYingqingTheme(isDark, state.primaryColor)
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
    /** 升级到宋韵影青精简壳层后一次性将旧默认多标签配置归位，后续仍完全尊重用户自定义 */
    applyShellDefaultsOnce() {
      try {
        if (!localStorage.getItem(UI_MIGRATION_KEY)) {
          this.showTabs = false
          this.showBreadcrumbIcon = false
          this.primaryColor = DEFAULT_LIGHT_PRIMARY
          this.layoutMode = 'vertical'
          this.transitionAnimation = 'fade'
          localStorage.setItem(UI_MIGRATION_KEY, '1')
        }
      }
      catch {
        // 忽略受限存储环境
      }
      syncYingqingCssVars(this.dark, this.primaryColor)
    },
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
      this.primaryColor = DEFAULT_LIGHT_PRIMARY
      this.collapsed = false
      this.grayMode = false
      this.colorWeak = false
      docEle.value.classList.remove('gray-mode', 'color-weak')
      this.loadFlag = true
      this.showLogo = true
      this.showTabs = false
      this.showFooter = false
      this.showBreadcrumb = true
      this.showBreadcrumbIcon = false
      this.showWatermark = false
      this.transitionAnimation = 'fade'
      this.layoutMode = 'vertical'
      syncYingqingCssVars(this.dark, this.primaryColor)
    },
    setAppLang(lang: App.lang) {
      setLocale(lang)
      local.set('lang', lang)
      this.lang = lang
    },
    setPrimaryColor(color: string) {
      this.primaryColor = color || DEFAULT_LIGHT_PRIMARY
      syncYingqingCssVars(this.dark, this.primaryColor)
    },
    setColorMode(mode: 'light' | 'dark' | 'auto') {
      store.value = mode
      syncYingqingCssVars(this.dark, this.primaryColor)
    },
    toggleColorMode() {
      this.setColorMode(this.dark ? 'light' : 'dark')
    },
    toggleCollapse() {
      this.collapsed = !this.collapsed
    },
    toggleFullScreen() {
      toggle()
    },
    async reloadPage(delay = 220) {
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

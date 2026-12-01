import type { App } from 'vue'
import { createI18n } from 'vue-i18n'
import zhCN from '../../locales/zh_CN.json'

const DEFAULT_LANG = 'zhCN'

export const i18n = createI18n({
  legacy: false,
  locale: DEFAULT_LANG,
  fallbackLocale: DEFAULT_LANG,
  messages: {
    zhCN,
  },
  fallbackWarn: false,
})

export function install(app: App) {
  app.use(i18n)
}

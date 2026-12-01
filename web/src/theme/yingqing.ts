import type { GlobalThemeOverrides } from 'naive-ui'
import { colord } from 'colord'

export const FONT_SANS
  = '"PingFang SC", "HarmonyOS Sans SC", "Hiragino Sans GB", "Microsoft YaHei", -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif'
export const FONT_MONO
  = '"JetBrains Mono Variable", "JetBrains Mono", "Cascadia Code", Consolas, ui-monospace, SFMono-Regular, monospace'

export const DEFAULT_LIGHT_PRIMARY = '#2B7A8C'
export const DEFAULT_DARK_PRIMARY = '#5BB8C9'

/**
 * 宋韵影青（亮色）— 完整 Naive UI 组件级克制美学与 28/34/40px 几何规范
 */
export const YINGQING_LIGHT: GlobalThemeOverrides = {
  common: {
    fontFamily: FONT_SANS,
    fontFamilyMono: FONT_MONO,
    fontSize: '14px',
    fontSizeMini: '12px',
    fontSizeTiny: '12px',
    fontSizeSmall: '13px',
    fontSizeMedium: '14px',
    fontSizeLarge: '15px',
    fontSizeHuge: '16px',
    fontWeightStrong: '600',
    lineHeight: '1.55',
    heightTiny: '22px',
    heightSmall: '28px',
    heightMedium: '34px',
    heightLarge: '40px',
    borderRadius: '4px',
    borderRadiusSmall: '3px',
    primaryColor: '#2B7A8C',
    primaryColorHover: '#3A8E9F',
    primaryColorPressed: '#216372',
    primaryColorSuppl: '#4B9EAD',
    infoColor: '#2B7A8C',
    infoColorHover: '#3A8E9F',
    infoColorPressed: '#216372',
    infoColorSuppl: '#4B9EAD',
    successColor: '#18A058',
    successColorHover: '#36AD6A',
    successColorPressed: '#0C7A43',
    successColorSuppl: '#36AD6A',
    warningColor: '#D97706',
    warningColorHover: '#E68A1E',
    warningColorPressed: '#B45309',
    warningColorSuppl: '#E68A1E',
    errorColor: '#D03050',
    errorColorHover: '#DE576D',
    errorColorPressed: '#AB1F3F',
    errorColorSuppl: '#DE576D',
    bodyColor: '#F5F7F8',
    cardColor: '#FFFFFF',
    modalColor: '#FFFFFF',
    popoverColor: '#FFFFFF',
    tableColor: '#FFFFFF',
    tableHeaderColor: '#F7FAFB',
    tableColorHover: '#F3F8F9',
    tableColorStriped: '#FAFDFD',
    borderColor: '#E5ECEF',
    dividerColor: '#ECF1F3',
    textColorBase: '#1F2933',
    textColor1: '#1F2933',
    textColor2: '#4B5563',
    textColor3: '#8795A1',
    hoverColor: '#F1F6F8',
  },
  Layout: {
    color: '#F5F7F8',
    siderColor: '#FFFFFF',
    siderBorderColor: '#E5ECEF',
    headerColor: '#FFFFFF',
    headerBorderColor: '#E5ECEF',
  },
  Menu: {
    borderRadius: '6px',
    itemHeight: '38px',
    fontSize: '14px',
    groupTextColor: '#8795A1',
    itemTextColor: '#4B5563',
    itemIconColor: '#7B8A97',
    itemTextColorHover: '#1F2933',
    itemIconColorHover: '#2B7A8C',
    itemColorHover: '#F2F7F8',
    itemColorActive: 'rgba(43, 122, 140, 0.10)',
    itemColorActiveHover: 'rgba(43, 122, 140, 0.14)',
    itemColorActiveCollapsed: 'rgba(43, 122, 140, 0.10)',
    itemTextColorActive: '#2B7A8C',
    itemTextColorActiveHover: '#2B7A8C',
    itemIconColorActive: '#2B7A8C',
    itemIconColorActiveHover: '#2B7A8C',
  },
  Card: {
    borderRadius: '8px',
    borderColor: '#E5ECEF',
    color: '#FFFFFF',
    colorEmbedded: '#F7FAFB',
    actionColor: '#FAFCFD',
    titleFontSizeSmall: '14px',
    titleFontSizeMedium: '15px',
    titleFontWeight: '600',
    paddingSmall: '14px 16px',
    paddingMedium: '16px 20px',
    paddingLarge: '20px 24px',
  },
  DataTable: {
    borderRadius: '8px',
    borderColor: '#E5ECEF',
    thColor: '#F7FAFB',
    thTextColor: '#5B6874',
    thFontWeight: '500',
    thPaddingSmall: '8px 12px',
    thPaddingMedium: '10px 14px',
    tdPaddingSmall: '8px 12px',
    tdPaddingMedium: '11px 14px',
    tdColorHover: '#F3F8F9',
  },
  Drawer: {
    bodyPadding: '16px 20px',
    headerPadding: '14px 20px',
    footerPadding: '12px 20px',
  },
  Modal: {
    borderRadius: '8px',
  },
  Dialog: {
    borderRadius: '8px',
  },
  Tag: {
    borderRadius: '5px',
    heightTiny: '20px',
    heightSmall: '24px',
    heightMedium: '26px',
    fontSizeTiny: '11.5px',
    fontSizeSmall: '12px',
    padding: '0 8px',
  },
  Tabs: {
    tabFontSizeMedium: '14px',
    tabFontWeightActive: '600',
    barColor: '#2B7A8C',
    tabTextColorActiveLine: '#2B7A8C',
    tabTextColorHoverLine: '#2B7A8C',
    tabPaddingMediumLine: '10px 0',
    tabGapMediumLine: '28px',
  },
  LoadingBar: {
    colorLoading: '#2B7A8C',
    height: '2px',
  },
  Tooltip: {
    color: '#FFFFFF',
    textColor: '#1F2933',
    borderRadius: '6px',
    padding: '7px 11px',
    boxShadow: '0 4px 16px rgba(15, 33, 40, 0.12), 0 0 0 1px #DCE6EA',
  },
}

/**
 * 月映影青（暗色）— 贴合 Naive UI 官方 darkTheme (#101014 / #18181C) + 月映影青 (#5BB8C9)
 */
export const YINGQING_DARK: GlobalThemeOverrides = {
  common: {
    fontFamily: FONT_SANS,
    fontFamilyMono: FONT_MONO,
    fontSize: '14px',
    fontSizeMini: '12px',
    fontSizeTiny: '12px',
    fontSizeSmall: '13px',
    fontSizeMedium: '14px',
    fontSizeLarge: '15px',
    fontSizeHuge: '16px',
    fontWeightStrong: '600',
    lineHeight: '1.55',
    heightTiny: '22px',
    heightSmall: '28px',
    heightMedium: '34px',
    heightLarge: '40px',
    borderRadius: '4px',
    borderRadiusSmall: '3px',
    primaryColor: '#5BB8C9',
    primaryColorHover: '#70C7D6',
    primaryColorPressed: '#45A0B1',
    primaryColorSuppl: '#3E8E9E',
    infoColor: '#5BB8C9',
    infoColorHover: '#70C7D6',
    infoColorPressed: '#45A0B1',
    infoColorSuppl: '#3E8E9E',
    successColor: '#63E2B7',
    successColorHover: '#7FE7C4',
    successColorPressed: '#5ACEA7',
    successColorSuppl: '#63E2B7',
    warningColor: '#F2C97D',
    warningColorHover: '#F5D599',
    warningColorPressed: '#E6C260',
    warningColorSuppl: '#F2C97D',
    errorColor: '#E88080',
    errorColorHover: '#E98B8B',
    errorColorPressed: '#E57272',
    errorColorSuppl: '#E88080',
    bodyColor: '#101014',
    cardColor: '#18181C',
    modalColor: '#1E1E24',
    popoverColor: '#1E1E24',
    tableColor: '#18181C',
    tableHeaderColor: '#1E1E24',
    tableColorHover: 'rgba(255, 255, 255, 0.04)',
    borderColor: 'rgba(255, 255, 255, 0.09)',
    dividerColor: 'rgba(255, 255, 255, 0.08)',
  },
  Layout: {
    color: '#101014',
    siderColor: '#151519',
    siderBorderColor: 'rgba(255, 255, 255, 0.08)',
    headerColor: '#151519',
    headerBorderColor: 'rgba(255, 255, 255, 0.08)',
  },
  Menu: {
    borderRadius: '6px',
    itemHeight: '38px',
    fontSize: '14px',
    itemColorActive: 'rgba(91, 184, 201, 0.14)',
    itemColorActiveHover: 'rgba(91, 184, 201, 0.18)',
    itemColorActiveCollapsed: 'rgba(91, 184, 201, 0.14)',
    itemTextColorActive: '#5BB8C9',
    itemTextColorActiveHover: '#70C7D6',
    itemIconColorActive: '#5BB8C9',
    itemIconColorActiveHover: '#70C7D6',
  },
  Card: {
    borderRadius: '8px',
    borderColor: 'rgba(255, 255, 255, 0.09)',
    color: '#18181C',
    colorEmbedded: '#131317',
    actionColor: '#141418',
    titleFontSizeSmall: '14px',
    titleFontSizeMedium: '15px',
    titleFontWeight: '600',
    paddingSmall: '14px 16px',
    paddingMedium: '16px 20px',
    paddingLarge: '20px 24px',
  },
  DataTable: {
    borderRadius: '8px',
    borderColor: 'rgba(255, 255, 255, 0.09)',
    thColor: '#1E1E24',
    thFontWeight: '500',
    thPaddingSmall: '8px 12px',
    thPaddingMedium: '10px 14px',
    tdPaddingSmall: '8px 12px',
    tdPaddingMedium: '11px 14px',
  },
  Drawer: {
    bodyPadding: '16px 20px',
    headerPadding: '14px 20px',
    footerPadding: '12px 20px',
  },
  Modal: {
    borderRadius: '8px',
  },
  Dialog: {
    borderRadius: '8px',
  },
  Tag: {
    borderRadius: '5px',
    heightTiny: '20px',
    heightSmall: '24px',
    heightMedium: '26px',
    fontSizeTiny: '11.5px',
    fontSizeSmall: '12px',
    padding: '0 8px',
  },
  Tabs: {
    tabFontSizeMedium: '14px',
    tabFontWeightActive: '600',
    barColor: '#5BB8C9',
    tabTextColorActiveLine: '#5BB8C9',
    tabTextColorHoverLine: '#70C7D6',
    tabPaddingMediumLine: '10px 0',
    tabGapMediumLine: '28px',
  },
  LoadingBar: {
    colorLoading: '#5BB8C9',
    height: '2px',
  },
  Tooltip: {
    color: '#252830',
    textColor: 'rgba(255, 255, 255, 0.92)',
    borderRadius: '6px',
    padding: '7px 11px',
    boxShadow: '0 6px 20px rgba(0, 0, 0, 0.45), 0 0 0 1px rgba(255, 255, 255, 0.14)',
  },
}

function isDefaultPrimary(color?: string): boolean {
  if (!color)
    return true
  return color.trim().toUpperCase() === DEFAULT_LIGHT_PRIMARY
}

/**
 * 构建当前明暗模式对应的完整宋韵影青主题，并支持用户在外观设置中微调主色。
 */
export function buildYingqingTheme(dark: boolean, customPrimary?: string): GlobalThemeOverrides {
  const base = JSON.parse(JSON.stringify(dark ? YINGQING_DARK : YINGQING_LIGHT)) as GlobalThemeOverrides
  if (isDefaultPrimary(customPrimary))
    return base

  const c = colord(customPrimary!)
  const primary = c.toHex()
  const hover = c.lighten(0.06).toHex()
  const pressed = c.darken(0.06).toHex()
  const wash = c.alpha(dark ? 0.14 : 0.10).toRgbString()
  const washHover = c.alpha(dark ? 0.18 : 0.14).toRgbString()

  if (base.common) {
    base.common.primaryColor = primary
    base.common.primaryColorHover = hover
    base.common.primaryColorPressed = pressed
    base.common.primaryColorSuppl = hover
    base.common.infoColor = primary
    base.common.infoColorHover = hover
    base.common.infoColorPressed = pressed
    base.common.infoColorSuppl = hover
  }
  if (base.Menu) {
    base.Menu.itemColorActive = wash
    base.Menu.itemColorActiveHover = washHover
    base.Menu.itemColorActiveCollapsed = wash
    base.Menu.itemTextColorActive = primary
    base.Menu.itemTextColorActiveHover = hover
    base.Menu.itemIconColorActive = primary
    base.Menu.itemIconColorActiveHover = hover
    base.Menu.itemIconColorHover = primary
  }
  if (base.Tabs) {
    base.Tabs.barColor = primary
    base.Tabs.tabTextColorActiveLine = primary
    base.Tabs.tabTextColorHoverLine = hover
  }
  if (base.LoadingBar) {
    base.LoadingBar.colorLoading = primary
  }
  return base
}

/** 同步 CSS 变量 --yq-primary*，保证原生自定义容器与 Naive UI 色彩完全一致 */
export function syncYingqingCssVars(dark: boolean, customPrimary?: string) {
  const root = document.documentElement
  if (isDefaultPrimary(customPrimary)) {
    root.style.removeProperty('--yq-primary')
    root.style.removeProperty('--yq-primary-hover')
    root.style.removeProperty('--yq-primary-wash')
    root.style.removeProperty('--yq-primary-border')
    return
  }
  const c = colord(customPrimary!)
  root.style.setProperty('--yq-primary', c.toHex())
  root.style.setProperty('--yq-primary-hover', c.lighten(0.06).toHex())
  root.style.setProperty('--yq-primary-wash', c.alpha(dark ? 0.14 : 0.09).toRgbString())
  root.style.setProperty('--yq-primary-border', c.alpha(dark ? 0.28 : 0.22).toRgbString())
}

export type NaiveTagType = 'default' | 'primary' | 'info' | 'success' | 'warning' | 'error'

export const CARD_STATUS_TAG: Record<string, { label: string, type: NaiveTagType }> = {
  active: { label: '使用中', type: 'success' },
  unused: { label: '未使用', type: 'info' },
  frozen: { label: '已冻结', type: 'warning' },
  banned: { label: '已封禁', type: 'error' },
  expired: { label: '已到期', type: 'default' },
}

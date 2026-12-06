import type { GlobalThemeOverrides } from 'naive-ui'
import { colord } from 'colord'

export const FONT_SANS
  = '-apple-system, BlinkMacSystemFont, "SF Pro Text", "SF Pro Display", "PingFang SC", "Hiragino Sans GB", "Microsoft YaHei", "Helvetica Neue", sans-serif'
export const FONT_MONO
  = '"SF Mono", "JetBrains Mono Variable", "JetBrains Mono", ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace'

/** Apple HIG System Blue（默认主强调色，明暗双态自适应） */
export const DEFAULT_LIGHT_PRIMARY = '#007AFF'
export const DEFAULT_DARK_PRIMARY = '#0A84FF'

/**
 * Apple SwiftUI 亮色主题（macOS / iPadOS HIG）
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
    lineHeight: '1.5',
    heightTiny: '24px',
    heightSmall: '30px',
    heightMedium: '34px',
    heightLarge: '42px',
    borderRadius: '9px',
    borderRadiusSmall: '7px',
    primaryColor: '#007AFF',
    primaryColorHover: '#1A88FF',
    primaryColorPressed: '#0062CC',
    primaryColorSuppl: '#3395FF',
    infoColor: '#007AFF',
    infoColorHover: '#1A88FF',
    infoColorPressed: '#0062CC',
    infoColorSuppl: '#3395FF',
    successColor: '#28CD41',
    successColorHover: '#34D54C',
    successColorPressed: '#1EB334',
    successColorSuppl: '#34C759',
    warningColor: '#FF9500',
    warningColorHover: '#FFA324',
    warningColorPressed: '#E08200',
    warningColorSuppl: '#FFA324',
    errorColor: '#FF3B30',
    errorColorHover: '#FF544A',
    errorColorPressed: '#D70015',
    errorColorSuppl: '#FF544A',
    bodyColor: '#F2F2F7',
    cardColor: '#FFFFFF',
    modalColor: '#FFFFFF',
    popoverColor: '#FFFFFF',
    tableColor: '#FFFFFF',
    tableHeaderColor: '#FAFAFC',
    tableColorHover: 'rgba(0, 0, 0, 0.028)',
    tableColorStriped: '#FAFAFC',
    borderColor: 'rgba(60, 60, 67, 0.14)',
    dividerColor: 'rgba(60, 60, 67, 0.10)',
    textColorBase: '#1D1D1F',
    textColor1: '#1D1D1F',
    textColor2: '#6E6E73',
    textColor3: '#8E8E93',
    hoverColor: 'rgba(0, 0, 0, 0.04)',
    inputColor: 'rgba(120, 120, 128, 0.08)',
    inputColorDisabled: 'rgba(120, 120, 128, 0.05)',
  },
  Layout: {
    color: '#F2F2F7',
    siderColor: 'rgba(246, 246, 249, 0.84)',
    siderBorderColor: 'rgba(60, 60, 67, 0.12)',
    headerColor: 'rgba(255, 255, 255, 0.82)',
    headerBorderColor: 'rgba(60, 60, 67, 0.12)',
  },
  Menu: {
    borderRadius: '8px',
    itemHeight: '36px',
    fontSize: '13.5px',
    groupTextColor: '#8E8E93',
    itemTextColor: '#1D1D1F',
    itemIconColor: '#6E6E73',
    itemTextColorHover: '#1D1D1F',
    itemIconColorHover: '#007AFF',
    itemColorHover: 'rgba(0, 0, 0, 0.045)',
    itemColorActive: 'rgba(0, 122, 255, 0.11)',
    itemColorActiveHover: 'rgba(0, 122, 255, 0.15)',
    itemColorActiveCollapsed: 'rgba(0, 122, 255, 0.11)',
    itemTextColorActive: '#007AFF',
    itemTextColorActiveHover: '#007AFF',
    itemIconColorActive: '#007AFF',
    itemIconColorActiveHover: '#007AFF',
  },
  Card: {
    borderRadius: '14px',
    borderColor: 'rgba(60, 60, 67, 0.09)',
    color: '#FFFFFF',
    colorEmbedded: '#F7F7FA',
    actionColor: '#FAFAFC',
    titleFontSizeSmall: '14.5px',
    titleFontSizeMedium: '15.5px',
    titleFontWeight: '600',
    paddingSmall: '14px 16px',
    paddingMedium: '16px 20px',
    paddingLarge: '20px 24px',
  },
  Button: {
    borderRadiusTiny: '7px',
    borderRadiusSmall: '8px',
    borderRadiusMedium: '9px',
    borderRadiusLarge: '11px',
    fontWeight: '500',
    fontWeightStrong: '600',
    colorSecondary: 'rgba(120, 120, 128, 0.11)',
    colorSecondaryHover: 'rgba(120, 120, 128, 0.17)',
    colorSecondaryPressed: 'rgba(120, 120, 128, 0.22)',
    colorSecondaryPrimary: 'rgba(0, 122, 255, 0.11)',
    colorSecondaryHoverPrimary: 'rgba(0, 122, 255, 0.16)',
    colorSecondaryPressedPrimary: 'rgba(0, 122, 255, 0.22)',
  },
  Input: {
    borderRadius: '9px',
    color: 'rgba(120, 120, 128, 0.08)',
    colorFocus: '#FFFFFF',
    border: '1px solid transparent',
    borderHover: '1px solid rgba(60, 60, 67, 0.18)',
    borderFocus: '1px solid #007AFF',
    boxShadowFocus: '0 0 0 3px rgba(0, 122, 255, 0.14)',
  },
  Select: {
    peers: {
      InternalSelection: {
        borderRadius: '9px',
        color: 'rgba(120, 120, 128, 0.08)',
        colorActive: '#FFFFFF',
        border: '1px solid transparent',
        borderHover: '1px solid rgba(60, 60, 67, 0.18)',
        borderActive: '1px solid #007AFF',
        borderFocus: '1px solid #007AFF',
        boxShadowActive: '0 0 0 3px rgba(0, 122, 255, 0.14)',
        boxShadowFocus: '0 0 0 3px rgba(0, 122, 255, 0.14)',
      },
      InternalSelectMenu: {
        borderRadius: '12px',
      },
    },
  },
  Switch: {
    railColorActive: '#34C759',
    railColor: 'rgba(120, 120, 128, 0.22)',
    boxShadowFocus: '0 0 0 2px rgba(52, 199, 89, 0.25)',
  },
  DataTable: {
    borderRadius: '14px',
    borderColor: 'rgba(60, 60, 67, 0.09)',
    thColor: '#FAFAFC',
    thTextColor: '#6E6E73',
    thFontWeight: '600',
    thPaddingSmall: '9px 14px',
    thPaddingMedium: '10px 14px',
    tdPaddingSmall: '9px 14px',
    tdPaddingMedium: '11px 14px',
    tdColorHover: 'rgba(0, 0, 0, 0.028)',
  },
  Drawer: {
    bodyPadding: '18px 20px',
    headerPadding: '14px 20px',
    footerPadding: '12px 20px',
    color: 'rgba(255, 255, 255, 0.90)',
  },
  Modal: {
    borderRadius: '16px',
    boxShadow: '0 24px 60px rgba(0, 0, 0, 0.16), 0 0 0 0.5px rgba(0, 0, 0, 0.08)',
  },
  Dialog: {
    borderRadius: '16px',
    boxShadow: '0 24px 60px rgba(0, 0, 0, 0.16), 0 0 0 0.5px rgba(0, 0, 0, 0.08)',
  },
  Dropdown: {
    borderRadius: '12px',
    optionBorderRadius: '7px',
    padding: '5px',
    boxShadow: '0 12px 32px rgba(0, 0, 0, 0.12), 0 0 0 0.5px rgba(0, 0, 0, 0.07)',
  },
  Tag: {
    borderRadius: '999px',
    heightTiny: '20px',
    heightSmall: '23px',
    heightMedium: '26px',
    fontSizeTiny: '11.5px',
    fontSizeSmall: '12px',
    padding: '0 9px',
    colorInfo: 'rgba(0, 122, 255, 0.11)',
    textColorInfo: '#007AFF',
    colorPrimary: 'rgba(0, 122, 255, 0.11)',
    textColorPrimary: '#007AFF',
    colorSuccess: 'rgba(52, 199, 89, 0.14)',
    textColorSuccess: '#1B8A2D',
    colorWarning: 'rgba(255, 149, 0, 0.14)',
    textColorWarning: '#C46F00',
    colorError: 'rgba(255, 59, 48, 0.13)',
    textColorError: '#D70015',
  },
  Tabs: {
    tabFontSizeMedium: '13.5px',
    tabFontWeightActive: '600',
    barColor: '#007AFF',
    tabTextColorActiveLine: '#007AFF',
    tabTextColorHoverLine: '#007AFF',
    tabPaddingMediumLine: '10px 0',
    tabGapMediumLine: '24px',
    colorSegment: 'rgba(118, 118, 128, 0.12)',
    tabColorSegment: '#FFFFFF',
    tabBorderRadius: '7px',
  },
  Alert: {
    borderRadius: '12px',
  },
  Descriptions: {
    borderRadius: '12px',
    thColor: '#FAFAFC',
  },
  LoadingBar: {
    colorLoading: '#007AFF',
    height: '2px',
  },
  Tooltip: {
    color: 'rgba(29, 29, 31, 0.92)',
    textColor: '#FFFFFF',
    borderRadius: '8px',
    padding: '6px 11px',
    boxShadow: '0 8px 24px rgba(0, 0, 0, 0.18)',
  },
}

/**
 * Apple SwiftUI 暗色主题（macOS Sequoia / iPadOS Dark Mode）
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
    lineHeight: '1.5',
    heightTiny: '24px',
    heightSmall: '30px',
    heightMedium: '34px',
    heightLarge: '42px',
    borderRadius: '9px',
    borderRadiusSmall: '7px',
    primaryColor: '#0A84FF',
    primaryColorHover: '#409CFF',
    primaryColorPressed: '#0070E0',
    primaryColorSuppl: '#409CFF',
    infoColor: '#0A84FF',
    infoColorHover: '#409CFF',
    infoColorPressed: '#0070E0',
    infoColorSuppl: '#409CFF',
    successColor: '#30D158',
    successColorHover: '#4CE06F',
    successColorPressed: '#25B84A',
    successColorSuppl: '#30D158',
    warningColor: '#FF9F0A',
    warningColorHover: '#FFB340',
    warningColorPressed: '#E08800',
    warningColorSuppl: '#FF9F0A',
    errorColor: '#FF453A',
    errorColorHover: '#FF6961',
    errorColorPressed: '#D72B22',
    errorColorSuppl: '#FF453A',
    bodyColor: '#121214',
    cardColor: '#1C1C1E',
    modalColor: '#242426',
    popoverColor: '#2C2C2E',
    tableColor: '#1C1C1E',
    tableHeaderColor: '#232326',
    tableColorHover: 'rgba(255, 255, 255, 0.045)',
    borderColor: 'rgba(255, 255, 255, 0.10)',
    dividerColor: 'rgba(255, 255, 255, 0.08)',
    textColorBase: '#F5F5F7',
    textColor1: '#F5F5F7',
    textColor2: '#A1A1A6',
    textColor3: '#8E8E93',
    hoverColor: 'rgba(255, 255, 255, 0.055)',
    inputColor: 'rgba(120, 120, 128, 0.20)',
    inputColorDisabled: 'rgba(120, 120, 128, 0.12)',
  },
  Layout: {
    color: '#121214',
    siderColor: 'rgba(28, 28, 30, 0.84)',
    siderBorderColor: 'rgba(255, 255, 255, 0.09)',
    headerColor: 'rgba(28, 28, 30, 0.78)',
    headerBorderColor: 'rgba(255, 255, 255, 0.09)',
  },
  Menu: {
    borderRadius: '8px',
    itemHeight: '36px',
    fontSize: '13.5px',
    groupTextColor: '#8E8E93',
    itemTextColor: '#E5E5EA',
    itemIconColor: '#A1A1A6',
    itemTextColorHover: '#FFFFFF',
    itemIconColorHover: '#0A84FF',
    itemColorHover: 'rgba(255, 255, 255, 0.06)',
    itemColorActive: 'rgba(10, 132, 255, 0.20)',
    itemColorActiveHover: 'rgba(10, 132, 255, 0.26)',
    itemColorActiveCollapsed: 'rgba(10, 132, 255, 0.20)',
    itemTextColorActive: '#409CFF',
    itemTextColorActiveHover: '#66B2FF',
    itemIconColorActive: '#409CFF',
    itemIconColorActiveHover: '#66B2FF',
  },
  Card: {
    borderRadius: '14px',
    borderColor: 'rgba(255, 255, 255, 0.09)',
    color: '#1C1C1E',
    colorEmbedded: '#171719',
    actionColor: '#18181B',
    titleFontSizeSmall: '14.5px',
    titleFontSizeMedium: '15.5px',
    titleFontWeight: '600',
    paddingSmall: '14px 16px',
    paddingMedium: '16px 20px',
    paddingLarge: '20px 24px',
  },
  Button: {
    borderRadiusTiny: '7px',
    borderRadiusSmall: '8px',
    borderRadiusMedium: '9px',
    borderRadiusLarge: '11px',
    fontWeight: '500',
    fontWeightStrong: '600',
    colorSecondary: 'rgba(120, 120, 128, 0.24)',
    colorSecondaryHover: 'rgba(120, 120, 128, 0.34)',
    colorSecondaryPressed: 'rgba(120, 120, 128, 0.42)',
    colorSecondaryPrimary: 'rgba(10, 132, 255, 0.20)',
    colorSecondaryHoverPrimary: 'rgba(10, 132, 255, 0.28)',
    colorSecondaryPressedPrimary: 'rgba(10, 132, 255, 0.36)',
  },
  Input: {
    borderRadius: '9px',
    color: 'rgba(120, 120, 128, 0.20)',
    colorFocus: '#2C2C2E',
    border: '1px solid transparent',
    borderHover: '1px solid rgba(255, 255, 255, 0.16)',
    borderFocus: '1px solid #0A84FF',
    boxShadowFocus: '0 0 0 3px rgba(10, 132, 255, 0.25)',
  },
  Select: {
    peers: {
      InternalSelection: {
        borderRadius: '9px',
        color: 'rgba(120, 120, 128, 0.20)',
        colorActive: '#2C2C2E',
        border: '1px solid transparent',
        borderHover: '1px solid rgba(255, 255, 255, 0.16)',
        borderActive: '1px solid #0A84FF',
        borderFocus: '1px solid #0A84FF',
        boxShadowActive: '0 0 0 3px rgba(10, 132, 255, 0.25)',
        boxShadowFocus: '0 0 0 3px rgba(10, 132, 255, 0.25)',
      },
      InternalSelectMenu: {
        borderRadius: '12px',
      },
    },
  },
  Switch: {
    railColorActive: '#30D158',
    railColor: 'rgba(120, 120, 128, 0.36)',
    boxShadowFocus: '0 0 0 2px rgba(48, 209, 88, 0.30)',
  },
  DataTable: {
    borderRadius: '14px',
    borderColor: 'rgba(255, 255, 255, 0.09)',
    thColor: '#232326',
    thTextColor: '#A1A1A6',
    thFontWeight: '600',
    thPaddingSmall: '9px 14px',
    thPaddingMedium: '10px 14px',
    tdPaddingSmall: '9px 14px',
    tdPaddingMedium: '11px 14px',
  },
  Drawer: {
    bodyPadding: '18px 20px',
    headerPadding: '14px 20px',
    footerPadding: '12px 20px',
    color: 'rgba(36, 36, 38, 0.92)',
  },
  Modal: {
    borderRadius: '16px',
    boxShadow: '0 28px 70px rgba(0, 0, 0, 0.55), 0 0 0 0.5px rgba(255, 255, 255, 0.12)',
  },
  Dialog: {
    borderRadius: '16px',
    boxShadow: '0 28px 70px rgba(0, 0, 0, 0.55), 0 0 0 0.5px rgba(255, 255, 255, 0.12)',
  },
  Dropdown: {
    borderRadius: '12px',
    optionBorderRadius: '7px',
    padding: '5px',
    boxShadow: '0 16px 40px rgba(0, 0, 0, 0.50), 0 0 0 0.5px rgba(255, 255, 255, 0.14)',
  },
  Tag: {
    borderRadius: '999px',
    heightTiny: '20px',
    heightSmall: '23px',
    heightMedium: '26px',
    fontSizeTiny: '11.5px',
    fontSizeSmall: '12px',
    padding: '0 9px',
    colorInfo: 'rgba(10, 132, 255, 0.20)',
    textColorInfo: '#409CFF',
    colorPrimary: 'rgba(10, 132, 255, 0.20)',
    textColorPrimary: '#409CFF',
    colorSuccess: 'rgba(48, 209, 88, 0.18)',
    textColorSuccess: '#32D74B',
    colorWarning: 'rgba(255, 159, 10, 0.18)',
    textColorWarning: '#FFB340',
    colorError: 'rgba(255, 69, 58, 0.18)',
    textColorError: '#FF6961',
  },
  Tabs: {
    tabFontSizeMedium: '13.5px',
    tabFontWeightActive: '600',
    barColor: '#0A84FF',
    tabTextColorActiveLine: '#409CFF',
    tabTextColorHoverLine: '#66B2FF',
    tabPaddingMediumLine: '10px 0',
    tabGapMediumLine: '24px',
    colorSegment: 'rgba(118, 118, 128, 0.24)',
    tabColorSegment: '#3A3A3C',
    tabBorderRadius: '7px',
  },
  Alert: {
    borderRadius: '12px',
  },
  Descriptions: {
    borderRadius: '12px',
    thColor: '#232326',
  },
  LoadingBar: {
    colorLoading: '#0A84FF',
    height: '2px',
  },
  Tooltip: {
    color: 'rgba(44, 44, 46, 0.96)',
    textColor: '#F5F5F7',
    borderRadius: '8px',
    padding: '6px 11px',
    boxShadow: '0 8px 24px rgba(0, 0, 0, 0.45), 0 0 0 0.5px rgba(255, 255, 255, 0.14)',
  },
}

function isDefaultPrimary(color?: string): boolean {
  if (!color)
    return true
  const hex = color.trim().toUpperCase()
  return hex === DEFAULT_LIGHT_PRIMARY || hex === DEFAULT_DARK_PRIMARY
}

/**
 * 构建当前明暗模式对应的完整 Apple SwiftUI 主题，并支持在外观设置中自定义主强调色。
 */
export function buildYingqingTheme(dark: boolean, customPrimary?: string): GlobalThemeOverrides {
  const base = JSON.parse(JSON.stringify(dark ? YINGQING_DARK : YINGQING_LIGHT)) as GlobalThemeOverrides
  if (isDefaultPrimary(customPrimary))
    return base

  const c = colord(customPrimary!)
  const primary = c.toHex()
  const hover = c.lighten(0.06).toHex()
  const pressed = c.darken(0.06).toHex()
  const wash = c.alpha(dark ? 0.20 : 0.11).toRgbString()
  const washHover = c.alpha(dark ? 0.28 : 0.16).toRgbString()
  const focusRing = `0 0 0 3px ${c.alpha(dark ? 0.25 : 0.14).toRgbString()}`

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
  if (base.Input) {
    base.Input.borderFocus = `1px solid ${primary}`
    base.Input.boxShadowFocus = focusRing
  }
  if (base.Tag) {
    base.Tag.colorInfo = wash
    base.Tag.textColorInfo = primary
    base.Tag.colorPrimary = wash
    base.Tag.textColorPrimary = primary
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

/** 同步 CSS 变量 --yq-primary*，保证自定义组件与 Naive UI 色彩一致 */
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
  root.style.setProperty('--yq-primary-wash', c.alpha(dark ? 0.20 : 0.11).toRgbString())
  root.style.setProperty('--yq-primary-border', c.alpha(dark ? 0.34 : 0.24).toRgbString())
}

export type NaiveTagType = 'default' | 'primary' | 'info' | 'success' | 'warning' | 'error'

export const CARD_STATUS_TAG: Record<string, { label: string, type: NaiveTagType }> = {
  active: { label: '使用中', type: 'success' },
  unused: { label: '未使用', type: 'info' },
  frozen: { label: '已冻结', type: 'warning' },
  banned: { label: '已封禁', type: 'error' },
  expired: { label: '已到期', type: 'default' },
}

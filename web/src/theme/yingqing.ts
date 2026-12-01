export type NaiveTagType = 'default' | 'primary' | 'info' | 'success' | 'warning' | 'error'

export const CARD_STATUS_TAG: Record<string, { label: string, type: NaiveTagType }> = {
  active: { label: '使用中', type: 'success' },
  unused: { label: '未使用', type: 'info' },
  frozen: { label: '已冻结', type: 'warning' },
  banned: { label: '已封禁', type: 'error' },
  expired: { label: '已到期', type: 'default' },
}

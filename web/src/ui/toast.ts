/**
 * 统一提示与确认弹窗桥接层（直接复用 Nova-admin 的 NaiveProvider window.$message / window.$dialog）。
 */
export const notify = {
  success: (msg: string) => window.$message?.success(msg, { duration: 2600 }),
  error: (msg: string) => window.$message?.error(msg, { duration: 4200 }),
  info: (msg: string) => window.$message?.info(msg, { duration: 2800 }),
  warning: (msg: string) => window.$message?.warning(msg, { duration: 3500 }),
}

export function confirmAction(opts: {
  title: string
  message: string
  confirmText?: string
  danger?: boolean
}): Promise<boolean> {
  return new Promise((resolve) => {
    if (!window.$dialog) {
      resolve(window.confirm(`${opts.title}\n\n${opts.message}`))
      return
    }
    let settled = false
    const done = (ok: boolean) => {
      if (settled)
        return
      settled = true
      resolve(ok)
    }
    const fn = opts.danger ? window.$dialog.error : window.$dialog.warning
    fn({
      title: opts.title,
      content: opts.message,
      positiveText: opts.confirmText ?? '确认',
      negativeText: '取消',
      style: { width: '420px' },
      onPositiveClick: () => done(true),
      onNegativeClick: () => done(false),
      onClose: () => done(false),
      onMaskClick: () => done(false),
      onEsc: () => done(false),
    })
  })
}

import type { App, Directive } from 'vue'
import { usePermission } from '@/hooks'

export function install(app: App) {
  const { hasPermission } = usePermission()

  function updatePermission(el: HTMLElement, permission?: Entity.PermissionCode | Entity.PermissionCode[]) {
    if (!permission)
      return
    if (el.dataset.origDisplay === undefined)
      el.dataset.origDisplay = el.style.display
    el.style.display = hasPermission(permission) ? el.dataset.origDisplay : 'none'
  }

  const permissionDirective: Directive<HTMLElement, Entity.PermissionCode | Entity.PermissionCode[]> = {
    mounted(el, binding) {
      updatePermission(el, binding.value)
    },
    updated(el, binding) {
      updatePermission(el, binding.value)
    },
  }
  app.directive('permission', permissionDirective)
}

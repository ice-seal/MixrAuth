import type { App, Directive } from 'vue'
import { usePermission } from '@/hooks'

export function install(app: App) {
  const { hasPermission } = usePermission()

  function updatePermission(el: HTMLElement, permission: Entity.PermissionCode | Entity.PermissionCode[]) {
    if (!permission)
      return
    if (!hasPermission(permission))
      el.parentElement?.removeChild(el)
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

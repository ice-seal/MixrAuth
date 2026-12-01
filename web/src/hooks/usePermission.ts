import { useAuthStore } from '@/store'

/**
 * 统一权限校验 Hook：
 * - hasPermission(perm): 校验细粒度权限码（如 'cards:generate'、['apps:write']）
 * - hasRole(role): 校验身份角色（如 'super_admin'、'agent'）
 */
export function usePermission() {
  const authStore = useAuthStore()

  function hasPermission(permission?: Entity.PermissionCode | Entity.PermissionCode[] | string | string[]): boolean {
    if (!permission)
      return true
    if (!authStore.userInfo)
      return false
    const set = new Set<string>(authStore.userInfo.permissions ?? [])
    if (Array.isArray(permission)) {
      if (permission.length === 0)
        return true
      return permission.some(code => set.has(code))
    }
    return set.has(permission)
  }

  function hasRole(roles?: Entity.RoleType | Entity.RoleType[]): boolean {
    if (!roles)
      return true
    if (!authStore.userInfo)
      return false
    if (Array.isArray(roles)) {
      if (roles.length === 0)
        return true
      return roles.includes(authStore.userInfo.role)
    }
    return authStore.userInfo.role === roles
  }

  function canAccessRoute(meta?: { permissions?: Entity.PermissionCode[], roles?: Entity.RoleType[] }): boolean {
    if (!meta)
      return true
    return hasPermission(meta.permissions) && hasRole(meta.roles)
  }

  return {
    hasPermission,
    hasRole,
    canAccessRoute,
  }
}

declare namespace Entity {
  type RoleType = 'super_admin' | 'admin' | 'viewer' | 'agent'

  type PermissionCode =
    | 'dashboard:view'
    | 'apps:read'
    | 'apps:write'
    | 'apps:delete'
    | 'card_types:read'
    | 'card_types:write'
    | 'cards:read'
    | 'cards:generate'
    | 'cards:make'
    | 'cards:freeze'
    | 'cards:ban'
    | 'cards:unbind'
    | 'cards:delete'
    | 'cards:manage_advanced'
    | 'agents:read'
    | 'agents:manage'
    | 'agents:delete'
    | 'agents:balance_adjust'
    | 'agents:transfer'
    | 'agents:notices:read'
    | 'agents:notices:write'
    | 'balance_logs:read'
    | 'sessions:read'
    | 'sessions:kick'
    | 'cloud:read'
    | 'cloud:write'
    | 'functions:write'
    | 'security:read'
    | 'security:write'
    | 'admins:manage'
    | 'settings:read'
    | 'settings:write'

  interface ConsoleScope {
    type: 'all' | 'subtree'
    agentId?: number
    agentPath?: string
    level?: number
    maxSubAgents?: number
  }

  interface AgentProfile {
    balance: number
    level: number
    max_sub_agents: number
    expire_at: number | null
    caps: string[]
  }

  interface ConsoleUser {
    id: number
    kind: 'admin' | 'agent'
    username: string
    nickname: string
    role: RoleType
    permissions: PermissionCode[]
    scope: ConsoleScope
    last_login_at: number | null
    agent_profile?: AgentProfile
    brand_name?: string
    site_url?: string
    version?: string
    max_agent_level?: number
  }

  interface Message {
    id: number
    type: number
    title: string
    icon?: string
    tagTitle?: string
    tagType?: NaiveUI.ThemeColor
    description?: string
    date?: string
    isRead?: boolean
  }
}

declare namespace Api {
  namespace Login {
    interface Info extends Entity.ConsoleUser {}
  }
}

interface Window {
  $loadingBar: import('naive-ui').LoadingBarApi
  $dialog: import('naive-ui').DialogApi
  $message: import('naive-ui').MessageApi
  $notification: import('naive-ui').NotificationApi
}

declare module '*.vue' {
  import type { DefineComponent } from 'vue'
  const component: DefineComponent
  export default component
}

declare namespace NaiveUI {
  type ThemeColor = 'default' | 'error' | 'primary' | 'info' | 'success' | 'warning'
}

declare namespace Storage {
  interface Session {
    [key: string]: any
  }

  interface Local {
    userInfo: Entity.ConsoleUser
    accessToken: string
    lang: App.lang
    currentAppId: string
  }
}

declare namespace App {
  type lang = 'zhCN'
}

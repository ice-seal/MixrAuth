<script setup lang="ts">
import type { FormInst, FormRules } from 'naive-ui'
import { ArrowRight, Check, Lock, Moon, RefreshCw, Shield, Sun, User } from 'lucide-vue-next'
import { consoleApi, HttpError } from '@/service'
import { useAppStore, useAuthStore } from '@/store'
import { notify } from '@/ui/toast'

const router = useRouter()
const route = useRoute()
const appStore = useAppStore()
const authStore = useAuthStore()

const formRef = ref<FormInst | null>(null)
const form = reactive({
  username: '',
  password: '',
  account_type: 'auto' as 'auto' | 'admin' | 'agent',
  captcha_code: '',
})

const showRoleSelector = ref(false)
const captcha = ref<{ required: boolean, id?: string, svg?: string }>({ required: false })
const busy = ref(false)
const errMsg = ref('')

const rules: FormRules = {
  username: [{ required: true, message: '请输入账号', trigger: 'blur' }],
  password: [{ required: true, message: '请输入密码', trigger: 'blur' }],
}

const isDark = computed(() => appStore.colorMode === 'dark')

const captchaDataUrl = computed(() => {
  if (!captcha.value.svg)
    return ''
  return `data:image/svg+xml;charset=utf-8,${encodeURIComponent(captcha.value.svg)}`
})

async function refreshCaptcha(forceShow = false) {
  try {
    const r = await consoleApi.publicGet<{ mode: string, required: boolean, id?: string, svg?: string }>('/auth/captcha')
    captcha.value = { required: forceShow || r.required, id: r.id, svg: r.svg }
    form.captcha_code = ''
  }
  catch {
    /* ignore */
  }
}

onMounted(() => {
  refreshCaptcha(false)
})

async function submit() {
  if (busy.value)
    return
  errMsg.value = ''
  try {
    await formRef.value?.validate()
  }
  catch {
    return
  }
  busy.value = true
  try {
    const user = await authStore.login({
      username: form.username.trim(),
      password: form.password,
      account_type: showRoleSelector.value ? form.account_type : 'auto',
      captcha_id: captcha.value.id,
      captcha_code: form.captcha_code.trim() || undefined,
    })
    notify.success(`欢迎回来，${user.nickname || user.username}`)
    const rawRedirect = typeof route.query.redirect === 'string' ? route.query.redirect : ''
    let target = '/dashboard'
    if (rawRedirect.startsWith('/') && !rawRedirect.startsWith('//')) {
      const resolved = router.resolve(rawRedirect)
      if (
        resolved.name
        && resolved.name !== 'not-found'
        && resolved.name !== 'not-found-catchall'
        && resolved.name !== 'login'
        && resolved.name !== 'root'
      ) {
        target = rawRedirect
      }
    }
    await router.replace(target)
  }
  catch (e: any) {
    errMsg.value = e.message || '登录失败'
    if (e instanceof HttpError) {
      if (e.data?.ambiguous_account) {
        showRoleSelector.value = true
        form.account_type = 'admin'
      }
      if (e.data?.captcha_required || captcha.value.required) {
        await refreshCaptcha(true)
      }
    }
  }
  finally {
    busy.value = false
  }
}
</script>

<template>
  <div class="auth-viewport">
    <header class="auth-top">
      <div class="flex-row">
        <div class="auth-brand-icon">
          <Shield :size="16" />
        </div>
        <span class="auth-brand-name">{{ appStore.brandName }}</span>
        <n-tag size="small" :bordered="false" type="primary">
          统一控制台
        </n-tag>
      </div>
      <n-button
        quaternary
        circle
        size="small"
        @click="appStore.setColorMode(isDark ? 'light' : 'dark')"
      >
        <template #icon>
          <n-icon :size="16">
            <Sun v-if="isDark" />
            <Moon v-else />
          </n-icon>
        </template>
      </n-button>
    </header>

    <main class="auth-center">
      <n-card class="login-card" :content-style="{ padding: '0' }" bordered>
        <div class="login-grid">
          <section class="auth-aside">
            <div>
              <div class="auth-emblem">
                <Shield :size="20" />
              </div>
              <h1 class="auth-aside-title">
                {{ appStore.brandName }}
              </h1>
              <p class="auth-aside-sub">
                企业级软件授权与云验证统一工作台，管理员与各级代理单入口登录、按权限自动分配工作视图
              </p>

              <ul class="auth-points">
                <li>
                  <span class="point-check"><Check :size="12" /></span>
                  <span>ECDSA P-256 应用独立验签与云函数沙箱</span>
                </li>
                <li>
                  <span class="point-check"><Check :size="12" /></span>
                  <span>多级代理树、拿货底价保护与实时销量核对</span>
                </li>
                <li>
                  <span class="point-check"><Check :size="12" /></span>
                  <span>RBAC 权限隔离，菜单、数据范围与操作按钮自动适配</span>
                </li>
              </ul>
            </div>

            <div class="auth-aside-foot mono">
              Unified Console · RBAC v2
            </div>
          </section>

          <section class="login-form-pane">
            <div style="margin-bottom: 24px;">
              <h2 class="login-title">登录控制台</h2>
              <p class="login-sub">请输入管理员或代理商账号凭证，系统将自动识别身份与权限</p>
            </div>

            <n-alert v-if="errMsg" type="error" :bordered="false" style="margin-bottom: 16px;">
              {{ errMsg }}
            </n-alert>

            <n-form
              ref="formRef"
              :model="form"
              :rules="rules"
              label-placement="top"
              :show-require-mark="false"
              @submit.prevent="submit"
            >
              <n-form-item label="账号" path="username">
                <n-input
                  v-model:value="form.username"
                  size="large"
                  placeholder="管理员账号或代理用户名"
                  autofocus
                >
                  <template #prefix>
                    <n-icon :size="15" class="muted"><User /></n-icon>
                  </template>
                </n-input>
              </n-form-item>

              <n-form-item label="密码" path="password">
                <n-input
                  v-model:value="form.password"
                  type="password"
                  show-password-on="click"
                  size="large"
                  placeholder="请输入登录密码"
                >
                  <template #prefix>
                    <n-icon :size="15" class="muted"><Lock /></n-icon>
                  </template>
                </n-input>
              </n-form-item>

              <n-form-item v-if="showRoleSelector" label="登录身份（检测到同名账号）">
                <n-radio-group v-model:value="form.account_type" size="medium">
                  <n-radio-button value="admin">管理员</n-radio-button>
                  <n-radio-button value="agent">代理商</n-radio-button>
                </n-radio-group>
              </n-form-item>

              <n-form-item v-if="captcha.required" label="安全验证码">
                <div class="captcha-row">
                  <n-input
                    v-model:value="form.captcha_code"
                    size="large"
                    placeholder="输入右侧 4 位字符"
                    maxlength="6"
                    class="mono"
                  />
                  <img
                    v-if="captchaDataUrl"
                    :src="captchaDataUrl"
                    alt="验证码"
                    class="captcha-img"
                    title="点击刷新验证码"
                    @click="refreshCaptcha(true)"
                  >
                  <n-button quaternary circle @click="refreshCaptcha(true)">
                    <template #icon>
                      <n-icon :size="15"><RefreshCw /></n-icon>
                    </template>
                  </n-button>
                </div>
              </n-form-item>

              <n-button type="primary" size="large" block :loading="busy" attr-type="submit" style="margin-top: 6px;">
                <template #icon>
                  <n-icon :size="16"><ArrowRight /></n-icon>
                </template>
                登录
              </n-button>
            </n-form>
          </section>
        </div>
      </n-card>
    </main>

    <footer class="auth-foot mono">
      {{ appStore.brandName }} · Powered by MixrNet
    </footer>
  </div>
</template>

<style scoped>
.auth-top {
  height: 60px;
  padding: 0 28px;
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-shrink: 0;
}

.auth-brand-icon {
  width: 28px;
  height: 28px;
  border-radius: 6px;
  background-color: var(--yq-primary);
  color: #fff;
  display: flex;
  align-items: center;
  justify-content: center;
}

.auth-brand-name {
  font-size: 15px;
  font-weight: 600;
  color: var(--yq-ink);
}

.auth-center {
  flex: 1;
  display: flex;
  align-items: center;
  justify-content: center;
  padding: 20px;
}

.login-card {
  width: 100%;
  max-width: 820px;
  overflow: hidden;
  box-shadow: 0 10px 32px rgba(24, 54, 66, 0.08);
}

.login-grid {
  display: grid;
  grid-template-columns: 320px 1fr;
}

.auth-aside {
  padding: 36px 28px;
  background-color: var(--yq-surface-soft);
  border-right: 1px solid var(--yq-divider);
  display: flex;
  flex-direction: column;
  justify-content: space-between;
  gap: 24px;
}

.auth-emblem {
  width: 40px;
  height: 40px;
  border-radius: 8px;
  background-color: var(--yq-primary-wash);
  border: 1px solid var(--yq-primary-border);
  color: var(--yq-primary);
  display: flex;
  align-items: center;
  justify-content: center;
  margin-bottom: 18px;
}

.auth-aside-title {
  margin: 0;
  font-size: 20px;
  font-weight: 600;
  color: var(--yq-ink);
}

.auth-aside-sub {
  margin: 8px 0 0;
  font-size: 13px;
  line-height: 1.6;
  color: var(--yq-ink-2);
}

.auth-points {
  list-style: none;
  padding: 0;
  margin: 24px 0 0;
  display: flex;
  flex-direction: column;
  gap: 12px;
  font-size: 13px;
  color: var(--yq-ink-2);
}

.auth-points li {
  display: flex;
  align-items: flex-start;
  gap: 8px;
  line-height: 1.5;
}

.point-check {
  width: 18px;
  height: 18px;
  border-radius: 50%;
  background-color: var(--yq-primary-wash);
  color: var(--yq-primary);
  display: inline-flex;
  align-items: center;
  justify-content: center;
  flex-shrink: 0;
  margin-top: 1px;
}

.auth-aside-foot {
  font-size: 11.5px;
  color: var(--yq-ink-3);
}

.login-form-pane {
  padding: 38px 36px;
}

.login-title {
  margin: 0;
  font-size: 20px;
  font-weight: 600;
  color: var(--yq-ink);
}

.login-sub {
  margin: 6px 0 0;
  font-size: 13px;
  color: var(--yq-ink-3);
}

.captcha-row {
  display: flex;
  align-items: center;
  gap: 8px;
  width: 100%;
}

.captcha-img {
  height: 40px;
  border-radius: 4px;
  border: 1px solid var(--yq-border);
  cursor: pointer;
  flex-shrink: 0;
}

.auth-foot {
  height: 44px;
  display: flex;
  align-items: center;
  justify-content: center;
  font-size: 12px;
  color: var(--yq-ink-3);
  flex-shrink: 0;
}

@media (max-width: 760px) {
  .login-grid {
    grid-template-columns: 1fr;
  }
  .auth-aside {
    display: none;
  }
  .login-form-pane {
    padding: 28px 24px;
  }
}
</style>

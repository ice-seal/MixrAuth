<script setup lang="ts">
import type { FormInst, FormRules } from 'naive-ui'
import { ArrowRight, Lock, Moon, RefreshCw, Shield, Sun, User } from 'lucide-vue-next'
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
          <Shield :size="15" />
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
      <div class="sf-login-wrap">
        <div class="sf-login-card">
          <div class="sf-login-hero">
            <div class="sf-login-emblem">
              <Shield :size="24" />
            </div>
            <h1 class="sf-login-title">登录 {{ appStore.brandName }}</h1>
            <p class="sf-login-sub">
              管理员与各级代理统一入口，按权限自动分配工作视图
            </p>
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
            <n-form-item v-if="showRoleSelector" label="检测到同名账号，请选择登录身份">
              <n-radio-group v-model:value="form.account_type" size="medium" class="sf-role-group">
                <n-radio-button value="admin" style="flex: 1; text-align: center;">管理员</n-radio-button>
                <n-radio-button value="agent" style="flex: 1; text-align: center;">代理商</n-radio-button>
              </n-radio-group>
            </n-form-item>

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

            <n-button type="primary" size="large" block :loading="busy" attr-type="submit" class="sf-login-submit">
              <span>继续登录</span>
              <template #icon>
                <n-icon :size="16"><ArrowRight /></n-icon>
              </template>
            </n-button>
          </n-form>

          <div class="sf-login-meta">
            <span class="sf-meta-dot-item">
              <span class="sf-meta-dot is-green" />
              <span>ECDSA P-256 独立验签</span>
            </span>
            <span class="sf-meta-dot-item">
              <span class="sf-meta-dot is-blue" />
              <span>RBAC v2 权限隔离</span>
            </span>
          </div>
        </div>

        <footer class="auth-foot mono">
          {{ appStore.brandName }} · Unified Console
        </footer>
      </div>
    </main>
  </div>
</template>

<style scoped>
.auth-top {
  height: 54px;
  padding: 0 24px;
  display: flex;
  align-items: center;
  justify-content: space-between;
  flex-shrink: 0;
}

.auth-brand-icon {
  width: 26px;
  height: 26px;
  border-radius: 7px;
  background: linear-gradient(145deg, var(--yq-primary-hover), var(--yq-primary));
  box-shadow: 0 2px 6px rgba(0, 122, 255, 0.28);
  color: #fff;
  display: flex;
  align-items: center;
  justify-content: center;
}

.auth-brand-name {
  font-size: 14.5px;
  font-weight: 600;
  letter-spacing: -0.015em;
  color: var(--yq-ink);
}

.auth-center {
  flex: 1;
  display: flex;
  align-items: center;
  justify-content: center;
  padding: 20px;
}

.sf-login-wrap {
  width: 100%;
  max-width: 424px;
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.sf-login-card {
  background-color: var(--yq-surface);
  border-radius: 20px;
  padding: 34px 32px 26px;
  box-shadow: var(--yq-sheet-shadow);
}

.sf-login-hero {
  text-align: center;
  margin-bottom: 26px;
}

.sf-login-emblem {
  width: 52px;
  height: 52px;
  border-radius: 15px;
  margin: 0 auto 14px;
  background: linear-gradient(155deg, var(--yq-primary-hover), var(--yq-primary));
  box-shadow: 0 8px 22px rgba(0, 122, 255, 0.30);
  color: #ffffff;
  display: flex;
  align-items: center;
  justify-content: center;
}

.sf-login-title {
  margin: 0;
  font-size: 22px;
  font-weight: 700;
  letter-spacing: -0.025em;
  color: var(--yq-ink);
}

.sf-login-sub {
  margin: 6px 0 0;
  font-size: 13px;
  line-height: 1.5;
  color: var(--yq-ink-2);
}

.sf-role-group {
  display: flex;
  width: 100%;
}

.sf-login-submit {
  margin-top: 6px;
  font-weight: 600;
  height: 44px;
  border-radius: 12px;
}

.captcha-row {
  display: flex;
  align-items: center;
  gap: 8px;
  width: 100%;
}

.captcha-img {
  height: 42px;
  border-radius: 9px;
  border: 0.5px solid var(--yq-border);
  cursor: pointer;
  flex-shrink: 0;
}

.sf-login-meta {
  margin-top: 22px;
  padding-top: 16px;
  border-top: 0.5px solid var(--yq-divider);
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: center;
  gap: 8px 18px;
  font-size: 12px;
  color: var(--yq-ink-2);
}

.sf-meta-dot-item {
  display: inline-flex;
  align-items: center;
  gap: 6px;
}

.sf-meta-dot {
  width: 6px;
  height: 6px;
  border-radius: 50%;
}

.sf-meta-dot.is-green {
  background-color: var(--yq-success-dot);
}

.sf-meta-dot.is-blue {
  background-color: var(--yq-primary);
}

.auth-foot {
  text-align: center;
  font-size: 12px;
  color: var(--yq-ink-3);
}

@media (max-width: 480px) {
  .sf-login-card {
    padding: 28px 22px 22px;
  }
}
</style>

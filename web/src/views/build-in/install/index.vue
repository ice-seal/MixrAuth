<script setup lang="ts">
import type { FormInst, FormRules } from 'naive-ui'
import { ArrowRight, Moon, Shield, Sun } from 'lucide-vue-next'
import CopyBtn from '@/components/CopyBtn.vue'
import { buildCppSnippet } from '@/lib/format'
import { markSystemInstalled } from '@/router/guard'
import { installApi } from '@/service'
import { useAppStore, useAuthStore } from '@/store'
import { notify } from '@/ui/toast'

const router = useRouter()
const appStore = useAppStore()
const authStore = useAuthStore()

const step = ref<1 | 2>(1)
const busy = ref(false)
const formRef = ref<FormInst | null>(null)

const form = reactive({
  username: 'admin',
  password: '',
  password_confirm: '',
  site_url: '',
  seed_demo: true,
})

const rules: FormRules = {
  username: [{ required: true, message: '请输入超级管理员账号', trigger: 'blur' }],
  password: [
    { required: true, message: '请输入管理员密码', trigger: 'blur' },
    { min: 8, message: '密码至少需要 8 位', trigger: 'blur' },
  ],
  password_confirm: [
    { required: true, message: '请再次输入密码', trigger: 'blur' },
    {
      validator: (_rule, val) => val === form.password,
      message: '两次输入的密码不一致',
      trigger: ['blur', 'input'],
    },
  ],
}

const result = ref<{
  demo: {
    app_id: string
    name: string
    sign_pub: string
    demo_card: string
    month_card: string
    functions: string[]
    resource: string
  } | null
} | null>(null)

const cppSnippet = computed(() => {
  if (!result.value?.demo)
    return ''
  const d = result.value.demo
  return buildCppSnippet(form.site_url || window.location.origin, d.app_id, d.sign_pub, d.demo_card)
})

const isDark = computed(() => appStore.colorMode === 'dark')

async function finishInstall() {
  try {
    await formRef.value?.validate()
  }
  catch {
    return
  }
  busy.value = true
  try {
    const res = await installApi.post<{ token: string, user: Entity.ConsoleUser, demo: any }>('/finish', {
      username: form.username.trim(),
      password: form.password,
      site_url: form.site_url.trim(),
      seed_demo: form.seed_demo,
    })
    markSystemInstalled()
    await authStore.applyLoginResult(res.token, res.user)
    result.value = { demo: res.demo }
    step.value = 2
    notify.success(`${appStore.brandName} 安装完成`)
  }
  catch (e: any) {
    notify.error(e.message || '安装失败')
  }
  finally {
    busy.value = false
  }
}

function enterDashboard() {
  router.replace('/dashboard')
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
        <n-tag size="small" :bordered="false" type="info">
          首次初始化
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
      <div class="sf-install-wrap">
        <div class="sf-install-card">
          <div class="sf-install-hero">
            <div class="sf-install-emblem">
              <Shield :size="24" />
            </div>
            <h1 class="sf-install-title">{{ appStore.brandName }} 设置助手</h1>
            <p class="sf-install-sub">
              单文件 SQLite 零外部依赖，2 步完成云验证统一权限控制台初始化
            </p>
          </div>

          <n-steps :current="step" size="small" style="margin-bottom: 24px; justify-content: center;">
            <n-step title="初始化管理员" />
            <n-step title="获取接入代码" />
          </n-steps>

          <n-form
            v-if="step === 1"
            ref="formRef"
            :model="form"
            :rules="rules"
            label-placement="top"
            :show-require-mark="false"
            @submit.prevent="finishInstall"
          >
            <div class="form-grid-2">
              <n-form-item label="超级管理员账号" path="username">
                <n-input v-model:value="form.username" size="large" placeholder="admin" autofocus />
              </n-form-item>
              <n-form-item label="站点访问地址（可选）" path="site_url">
                <n-input v-model:value="form.site_url" size="large" placeholder="https://auth.example.com" />
              </n-form-item>
              <n-form-item label="管理员密码（至少 8 位）" path="password">
                <n-input v-model:value="form.password" type="password" show-password-on="click" size="large" placeholder="设置登录密码" />
              </n-form-item>
              <n-form-item label="确认密码" path="password_confirm">
                <n-input v-model:value="form.password_confirm" type="password" show-password-on="click" size="large" placeholder="再次输入密码" />
              </n-form-item>
            </div>

            <div class="soft-panel flex-between" style="margin-bottom: 20px;">
              <div>
                <div style="font-size: 13.5px; font-weight: 600; color: var(--yq-ink);">
                  创建预置演示应用（demo）
                </div>
                <div class="text-secondary" style="font-size: 12px; margin-top: 2px;">
                  自动生成 ECDSA P-256 验签密钥、体验卡密、云函数与示例资源
                </div>
              </div>
              <n-switch v-model:value="form.seed_demo" />
            </div>

            <n-button type="primary" size="large" block :loading="busy" attr-type="submit" class="sf-install-submit">
              <span>完成安装并继续</span>
              <template #icon>
                <n-icon :size="16"><ArrowRight /></n-icon>
              </template>
            </n-button>
          </n-form>

          <div v-else class="flex-col" style="gap: 16px;">
            <n-alert type="success" :bordered="false" :title="`${appStore.brandName} 安装完成`">
              超级管理员 <strong class="mono">{{ form.username }}</strong> 已就绪并自动登录。
            </n-alert>

            <div v-if="result?.demo" class="flex-col" style="gap: 12px;">
              <div class="spec-grid-2x2">
                <div class="spec-cell flex-between">
                  <div style="min-width: 0;">
                    <div class="spec-cell-label">体验卡密</div>
                    <div class="spec-cell-val mono">{{ result.demo.demo_card }}</div>
                  </div>
                  <CopyBtn :text="result.demo.demo_card" label="已复制体验卡密" />
                </div>
                <div class="spec-cell flex-between">
                  <div style="min-width: 0;">
                    <div class="spec-cell-label">月卡示例</div>
                    <div class="spec-cell-val mono">{{ result.demo.month_card }}</div>
                  </div>
                  <CopyBtn :text="result.demo.month_card" label="已复制月卡卡密" />
                </div>
              </div>

              <div>
                <div class="flex-between" style="margin-bottom: 6px;">
                  <span style="font-size: 13px; font-weight: 600;">C++17 SDK 快速接入配置</span>
                  <CopyBtn :text="cppSnippet" button-text="复制配置" label="已复制 C SDK 配置代码" size="small" secondary />
                </div>
                <pre class="code-box" style="margin: 0;">{{ cppSnippet }}</pre>
              </div>
            </div>

            <n-button type="primary" size="large" block class="sf-install-submit" @click="enterDashboard">
              <span>进入控制台</span>
              <template #icon>
                <n-icon :size="16"><ArrowRight /></n-icon>
              </template>
            </n-button>
          </div>
        </div>

        <footer class="auth-foot mono">
          {{ appStore.brandName }} · Setup Assistant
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

.sf-install-wrap {
  width: 100%;
  max-width: 620px;
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.sf-install-card {
  background-color: var(--yq-surface);
  border-radius: 20px;
  padding: 32px 34px 28px;
  box-shadow: var(--yq-sheet-shadow);
}

.sf-install-hero {
  text-align: center;
  margin-bottom: 22px;
}

.sf-install-emblem {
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

.sf-install-title {
  margin: 0;
  font-size: 22px;
  font-weight: 700;
  letter-spacing: -0.025em;
  color: var(--yq-ink);
}

.sf-install-sub {
  margin: 6px 0 0;
  font-size: 13px;
  color: var(--yq-ink-2);
}

.sf-install-submit {
  height: 44px;
  border-radius: 12px;
  font-weight: 600;
}

.auth-foot {
  text-align: center;
  font-size: 12px;
  color: var(--yq-ink-3);
}

@media (max-width: 600px) {
  .sf-install-card {
    padding: 26px 20px 22px;
  }
}
</style>

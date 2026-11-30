<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import {
  NCard,
  NForm,
  NFormItem,
  NInput,
  NButton,
  NIcon,
  NTag,
  type FormInst,
  type FormRules,
} from 'naive-ui';
import { Shield, User, Lock, RefreshCw, Sun, Moon, Check, ArrowRight } from 'lucide-vue-next';
import { adminApi, HttpError, setToken } from '@/lib/http';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';

const router = useRouter();
const store = useAppStore();

const formRef = ref<FormInst | null>(null);
const form = reactive({ username: '', password: '', captcha_code: '' });
const captcha = ref<{ required: boolean; id?: string; svg?: string }>({ required: false });
const busy = ref(false);

const rules: FormRules = {
  username: [{ required: true, message: '请输入管理员账号', trigger: 'blur' }],
  password: [{ required: true, message: '请输入登录密码', trigger: 'blur' }],
};

async function loadCaptcha(forceShow = false) {
  try {
    const res = await adminApi.get<{ mode: string; required: boolean; id?: string; svg?: string }>('/captcha');
    captcha.value = { required: forceShow || res.required, id: res.id, svg: res.svg };
  } catch {
    /* ignore */
  }
}

async function submit() {
  try {
    await formRef.value?.validate();
  } catch {
    return;
  }
  busy.value = true;
  try {
    const res = await adminApi.post<{ token: string }>('/login', {
      username: form.username.trim(),
      password: form.password,
      captcha_id: captcha.value.id,
      captcha_code: form.captcha_code.trim() || undefined,
    });
    setToken('admin', res.token);
    await store.loadAdminSession();
    router.replace('/dashboard');
  } catch (e: any) {
    notify.error(e.message || '登录失败');
    if ((e instanceof HttpError && e.data?.captcha_required) || captcha.value.required) {
      form.captcha_code = '';
      await loadCaptcha(true);
    }
  } finally {
    busy.value = false;
  }
}

onMounted(() => loadCaptcha(false));
</script>

<template>
  <div class="auth-viewport">
    <header class="auth-top">
      <div class="flex-row">
        <div class="auth-brand-icon"><Shield :size="16" /></div>
        <span class="auth-brand-name">{{ store.brandName }}</span>
        <NTag size="small" :bordered="false" type="info">v1.0</NTag>
      </div>
      <div class="flex-row">
        <RouterLink to="/agent/login">
          <NButton text size="small" type="primary">代理商登录入口</NButton>
        </RouterLink>
        <NButton
          quaternary
          circle
          size="small"
          :aria-label="store.dark ? '切换到浅色模式' : '切换到暗色模式'"
          @click="store.toggleTheme"
        >
          <template #icon>
            <NIcon :size="16">
              <Sun v-if="store.dark" />
              <Moon v-else />
            </NIcon>
          </template>
        </NButton>
      </div>
    </header>

    <main class="auth-center">
      <NCard class="auth-card" :content-style="{ padding: '0' }" bordered>
        <div class="auth-grid">
          <section class="auth-aside">
            <div>
              <div class="auth-emblem"><Shield :size="20" /></div>
              <h1 class="auth-aside-title">{{ store.brandName }} 云验证</h1>
              <p class="auth-aside-sub">桌面软件授权与多级渠道分销平台</p>

              <ul class="auth-points">
                <li>
                  <span class="point-check"><Check :size="12" /></span>
                  <span>ECDSA P-256 独立应用离线验签</span>
                </li>
                <li>
                  <span class="point-check"><Check :size="12" /></span>
                  <span>零依赖原生 C/C++ SDK 开箱集成</span>
                </li>
                <li>
                  <span class="point-check"><Check :size="12" /></span>
                  <span>实时在线控卡、白名单与风控审计</span>
                </li>
              </ul>
            </div>

            <div class="auth-aside-foot mono">v1.0.0 · 单文件 SQLite 部署</div>
          </section>

          <section class="auth-form-pane">
            <h2 class="auth-form-title">登录管理控制台</h2>
            <p class="auth-form-sub">请输入管理员账号与密码继续</p>

            <NForm ref="formRef" :model="form" :rules="rules" label-placement="top" :show-require-mark="false" @submit.prevent="submit">
              <NFormItem label="管理员账号" path="username">
                <NInput
                  v-model:value="form.username"
                  size="large"
                  placeholder="请输入管理员账号"
                  :input-props="{ autocomplete: 'username' }"
                  autofocus
                >
                  <template #prefix>
                    <NIcon :size="16" class="muted"><User /></NIcon>
                  </template>
                </NInput>
              </NFormItem>

              <NFormItem label="登录密码" path="password">
                <NInput
                  v-model:value="form.password"
                  type="password"
                  show-password-on="click"
                  size="large"
                  placeholder="请输入登录密码"
                  :input-props="{ autocomplete: 'current-password' }"
                  @keyup.enter="submit"
                >
                  <template #prefix>
                    <NIcon :size="16" class="muted"><Lock /></NIcon>
                  </template>
                </NInput>
              </NFormItem>

              <NFormItem v-if="captcha.required && captcha.svg" label="图形验证码">
                <div class="captcha-row">
                  <NInput
                    v-model:value="form.captcha_code"
                    size="large"
                    placeholder="4 位字符"
                    :maxlength="6"
                    class="mono"
                    @keyup.enter="submit"
                  />
                  <button type="button" class="captcha-img" title="点击刷新验证码" @click="loadCaptcha(true)" v-html="captcha.svg" />
                  <NButton size="large" secondary @click="loadCaptcha(true)">
                    <template #icon><NIcon :size="15"><RefreshCw /></NIcon></template>
                  </NButton>
                </div>
              </NFormItem>

              <div class="auth-form-meta">
                <span class="muted" style="font-size: 12.5px;">MixrNet 本地安全会话</span>
                <RouterLink to="/agent/login">
                  <NButton text size="small" type="primary">代理商入口 →</NButton>
                </RouterLink>
              </div>

              <NButton
                type="primary"
                size="large"
                block
                :loading="busy"
                attr-type="submit"
                style="margin-top: 14px;"
              >
                <template #icon>
                  <NIcon :size="16"><ArrowRight /></NIcon>
                </template>
                登录控制台
              </NButton>
            </NForm>
          </section>
        </div>
      </NCard>
    </main>

    <footer class="auth-foot mono">{{ store.brandName }} · Powered by MixrNet</footer>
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

.auth-card {
  width: 100%;
  max-width: 820px;
  overflow: hidden;
  box-shadow: 0 8px 28px rgba(24, 54, 66, 0.06);
}

.auth-grid {
  display: grid;
  grid-template-columns: 42% 58%;
  min-height: 440px;
}

.auth-aside {
  padding: 36px 32px;
  background-color: var(--yq-surface-soft);
  border-right: 1px solid var(--yq-divider);
  display: flex;
  flex-direction: column;
  justify-content: space-between;
}

.auth-emblem {
  width: 38px;
  height: 38px;
  border-radius: 8px;
  background-color: var(--yq-primary);
  color: #fff;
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
  margin: 6px 0 0;
  font-size: 13px;
  color: var(--yq-ink-2);
}

.auth-points {
  list-style: none;
  margin: 26px 0 0;
  padding: 0;
  display: flex;
  flex-direction: column;
  gap: 13px;
  font-size: 13px;
  color: var(--yq-ink-2);
}

.auth-points li {
  display: flex;
  align-items: center;
  gap: 10px;
}

.point-check {
  width: 20px;
  height: 20px;
  border-radius: 50%;
  background-color: var(--yq-primary-wash);
  color: var(--yq-primary);
  display: inline-flex;
  align-items: center;
  justify-content: center;
  flex-shrink: 0;
}

.auth-aside-foot {
  padding-top: 16px;
  border-top: 1px solid var(--yq-divider);
  font-size: 12px;
  color: var(--yq-ink-3);
}

.auth-form-pane {
  padding: 36px 40px;
  display: flex;
  flex-direction: column;
  justify-content: center;
}

.auth-form-title {
  margin: 0;
  font-size: 20px;
  font-weight: 600;
  color: var(--yq-ink);
}

.auth-form-sub {
  margin: 4px 0 24px;
  font-size: 13px;
  color: var(--yq-ink-3);
}

.auth-form-meta {
  display: flex;
  align-items: center;
  justify-content: space-between;
  margin-top: -4px;
}

.captcha-row {
  display: flex;
  align-items: center;
  gap: 8px;
  width: 100%;
}

.captcha-img {
  height: 40px;
  width: 112px;
  padding: 0;
  border: 1px solid var(--yq-border);
  border-radius: 4px;
  background: #fff;
  overflow: hidden;
  cursor: pointer;
  flex-shrink: 0;
}

.captcha-img :deep(svg) {
  width: 100%;
  height: 100%;
  display: block;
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
  .auth-grid {
    grid-template-columns: 1fr;
  }
  .auth-aside {
    display: none;
  }
  .auth-form-pane {
    padding: 28px 24px;
  }
}
</style>

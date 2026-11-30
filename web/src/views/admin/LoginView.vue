<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import { Shield, RefreshCw, Eye, EyeOff, Lock, Code2, ShieldCheck, Sun, Moon, ArrowRight } from 'lucide-vue-next';
import { adminApi, HttpError, setToken } from '@/lib/http';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';

const router = useRouter();
const store = useAppStore();

const form = reactive({ username: '', password: '', captcha_code: '' });
const captcha = ref<{ required: boolean; id?: string; svg?: string }>({ required: false });
const showPwd = ref(false);
const busy = ref(false);

async function loadCaptcha(forceShow = false) {
  try {
    const res = await adminApi.get<{ mode: string; required: boolean; id?: string; svg?: string }>('/captcha');
    captcha.value = { required: forceShow || res.required, id: res.id, svg: res.svg };
  } catch {
    /* ignore */
  }
}

async function submit() {
  if (!form.username.trim() || !form.password) return notify.error('请输入账号和密码');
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
  <div class="grid min-h-[100dvh] lg:grid-cols-12">
    <!-- 左侧 45% 建筑点阵品牌区 -->
    <section class="ui-dot-grid relative hidden flex-col justify-between border-r border-[var(--mx-border)] bg-[var(--mx-rail)] p-10 lg:col-span-5 lg:flex xl:p-12">
      <div class="flex items-center gap-2.5">
        <div class="flex h-8 w-8 items-center justify-center rounded-[8px] bg-[var(--mx-accent)] text-white">
          <Shield class="h-4.5 w-4.5" />
        </div>
        <span class="text-[15px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">{{ store.brandName }}</span>
      </div>

      <div class="max-w-md space-y-8">
        <div>
          <span class="inline-flex h-[24px] items-center gap-1.5 rounded-full border border-[var(--mx-border)] bg-[var(--mx-surface)] px-2.5 font-mono text-[11px] text-[var(--mx-ink-secondary)]">
            <span class="h-1.5 w-1.5 rounded-full bg-[#15803D] dark:bg-[#34D399]" />
            Zero-Dependency C SDK · ECDSA P-256
          </span>
          <h1 class="mt-4 text-[26px] font-semibold leading-tight tracking-[-0.025em] text-[var(--mx-ink)]">
            软件授权与云端验证控制台
          </h1>
          <p class="mt-2.5 text-[14px] leading-relaxed text-[var(--mx-ink-secondary)]">
            应用级非对称响应防伪、SQLite 持久化会话与隔离沙箱云函数一体化管理架构。
          </p>
        </div>

        <div class="space-y-5 border-l border-[var(--mx-border)] pl-5">
          <div class="space-y-1">
            <div class="flex items-center gap-2 text-[13px] font-semibold text-[var(--mx-ink)]">
              <Lock class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> ECDSA P-256 非对称防伪
            </div>
            <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
              按应用独立密钥对与无停机双公钥平滑轮换，阻断本地改包与重放攻击。
            </p>
          </div>
          <div class="space-y-1">
            <div class="flex items-center gap-2 text-[13px] font-semibold text-[var(--mx-ink)]">
              <Code2 class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> 云函数与远程变量热更新
            </div>
            <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
              核心逻辑在服务端隔离沙箱执行，远程参数随客户端心跳即时增量同步。
            </p>
          </div>
          <div class="space-y-1">
            <div class="flex items-center gap-2 text-[13px] font-semibold text-[var(--mx-ink)]">
              <ShieldCheck class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> 多级代理与全链路风控
            </div>
            <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
              自助解绑扣时、程序 SHA-256 指纹白名单、反调试熔断与操作审计追踪。
            </p>
          </div>
        </div>
      </div>

      <div class="flex items-center justify-between font-mono text-[11px] text-[var(--mx-ink-muted)]">
        <span>{{ store.brandName }} v1.0.0 · by MixrNet</span>
        <span>ECDSA P-256 + Nonce</span>
      </div>
    </section>

    <!-- 右侧 55% 登录工作区 -->
    <section class="flex flex-col bg-[var(--mx-surface)] lg:col-span-7">
      <div class="flex h-[56px] items-center justify-between px-6 lg:justify-end">
        <div class="flex items-center gap-2 lg:hidden">
          <div class="flex h-7 w-7 items-center justify-center rounded-[7px] bg-[var(--mx-accent)] text-white">
            <Shield class="h-4 w-4" />
          </div>
          <span class="text-sm font-semibold">{{ store.brandName }}</span>
        </div>
        <div class="flex items-center gap-2">
          <RouterLink to="/agent/login" class="ui-btn ui-btn-ghost !h-[32px] !text-xs">
            代理商登录入口 <ArrowRight class="h-3.5 w-3.5" />
          </RouterLink>
          <button
            type="button"
            class="ui-btn ui-btn-ghost ui-btn-icon !h-[32px] !w-[32px]"
            :title="store.dark ? '切换到浅色模式' : '切换到暗色模式'"
            @click="store.toggleTheme"
          >
            <Sun v-if="store.dark" class="h-4 w-4" />
            <Moon v-else class="h-4 w-4" />
          </button>
        </div>
      </div>

      <div class="flex flex-1 items-center justify-center px-6 py-10">
        <div class="w-full max-w-[380px]">
          <div class="mb-7">
            <h2 class="text-[22px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">登录管理后台</h2>
            <p class="mt-1 text-[13px] text-[var(--mx-ink-secondary)]">使用管理员账号验证身份进入 {{ store.brandName }} 控制台</p>
          </div>

          <form class="space-y-4" @submit.prevent="submit">
            <div>
              <label class="ui-label">管理员账号</label>
              <input
                v-model="form.username"
                class="ui-input ui-input-lg"
                placeholder="admin"
                autocomplete="username"
                autofocus
              />
            </div>

            <div>
              <label class="ui-label">密码</label>
              <div class="relative">
                <input
                  v-model="form.password"
                  :type="showPwd ? 'text' : 'password'"
                  class="ui-input ui-input-lg !pr-10"
                  placeholder="请输入登录密码"
                  autocomplete="current-password"
                />
                <button
                  type="button"
                  class="absolute top-1/2 right-2 -translate-y-1/2 rounded p-1 text-[var(--mx-ink-muted)] hover:text-[var(--mx-ink)] cursor-pointer"
                  :aria-label="showPwd ? '隐藏密码' : '显示密码'"
                  @click="showPwd = !showPwd"
                >
                  <EyeOff v-if="showPwd" class="h-4 w-4" />
                  <Eye v-else class="h-4 w-4" />
                </button>
              </div>
            </div>

            <div v-if="captcha.required && captcha.svg">
              <label class="ui-label">图形验证码</label>
              <div class="flex items-center gap-2">
                <input
                  v-model="form.captcha_code"
                  class="ui-input ui-input-lg font-mono uppercase tracking-widest"
                  placeholder="4 位字符"
                  maxlength="6"
                />
                <button
                  type="button"
                  class="h-[38px] w-[116px] shrink-0 overflow-hidden rounded-[8px] border border-[var(--mx-border)] bg-white cursor-pointer"
                  title="点击刷新验证码"
                  @click="loadCaptcha(true)"
                >
                  <div class="h-full w-full [&>svg]:h-full [&>svg]:w-full" v-html="captcha.svg" />
                </button>
                <button type="button" class="ui-btn ui-btn-secondary ui-btn-lg !w-[38px] !px-0" title="刷新验证码" @click="loadCaptcha(true)">
                  <RefreshCw class="h-4 w-4" />
                </button>
              </div>
            </div>

            <button type="submit" class="ui-btn ui-btn-primary ui-btn-lg mt-2 w-full" :disabled="busy">
              <span>{{ busy ? '正在验证登录…' : '登录控制台' }}</span>
              <ArrowRight v-if="!busy" class="h-4 w-4" />
            </button>
          </form>

          <div class="mt-7 border-t border-[var(--mx-border-subtle)] pt-5 text-center text-xs text-[var(--mx-ink-muted)]">
            代理渠道商请切换至
            <RouterLink to="/agent/login" class="font-medium text-[var(--mx-accent)] hover:underline">代理端登录</RouterLink>
          </div>
        </div>
      </div>
    </section>
  </div>
</template>

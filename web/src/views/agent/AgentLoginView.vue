<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import { Shield, RefreshCw, Eye, EyeOff, Wallet, KeyRound, Users, Sun, Moon, ArrowRight } from 'lucide-vue-next';
import { agentApi, HttpError, setToken } from '@/lib/http';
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
    const res = await agentApi.get<{ required: boolean; id?: string; svg?: string }>('/captcha');
    captcha.value = { required: forceShow || res.required, id: res.id, svg: res.svg };
  } catch {
    /* ignore */
  }
}

async function submit() {
  if (!form.username.trim() || !form.password) return notify.error('请输入账号和密码');
  busy.value = true;
  try {
    const res = await agentApi.post<{ token: string }>('/login', {
      username: form.username.trim(),
      password: form.password,
      captcha_id: captcha.value.id,
      captcha_code: form.captcha_code.trim() || undefined,
    });
    setToken('agent', res.token);
    await store.loadAgentSession();
    router.replace('/agent/dashboard');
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
    <!-- 左侧 45% 代理端品牌介绍区 -->
    <section class="ui-dot-grid relative hidden flex-col justify-between border-r border-[var(--mx-border)] bg-[var(--mx-rail)] p-10 lg:col-span-5 lg:flex xl:p-12">
      <div class="flex items-center gap-2.5">
        <div class="flex h-8 w-8 items-center justify-center rounded-[8px] bg-[var(--mx-accent)] text-white">
          <Shield class="h-4.5 w-4.5" />
        </div>
        <span class="text-[15px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">{{ store.brandName }} · 代理端</span>
      </div>

      <div class="max-w-md space-y-8">
        <div>
          <span class="inline-flex h-[24px] items-center gap-1.5 rounded-full border border-[var(--mx-border)] bg-[var(--mx-surface)] px-2.5 font-mono text-[11px] text-[var(--mx-ink-secondary)]">
            <span class="h-1.5 w-1.5 rounded-full bg-[#15803D] dark:bg-[#34D399]" />
            Reseller Portal · 实时结算
          </span>
          <h1 class="mt-4 text-[26px] font-semibold leading-tight tracking-[-0.025em] text-[var(--mx-ink)]">
            渠道分销与自助提卡工作台
          </h1>
          <p class="mt-2.5 text-[14px] leading-relaxed text-[var(--mx-ink-secondary)]">
            面向授权代理商的实时制卡、名下卡密运维、余额对账与多级渠道管理平台。
          </p>
        </div>

        <div class="space-y-5 border-l border-[var(--mx-border)] pl-5">
          <div class="space-y-1">
            <div class="flex items-center gap-2 text-[13px] font-semibold text-[var(--mx-ink)]">
              <KeyRound class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> 极速批量制卡
            </div>
            <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
              实时核算拿货单价与预计余款，一键批量生成并导出可交付卡密。
            </p>
          </div>
          <div class="space-y-1">
            <div class="flex items-center gap-2 text-[13px] font-semibold text-[var(--mx-ink)]">
              <Users class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> 多级分销防倒挂
            </div>
            <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
              支持发展下级代理、独立设置供货价与额度划转，内置防价格倒挂校验。
            </p>
          </div>
          <div class="space-y-1">
            <div class="flex items-center gap-2 text-[13px] font-semibold text-[var(--mx-ink)]">
              <Wallet class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> 透明余额流水
            </div>
            <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
              每笔提卡扣款、充值入账与上下级划转实时留痕，随时可查对账。
            </p>
          </div>
        </div>
      </div>

      <div class="font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ store.brandName }} Reseller Portal</div>
    </section>

    <!-- 右侧 55% 登录表单 -->
    <section class="flex flex-col bg-[var(--mx-surface)] lg:col-span-7">
      <div class="flex h-[56px] items-center justify-between px-6 lg:justify-end">
        <div class="flex items-center gap-2 lg:hidden">
          <div class="flex h-7 w-7 items-center justify-center rounded-[7px] bg-[var(--mx-accent)] text-white">
            <Shield class="h-4 w-4" />
          </div>
          <span class="text-sm font-semibold">{{ store.brandName }} 代理端</span>
        </div>
        <div class="flex items-center gap-2">
          <RouterLink to="/login" class="ui-btn ui-btn-ghost !h-[32px] !text-xs">
            管理员登录 <ArrowRight class="h-3.5 w-3.5" />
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
            <h2 class="text-[22px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">登录代理工作台</h2>
            <p class="mt-1 text-[13px] text-[var(--mx-ink-secondary)]">输入代理商账号与密码进入自助提卡平台</p>
          </div>

          <form class="space-y-4" @submit.prevent="submit">
            <div>
              <label class="ui-label">代理账号</label>
              <input v-model="form.username" class="ui-input ui-input-lg" placeholder="请输入代理用户名" autocomplete="username" autofocus />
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
                  @click="loadCaptcha(true)"
                >
                  <div class="h-full w-full [&>svg]:h-full [&>svg]:w-full" v-html="captcha.svg" />
                </button>
                <button type="button" class="ui-btn ui-btn-secondary ui-btn-lg !w-[38px] !px-0" @click="loadCaptcha(true)">
                  <RefreshCw class="h-4 w-4" />
                </button>
              </div>
            </div>

            <button type="submit" class="ui-btn ui-btn-primary ui-btn-lg mt-2 w-full" :disabled="busy">
              <span>{{ busy ? '正在登录…' : '登录代理端' }}</span>
              <ArrowRight v-if="!busy" class="h-4 w-4" />
            </button>
          </form>

          <div class="mt-7 border-t border-[var(--mx-border-subtle)] pt-5 text-center text-xs text-[var(--mx-ink-muted)]">
            平台管理员请前往
            <RouterLink to="/login" class="font-medium text-[var(--mx-accent)] hover:underline">管理后台登录</RouterLink>
          </div>
        </div>
      </div>
    </section>
  </div>
</template>

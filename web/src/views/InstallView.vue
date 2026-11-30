<script setup lang="ts">
import { computed, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import { Shield, Check, ArrowRight, Sun, Moon, Database, KeyRound, Terminal } from 'lucide-vue-next';
import { installApi, setToken } from '@/lib/http';
import { buildCppSnippet } from '@/lib/format';
import { markSystemInstalled } from '@/router';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiSwitch from '@/ui/UiSwitch.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';

const router = useRouter();
const store = useAppStore();

const step = ref<1 | 2>(1);
const busy = ref(false);

const form = reactive({
  username: 'admin',
  password: '',
  password_confirm: '',
  site_url: '',
  seed_demo: true,
});

const result = ref<{
  demo: {
    app_id: string;
    name: string;
    sign_pub: string;
    demo_card: string;
    month_card: string;
    functions: string[];
    resource: string;
  } | null;
} | null>(null);

const cppSnippet = computed(() => {
  if (!result.value?.demo) return '';
  const d = result.value.demo;
  return buildCppSnippet(form.site_url || window.location.origin, d.app_id, d.sign_pub, d.demo_card);
});

async function finishInstall() {
  if (form.password.length < 8) return notify.error('密码至少需要 8 位');
  if (form.password !== form.password_confirm) return notify.error('两次输入的密码不一致');
  busy.value = true;
  try {
    const res = await installApi.post<{ token: string; demo: any }>('/finish', {
      username: form.username.trim(),
      password: form.password,
      site_url: form.site_url.trim(),
      seed_demo: form.seed_demo,
    });
    setToken('admin', res.token);
    markSystemInstalled();
    result.value = { demo: res.demo };
    step.value = 2;
    notify.success(`${store.brandName} 安装完成`);
  } catch (e: any) {
    notify.error(e.message || '安装失败');
  } finally {
    busy.value = false;
  }
}

async function enterDashboard() {
  await store.loadAdminSession();
  router.replace('/dashboard');
}
</script>

<template>
  <div class="grid min-h-[100dvh] lg:grid-cols-12">
    <!-- 左侧 45% 安装引导品牌面板 -->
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
            Setup Wizard · 2 步完成初始化
          </span>
          <h1 class="mt-4 text-[26px] font-semibold leading-tight tracking-[-0.025em] text-[var(--mx-ink)]">
            首次初始化安装向导
          </h1>
          <p class="mt-2.5 text-[14px] leading-relaxed text-[var(--mx-ink-secondary)]">
            单库 SQLite 零外部依赖部署，只需创建超级管理员账号即可立即进入控制台并对接客户端 SDK。
          </p>
        </div>

        <div class="space-y-5 border-l border-[var(--mx-border)] pl-5">
          <div class="space-y-1">
            <div class="flex items-center gap-2 text-[13px] font-semibold text-[var(--mx-ink)]">
              <Database class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> 单文件 SQLite 持久化
            </div>
            <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
              所有配置、会话与审计日志集中存储，后台一键热备快照且修改即时生效。
            </p>
          </div>
          <div class="space-y-1">
            <div class="flex items-center gap-2 text-[13px] font-semibold text-[var(--mx-ink)]">
              <KeyRound class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> 自动生成演示应用密钥
            </div>
            <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
              开启演示应用后将自动签发独立 ECDSA P-256 密钥对、体验卡密与云函数。
            </p>
          </div>
          <div class="space-y-1">
            <div class="flex items-center gap-2 text-[13px] font-semibold text-[var(--mx-ink)]">
              <Terminal class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> 5 行代码对接 C SDK
            </div>
            <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
              安装完成即刻生成可直接复制的 SDK 初始化配置，开箱即测。
            </p>
          </div>
        </div>
      </div>

      <div class="font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ store.brandName }} v1.0.0 · First-Time Setup</div>
    </section>

    <!-- 右侧 55% 安装表单区 -->
    <section class="flex flex-col bg-[var(--mx-surface)] lg:col-span-7">
      <div class="flex h-[56px] items-center justify-between px-6 lg:justify-end">
        <div class="flex items-center gap-2 lg:hidden">
          <div class="flex h-7 w-7 items-center justify-center rounded-[7px] bg-[var(--mx-accent)] text-white">
            <Shield class="h-4 w-4" />
          </div>
          <span class="text-sm font-semibold">{{ store.brandName }} 首次安装</span>
        </div>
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

      <div class="flex flex-1 items-center justify-center px-6 py-8">
        <div class="w-full max-w-[520px]">
          <!-- 极简 2 步指示条 -->
          <div class="mb-7 flex items-center gap-3 text-xs font-medium">
            <div
              v-for="s in [
                { n: 1, label: '1. 初始化管理员账号' },
                { n: 2, label: '2. 完成并获取接入代码' },
              ]"
              :key="s.n"
              class="flex items-center gap-2"
            >
              <span
                class="flex h-6 w-6 items-center justify-center rounded-full border font-mono text-[11px] transition-colors"
                :class="
                  step > s.n
                    ? 'border-[#15803D] bg-[#15803D] text-white'
                    : step === s.n
                      ? 'border-[var(--mx-accent)] bg-[var(--mx-accent)] text-white'
                      : 'border-[var(--mx-border)] text-[var(--mx-ink-muted)]'
                "
              >
                <Check v-if="step > s.n" class="h-3.5 w-3.5" />
                <span v-else>{{ s.n }}</span>
              </span>
              <span :class="step >= s.n ? 'text-[var(--mx-ink)]' : 'text-[var(--mx-ink-muted)]'">{{ s.label }}</span>
              <span v-if="s.n < 2" class="mx-1 h-px w-8 bg-[var(--mx-border)]" />
            </div>
          </div>

          <!-- Step 1 -->
          <form v-if="step === 1" class="space-y-4" @submit.prevent="finishInstall">
            <div>
              <h2 class="text-[20px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">创建超级管理员</h2>
              <p class="mt-1 text-[13px] text-[var(--mx-ink-secondary)]">设置后台最高权限账号与访问域名，随时可在系统设置中修改。</p>
            </div>

            <div class="grid gap-4 sm:grid-cols-2">
              <div>
                <label class="ui-label">超级管理员账号</label>
                <input v-model="form.username" class="ui-input ui-input-lg" required autofocus />
              </div>
              <div>
                <label class="ui-label">站点访问地址（可选）</label>
                <input v-model="form.site_url" class="ui-input ui-input-lg" placeholder="如 https://auth.mixrnet.com" />
              </div>
            </div>

            <div class="grid gap-4 sm:grid-cols-2">
              <div>
                <label class="ui-label">管理员密码（至少 8 位）</label>
                <input v-model="form.password" type="password" class="ui-input ui-input-lg" minlength="8" required />
              </div>
              <div>
                <label class="ui-label">确认密码</label>
                <input v-model="form.password_confirm" type="password" class="ui-input ui-input-lg" minlength="8" required />
              </div>
            </div>

            <div class="rounded-[10px] border border-[var(--mx-border)] bg-[var(--mx-surface-subtle)] p-4">
              <UiSwitch
                v-model="form.seed_demo"
                label="创建预置演示应用（demo）"
                description="自动生成独立 ECDSA P-256 验签密钥、体验卡密、云函数与示例资源，方便立即联调 SDK"
              />
            </div>

            <button type="submit" class="ui-btn ui-btn-primary ui-btn-lg w-full" :disabled="busy">
              <span>{{ busy ? '正在初始化系统…' : '完成安装并进入下一步' }}</span>
              <ArrowRight v-if="!busy" class="h-4 w-4" />
            </button>
          </form>

          <!-- Step 2 -->
          <div v-else class="space-y-5">
            <div class="rounded-[10px] border border-[#15803D]/25 bg-[#ECFDF5] p-4 dark:border-emerald-400/25 dark:bg-emerald-500/10">
              <div class="flex items-center gap-2 text-sm font-semibold text-[#15803D] dark:text-[#34D399]">
                <Check class="h-4 w-4" /> {{ store.brandName }} 安装完成
              </div>
              <p class="mt-1 text-xs text-[#15803D]/80 dark:text-emerald-300/80">
                超级管理员 <strong class="font-mono">{{ form.username }}</strong> 已就绪并自动登录。
              </p>
            </div>

            <div v-if="result?.demo" class="ui-card overflow-hidden">
              <div class="ui-card-header">
                <div class="min-w-0">
                  <h3 class="ui-card-title">演示应用 C SDK 快速接入</h3>
                  <p class="text-[11px] text-[var(--mx-ink-muted)]">复制到 sdk/cpp/main.cpp 顶部即可直接运行</p>
                </div>
                <UiCopyBtn :text="cppSnippet" label="复制配置" toast="已复制 C SDK 配置代码" variant="secondary" size="sm" />
              </div>
              <div class="ui-card-body space-y-3">
                <div class="grid gap-2 text-xs sm:grid-cols-2">
                  <div class="flex items-center justify-between rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] px-3 py-2">
                    <span class="text-[var(--mx-ink-muted)]">体验卡密</span>
                    <div class="flex items-center gap-1">
                      <span class="font-mono font-medium">{{ result.demo.demo_card }}</span>
                      <UiCopyBtn :text="result.demo.demo_card" toast="已复制体验卡密" size="xs" />
                    </div>
                  </div>
                  <div class="flex items-center justify-between rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] px-3 py-2">
                    <span class="text-[var(--mx-ink-muted)]">月卡示例</span>
                    <div class="flex items-center gap-1">
                      <span class="font-mono font-medium">{{ result.demo.month_card }}</span>
                      <UiCopyBtn :text="result.demo.month_card" toast="已复制月卡卡密" size="xs" />
                    </div>
                  </div>
                </div>
                <pre class="overflow-x-auto rounded-[8px] border border-white/10 bg-[#0F1115] p-3.5 font-mono text-[11px] leading-relaxed text-[#E5E7EB]">{{ cppSnippet }}</pre>
              </div>
            </div>

            <button type="button" class="ui-btn ui-btn-primary ui-btn-lg w-full" @click="enterDashboard">
              进入管理后台 <ArrowRight class="h-4 w-4" />
            </button>
          </div>
        </div>
      </div>
    </section>
  </div>
</template>

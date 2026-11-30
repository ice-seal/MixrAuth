<script setup lang="ts">
import { computed, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import { Shield, Check, Copy, ArrowRight, Sparkles } from 'lucide-vue-next';
import { installApi, setToken } from '@/lib/http';
import { buildCppSnippet, copyText } from '@/lib/format';
import { markSystemInstalled } from '@/router';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';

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
  <div class="flex min-h-screen flex-col items-center justify-center bg-zinc-50 px-4 py-10 dark:bg-zinc-950">
    <div class="w-full max-w-xl">
      <!-- 顶部标识 -->
      <div class="mb-6 text-center">
        <div class="mx-auto flex h-11 w-11 items-center justify-center rounded-xl bg-zinc-900 text-white shadow-sm dark:bg-zinc-100 dark:text-zinc-900">
          <Shield class="h-5 w-5" />
        </div>
        <h1 class="mt-3 text-xl font-semibold tracking-tight text-zinc-900 dark:text-zinc-100">{{ store.brandName }} 首次安装</h1>
        <p class="mt-1 text-sm text-zinc-500">云端软件授权平台 · 初始化管理员账号即可开始使用</p>
      </div>

      <!-- 极简 2 步指示 -->
      <div class="mb-6 flex items-center justify-center gap-3 text-xs font-medium">
        <div
          v-for="s in [
            { n: 1, label: '初始化账号' },
            { n: 2, label: '完成接入' },
          ]"
          :key="s.n"
          class="flex items-center gap-2"
        >
          <span
            class="flex h-6 w-6 items-center justify-center rounded-full border text-[11px]"
            :class="
              step > s.n
                ? 'border-emerald-600 bg-emerald-600 text-white'
                : step === s.n
                  ? 'border-zinc-900 bg-zinc-900 text-white dark:border-zinc-100 dark:bg-zinc-100 dark:text-zinc-900'
                  : 'border-zinc-300 text-zinc-400 dark:border-zinc-700'
            "
          >
            <Check v-if="step > s.n" class="h-3.5 w-3.5" />
            <span v-else>{{ s.n }}</span>
          </span>
          <span :class="step >= s.n ? 'text-zinc-900 dark:text-zinc-100' : 'text-zinc-400'">{{ s.label }}</span>
          <span v-if="s.n < 2" class="mx-1 h-px w-8 bg-zinc-200 dark:bg-zinc-800" />
        </div>
      </div>

      <!-- 卡片主体 -->
      <div class="ui-card p-6 sm:p-7">
        <!-- Step 1: 初始化账号 -->
        <form v-if="step === 1" class="space-y-4" @submit.prevent="finishInstall">
          <div class="grid gap-4 sm:grid-cols-2">
            <div>
              <label class="mb-1.5 block text-sm font-medium">超级管理员账号</label>
              <input v-model="form.username" class="ui-input" required autofocus />
            </div>
            <div>
              <label class="mb-1.5 block text-sm font-medium">站点访问域名（可选）</label>
              <input v-model="form.site_url" class="ui-input" placeholder="如 https://auth.mixrnet.com" />
            </div>
          </div>

          <div class="grid gap-4 sm:grid-cols-2">
            <div>
              <label class="mb-1.5 block text-sm font-medium">管理员密码</label>
              <input v-model="form.password" type="password" class="ui-input" placeholder="至少 8 位" required />
            </div>
            <div>
              <label class="mb-1.5 block text-sm font-medium">确认密码</label>
              <input v-model="form.password_confirm" type="password" class="ui-input" placeholder="再次输入密码" required />
            </div>
          </div>

          <!-- 预置演示应用开关 -->
          <label class="flex cursor-pointer items-start gap-3 rounded-xl border border-zinc-200 bg-zinc-50/70 p-3.5 dark:border-zinc-800 dark:bg-zinc-900/50">
            <input v-model="form.seed_demo" type="checkbox" class="mt-0.5 h-4 w-4 rounded accent-zinc-900 dark:accent-zinc-100" />
            <div class="text-sm">
              <div class="flex items-center gap-1.5 font-medium text-zinc-900 dark:text-zinc-100">
                <Sparkles class="h-3.5 w-3.5 text-amber-500" />
                预置演示应用 <code class="font-mono text-xs">demo</code>（推荐）
              </div>
              <p class="mt-0.5 text-xs text-zinc-500">
                自动生成 100 点体验卡、示例云函数（add_fn / quote）、远程变量与测试资源，安装完直接复制 4 行代码即可跑通 C++ SDK。
              </p>
            </div>
          </label>

          <button type="submit" class="ui-btn ui-btn-primary w-full" :disabled="busy">
            {{ busy ? '正在初始化…' : '完成安装' }}
            <ArrowRight class="h-4 w-4" />
          </button>
        </form>

        <!-- Step 2: 完成接入 -->
        <div v-else class="space-y-5">
          <div class="flex items-center gap-3 rounded-xl border border-emerald-200 bg-emerald-50/70 p-4 dark:border-emerald-900/60 dark:bg-emerald-950/30">
            <div class="flex h-8 w-8 shrink-0 items-center justify-center rounded-full bg-emerald-600 text-white">
              <Check class="h-4 w-4" />
            </div>
            <div>
              <p class="text-sm font-semibold text-emerald-900 dark:text-emerald-200">安装成功！</p>
              <p class="text-xs text-emerald-700 dark:text-emerald-400">安装入口已自动锁定，系统已为你签发登录态。</p>
            </div>
          </div>

          <div v-if="result?.demo" class="space-y-3">
            <div class="flex items-center justify-between">
              <p class="text-sm font-semibold">C++ SDK 快速测试配置（直接粘贴到 sdk/cpp/main.cpp 顶部）</p>
              <button class="ui-btn ui-btn-secondary !px-2.5 !py-1 text-xs" @click="copyText(cppSnippet, '已复制 4 行 C++ SDK 配置')">
                <Copy class="h-3.5 w-3.5" /> 一键复制
              </button>
            </div>
            <pre class="overflow-x-auto rounded-xl border border-zinc-200 bg-zinc-950 p-4 font-mono text-xs leading-relaxed text-zinc-100 dark:border-zinc-800">{{ cppSnippet }}</pre>
            <div class="grid gap-2 text-xs text-zinc-500 sm:grid-cols-2">
              <div class="rounded-lg bg-zinc-100/80 px-3 py-2 dark:bg-zinc-900">
                演示点卡：<code class="font-mono font-medium text-zinc-900 dark:text-zinc-100">{{ result.demo.demo_card }}</code>
              </div>
              <div class="rounded-lg bg-zinc-100/80 px-3 py-2 dark:bg-zinc-900">
                预置能力：<span class="text-zinc-700 dark:text-zinc-300">add_fn、quote、sample.bin、24h 试用</span>
              </div>
            </div>
          </div>

          <button class="ui-btn ui-btn-primary w-full" @click="enterDashboard">
            进入管理后台
            <ArrowRight class="h-4 w-4" />
          </button>
        </div>
      </div>
    </div>
  </div>
</template>

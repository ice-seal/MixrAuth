<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import { Shield, RefreshCw } from 'lucide-vue-next';
import { adminApi, HttpError, setToken } from '@/lib/http';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';

const router = useRouter();
const store = useAppStore();

const form = reactive({ username: '', password: '', captcha_code: '' });
const captcha = ref<{ required: boolean; id?: string; svg?: string }>({ required: false });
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
    if (e instanceof HttpError && e.data?.captcha_required) {
      form.captcha_code = '';
      await loadCaptcha(true);
    } else if (captcha.value.required) {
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
  <div class="flex min-h-screen items-center justify-center bg-zinc-50 px-4 dark:bg-zinc-950">
    <div class="w-full max-w-sm">
      <div class="mb-6 text-center">
        <div class="mx-auto flex h-11 w-11 items-center justify-center rounded-xl bg-zinc-900 text-white dark:bg-zinc-100 dark:text-zinc-900">
          <Shield class="h-5 w-5" />
        </div>
        <h1 class="mt-3 text-xl font-semibold tracking-tight">{{ store.brandName }} 管理后台</h1>
        <p class="mt-1 text-xs text-zinc-500">软件授权与云端验证控制台</p>
      </div>

      <form class="ui-card space-y-4 p-6" @submit.prevent="submit">
        <div>
          <label class="mb-1.5 block text-xs font-medium text-zinc-600 dark:text-zinc-400">管理员账号</label>
          <input v-model="form.username" class="ui-input" autocomplete="username" autofocus />
        </div>
        <div>
          <label class="mb-1.5 block text-xs font-medium text-zinc-600 dark:text-zinc-400">密码</label>
          <input v-model="form.password" type="password" class="ui-input" autocomplete="current-password" />
        </div>
        <div v-if="captcha.required && captcha.svg">
          <label class="mb-1.5 block text-xs font-medium text-zinc-600 dark:text-zinc-400">图形验证码</label>
          <div class="flex items-center gap-2">
            <input v-model="form.captcha_code" class="ui-input font-mono uppercase" placeholder="4 位字符" maxlength="6" />
            <button
              type="button"
              class="shrink-0 overflow-hidden rounded-lg border border-zinc-200 dark:border-zinc-700 cursor-pointer"
              title="点击刷新验证码"
              @click="loadCaptcha(true)"
            >
              <div class="h-10 w-[120px]" v-html="captcha.svg" />
            </button>
            <button type="button" class="ui-btn ui-btn-ghost !p-2" @click="loadCaptcha(true)">
              <RefreshCw class="h-4 w-4" />
            </button>
          </div>
        </div>
        <button type="submit" class="ui-btn ui-btn-primary w-full" :disabled="busy">
          {{ busy ? '登录中…' : '登录后台' }}
        </button>
      </form>

      <p class="mt-4 text-center text-xs text-zinc-500">
        代理商请前往
        <RouterLink to="/agent/login" class="font-medium text-zinc-900 underline underline-offset-4 dark:text-zinc-200">代理端登录</RouterLink>
      </p>
    </div>
  </div>
</template>

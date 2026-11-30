<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import { Download, Save, KeyRound } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';

const store = useAppStore();
const saving = ref(false);
const backingUp = ref(false);

const form = reactive({
  brand_name: 'MixrAuth',
  site_url: '',
  login_captcha: 'auto' as 'off' | 'auto' | 'always',
  log_retention_days: 30,
  log_retention_op_days: 365,
});

const pwd = reactive({ old_password: '', new_password: '', confirm: '' });

onMounted(async () => {
  const s = await adminApi.get<typeof form>('/settings');
  Object.assign(form, s);
  store.setBrandName(s.brand_name);
});

async function saveSettings() {
  if (!form.brand_name.trim()) return notify.error('品牌名称不能为空');
  saving.value = true;
  try {
    const next = await adminApi.put<typeof form>('/settings', form);
    Object.assign(form, next);
    store.siteUrl = next.site_url;
    store.setBrandName(next.brand_name);
    notify.success('设置已保存并实时生效（无需重启服务）');
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

async function downloadBackup() {
  backingUp.value = true;
  try {
    await adminApi.download('POST', '/backup/download', 'mixrauth-backup.db');
    notify.success('数据库热备快照已开始下载');
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    backingUp.value = false;
  }
}

async function changePassword() {
  if (pwd.new_password.length < 8) return notify.error('新密码至少 8 位');
  if (pwd.new_password !== pwd.confirm) return notify.error('两次输入的新密码不一致');
  try {
    await adminApi.post('/password', { old_password: pwd.old_password, new_password: pwd.new_password });
    notify.success('密码修改成功，请重新登录');
    Object.assign(pwd, { old_password: '', new_password: '', confirm: '' });
  } catch (e: any) {
    notify.error(e.message);
  }
}
</script>

<template>
  <div class="max-w-2xl space-y-6">
    <div>
      <h1 class="text-lg font-semibold tracking-tight">系统设置</h1>
      <p class="text-xs text-zinc-500">所有配置均持久化在 SQLite 数据库中，修改即时生效，无需重启服务</p>
    </div>

    <!-- 基础系统设置 -->
    <form class="ui-card space-y-4 p-5" @submit.prevent="saveSettings">
      <h2 class="text-sm font-semibold">常规配置</h2>
      <div class="grid gap-4 sm:grid-cols-2">
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-600 dark:text-zinc-400">品牌名称</label>
          <input
            v-model="form.brand_name"
            class="ui-input"
            maxlength="40"
            placeholder="如 MixrAuth"
            :disabled="!store.isSuper"
          />
          <p class="mt-1 text-[11px] text-zinc-400">显示在管理后台、代理端、登录页与浏览器标签标题。</p>
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-600 dark:text-zinc-400">站点访问域名</label>
          <input v-model="form.site_url" class="ui-input" placeholder="如 https://auth.mixrnet.com" :disabled="!store.isSuper" />
          <p class="mt-1 text-[11px] text-zinc-400">用于自动生成 SDK 接入地址；反代与 Cloudflare IP 识别已内置。</p>
        </div>
      </div>

      <div>
        <label class="mb-1 block text-xs font-medium text-zinc-600 dark:text-zinc-400">后台与代理登录图形验证码</label>
        <select v-model="form.login_captcha" class="ui-input max-w-xs" :disabled="!store.isSuper">
          <option value="auto">自动（连续输错 3 次后触发，推荐）</option>
          <option value="always">始终开启</option>
          <option value="off">关闭</option>
        </select>
      </div>

      <div class="grid gap-4 sm:grid-cols-2">
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-600 dark:text-zinc-400">客户端业务日志留存（天，0 不清理）</label>
          <input v-model.number="form.log_retention_days" type="number" min="0" max="3650" class="ui-input font-mono" :disabled="!store.isSuper" />
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-600 dark:text-zinc-400">管理操作审计留存（天，0 不清理）</label>
          <input v-model.number="form.log_retention_op_days" type="number" min="0" max="3650" class="ui-input font-mono" :disabled="!store.isSuper" />
        </div>
      </div>

      <div v-if="store.isSuper" class="flex justify-end pt-1">
        <button type="submit" class="ui-btn ui-btn-primary text-xs" :disabled="saving">
          <Save class="h-3.5 w-3.5" /> {{ saving ? '保存中…' : '保存设置' }}
        </button>
      </div>
    </form>

    <!-- 一键数据库热备 -->
    <div v-if="store.isSuper" class="ui-card flex flex-wrap items-center justify-between gap-4 p-5">
      <div>
        <h2 class="text-sm font-semibold">数据库快照备份</h2>
        <p class="mt-0.5 text-xs text-zinc-500">包含全部应用、各应用独立签名密钥、卡密、代理与系统配置（单文件热备，不影响线上读写）</p>
      </div>
      <button class="ui-btn ui-btn-secondary text-xs" :disabled="backingUp" @click="downloadBackup">
        <Download class="h-3.5 w-3.5" /> {{ backingUp ? '正在打包…' : '一键下载 .db 快照' }}
      </button>
    </div>

    <!-- 修改密码 -->
    <form class="ui-card space-y-3.5 p-5" @submit.prevent="changePassword">
      <h2 class="flex items-center gap-1.5 text-sm font-semibold"><KeyRound class="h-4 w-4" /> 修改当前管理员密码</h2>
      <div class="grid gap-3 sm:grid-cols-3">
        <input v-model="pwd.old_password" type="password" class="ui-input text-xs" placeholder="原密码" />
        <input v-model="pwd.new_password" type="password" class="ui-input text-xs" placeholder="新密码（至少 8 位）" />
        <input v-model="pwd.confirm" type="password" class="ui-input text-xs" placeholder="确认新密码" />
      </div>
      <div class="flex justify-end">
        <button type="submit" class="ui-btn ui-btn-secondary text-xs">更新密码</button>
      </div>
    </form>
  </div>
</template>

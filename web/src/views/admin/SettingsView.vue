<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import { Download, Save, KeyRound, Database } from 'lucide-vue-next';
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
  <div class="max-w-3xl space-y-5">
    <div class="min-h-[40px]">
      <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">系统设置</h1>
      <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">所有配置持久化在 SQLite 数据库中，修改即时生效，无需重启服务</p>
    </div>

    <!-- 1. 常规配置（标准三段式卡片） -->
    <form class="ui-card" @submit.prevent="saveSettings">
      <div class="ui-card-header">
        <h2 class="ui-card-title">常规配置</h2>
        <span class="text-xs text-[var(--mx-ink-muted)]">全平台全局生效</span>
      </div>
      <div class="ui-card-body space-y-4">
        <div class="grid gap-4 sm:grid-cols-2">
          <div>
            <label class="ui-label">品牌名称</label>
            <input
              v-model="form.brand_name"
              class="ui-input"
              maxlength="40"
              placeholder="如 MixrAuth"
              :disabled="!store.isSuper"
            />
            <p class="mt-1 text-[11px] text-[var(--mx-ink-muted)]">显示在管理后台、代理端、登录页与浏览器标签标题。</p>
          </div>
          <div>
            <label class="ui-label">站点访问域名</label>
            <input v-model="form.site_url" class="ui-input" placeholder="如 https://auth.mixrnet.com" :disabled="!store.isSuper" />
            <p class="mt-1 text-[11px] text-[var(--mx-ink-muted)]">用于生成 SDK 接入地址；反代与 Cloudflare IP 识别已内置。</p>
          </div>
        </div>

        <div>
          <label class="ui-label">后台与代理登录图形验证码</label>
          <select v-model="form.login_captcha" class="ui-input max-w-sm" :disabled="!store.isSuper">
            <option value="auto">自动（连续输错 3 次后触发，推荐）</option>
            <option value="always">始终开启</option>
            <option value="off">关闭</option>
          </select>
        </div>

        <div class="grid gap-4 sm:grid-cols-2">
          <div>
            <label class="ui-label">客户端业务日志留存（天，0 不清理）</label>
            <input v-model.number="form.log_retention_days" type="number" min="0" max="3650" class="ui-input font-mono" :disabled="!store.isSuper" />
          </div>
          <div>
            <label class="ui-label">管理操作审计留存（天，0 不清理）</label>
            <input v-model.number="form.log_retention_op_days" type="number" min="0" max="3650" class="ui-input font-mono" :disabled="!store.isSuper" />
          </div>
        </div>
      </div>
      <div v-if="store.isSuper" class="ui-card-footer justify-end">
        <button type="submit" class="ui-btn ui-btn-primary" :disabled="saving">
          <Save class="h-3.5 w-3.5" /> {{ saving ? '保存中…' : '保存设置' }}
        </button>
      </div>
    </form>

    <!-- 2. 一键数据库热备 -->
    <section v-if="store.isSuper" class="ui-card">
      <div class="ui-card-header">
        <div class="flex items-center gap-2">
          <Database class="h-4 w-4 text-[var(--mx-accent)]" />
          <h2 class="ui-card-title">数据库快照热备</h2>
        </div>
        <button type="button" class="ui-btn ui-btn-secondary ui-btn-sm" :disabled="backingUp" @click="downloadBackup">
          <Download class="h-3.5 w-3.5" /> {{ backingUp ? '正在打包…' : '下载 .db 快照' }}
        </button>
      </div>
      <div class="ui-card-body">
        <p class="text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
          导出包含全部应用、各应用独立 ECDSA 签名密钥、卡密、代理账本与系统设置的单文件 SQLite 完整热备快照，过程不阻塞线上客户端验签与心跳读写。
        </p>
      </div>
    </section>

    <!-- 3. 修改密码 -->
    <form class="ui-card" @submit.prevent="changePassword">
      <div class="ui-card-header">
        <div class="flex items-center gap-2">
          <KeyRound class="h-4 w-4 text-[var(--mx-accent)]" />
          <h2 class="ui-card-title">修改当前管理员密码</h2>
        </div>
      </div>
      <div class="ui-card-body grid gap-3.5 sm:grid-cols-3">
        <div>
          <label class="ui-label">原密码</label>
          <input v-model="pwd.old_password" type="password" class="ui-input" placeholder="输入当前密码" />
        </div>
        <div>
          <label class="ui-label">新密码</label>
          <input v-model="pwd.new_password" type="password" class="ui-input" placeholder="至少 8 位" />
        </div>
        <div>
          <label class="ui-label">确认新密码</label>
          <input v-model="pwd.confirm" type="password" class="ui-input" placeholder="再次输入新密码" />
        </div>
      </div>
      <div class="ui-card-footer justify-end">
        <button type="submit" class="ui-btn ui-btn-secondary">更新密码</button>
      </div>
    </form>
  </div>
</template>

<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import {
  NCard,
  NGrid,
  NGridItem,
  NForm,
  NFormItem,
  NInput,
  NInputNumber,
  NSelect,
  NButton,
  NIcon,
  NScrollbar,
} from 'naive-ui';
import { Download, Save } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';

const store = useAppStore();
const saving = ref(false);
const backingUp = ref(false);
const changingPwd = ref(false);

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
  changingPwd.value = true;
  try {
    await adminApi.post('/password', { old_password: pwd.old_password, new_password: pwd.new_password });
    notify.success('密码修改成功，请重新登录');
    Object.assign(pwd, { old_password: '', new_password: '', confirm: '' });
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    changingPwd.value = false;
  }
}

const captchaOptions = [
  { label: '自动（连续输错 3 次后触发，推荐）', value: 'auto' },
  { label: '始终开启', value: 'always' },
  { label: '关闭', value: 'off' },
];
</script>

<template>
  <NScrollbar style="height: 100%;" content-style="min-height: 100%; display: flex; flex-direction: column; gap: 14px;">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">系统设置</h1>
        <p class="page-head-sub">所有配置持久化在 SQLite 数据库中，修改即时生效，无需重启服务</p>
      </div>
    </div>

    <!-- 14:10 等高双栏（左侧宽表单遵循 label-placement="left" 固定 130px 标尺） -->
    <NGrid cols="1 l:24" responsive="screen" :x-gap="14" :y-gap="14">
      <NGridItem span="1 l:14">
        <NCard title="常规配置" bordered class="eq-card">
          <template #header-extra>
            <span class="muted" style="font-size: 12px;">全平台全局生效</span>
          </template>

          <NForm label-placement="left" :label-width="136" label-align="left">
            <NFormItem label="品牌名称">
              <NInput v-model:value="form.brand_name" :maxlength="40" placeholder="如 MixrAuth" :disabled="!store.isSuper" />
            </NFormItem>
            <NFormItem label="站点访问域名">
              <NInput v-model:value="form.site_url" placeholder="如 https://auth.mixrnet.com" :disabled="!store.isSuper" />
            </NFormItem>
            <NFormItem label="登录图形验证码">
              <NSelect v-model:value="form.login_captcha" :options="captchaOptions" :disabled="!store.isSuper" />
            </NFormItem>
            <NFormItem label="业务日志留存(天)">
              <NInputNumber v-model:value="form.log_retention_days" :min="0" :max="3650" :disabled="!store.isSuper" style="width: 100%;" />
            </NFormItem>
            <NFormItem label="审计日志留存(天)" :show-feedback="false">
              <NInputNumber v-model:value="form.log_retention_op_days" :min="0" :max="3650" :disabled="!store.isSuper" style="width: 100%;" />
            </NFormItem>
          </NForm>

          <template #footer>
            <div class="flex-between">
              <span class="muted" style="font-size: 12px;">0 表示永久留存不自动清理</span>
              <NButton v-if="store.isSuper" type="primary" :loading="saving" @click="saveSettings">
                <template #icon><NIcon :size="14"><Save /></NIcon></template>
                保存设置
              </NButton>
            </div>
          </template>
        </NCard>
      </NGridItem>

      <NGridItem span="1 l:10">
        <div class="flex-col" style="height: 100%; gap: 14px;">
          <NCard v-if="store.isSuper" title="数据库快照热备" bordered class="eq-card" style="height: auto;">
            <template #header-extra>
              <NButton size="small" secondary :loading="backingUp" @click="downloadBackup">
                <template #icon><NIcon :size="14"><Download /></NIcon></template>
                下载 .db 快照
              </NButton>
            </template>
            <p class="text-secondary" style="margin: 0; font-size: 13px; line-height: 1.65;">
              导出包含全部应用、各应用独立 ECDSA 签名密钥、卡密、代理账本与系统设置的单文件 SQLite 完整热备快照，过程不阻塞线上客户端验签与心跳读写。
            </p>
          </NCard>

          <NCard title="修改当前管理员密码" bordered class="eq-card" style="flex: 1;">
            <NForm label-placement="top">
              <NFormItem label="原密码">
                <NInput v-model:value="pwd.old_password" type="password" show-password-on="click" placeholder="输入当前密码" />
              </NFormItem>
              <NFormItem label="新密码（至少 8 位）">
                <NInput v-model:value="pwd.new_password" type="password" show-password-on="click" placeholder="输入新密码" />
              </NFormItem>
              <NFormItem label="确认新密码" :show-feedback="false">
                <NInput v-model:value="pwd.confirm" type="password" show-password-on="click" placeholder="再次输入新密码" />
              </NFormItem>
            </NForm>
            <template #footer>
              <div style="display: flex; justify-content: flex-end;">
                <NButton secondary :loading="changingPwd" @click="changePassword">更新密码</NButton>
              </div>
            </template>
          </NCard>
        </div>
      </NGridItem>
    </NGrid>
  </NScrollbar>
</template>

<script setup lang="ts">
import { computed, onMounted, reactive, ref } from 'vue';
import { useRouter } from 'vue-router';
import {
  NAlert,
  NCard,
  NForm,
  NFormItem,
  NInput,
  NInputNumber,
  NSelect,
  NButton,
  NIcon,
  NScrollbar,
  NTag,
} from 'naive-ui';
import { ArrowRight, Download, Save, ShieldCheck } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { useAppStore, useAuthStore } from '@/store';
import { notify } from '@/ui/toast';

const router = useRouter();
const store = useAppStore();
const authStore = useAuthStore();
const canWriteSettings = computed(() => authStore.hasPerm('settings:write'));
const saving = ref(false);
const backingUp = ref(false);
const serverVersion = ref(authStore.userInfo?.version || '');

const form = reactive({
  brand_name: 'MixrAuth',
  site_url: '',
  login_captcha: 'auto' as 'off' | 'auto' | 'always',
  log_retention_days: 30,
  log_retention_op_days: 365,
});

onMounted(async () => {
  try {
    const s = await consoleApi.get<typeof form & { version?: string }>('/settings');
    Object.assign(form, {
      brand_name: s.brand_name,
      site_url: s.site_url,
      login_captcha: s.login_captcha,
      log_retention_days: s.log_retention_days,
      log_retention_op_days: s.log_retention_op_days,
    });
    if (s.version) serverVersion.value = s.version;
    store.setBrandName(s.brand_name);
    store.setSiteUrl(s.site_url);
  } catch (e: any) {
    notify.error(e.message || '加载系统设置失败');
  }
});

async function saveSettings() {
  if (!form.brand_name.trim()) return notify.error('品牌名称不能为空');
  saving.value = true;
  try {
    const payload = {
      brand_name: form.brand_name.trim(),
      site_url: form.site_url.trim(),
      login_captcha: form.login_captcha,
      log_retention_days: Math.max(0, Math.floor(form.log_retention_days ?? 0)),
      log_retention_op_days: Math.max(0, Math.floor(form.log_retention_op_days ?? 0)),
    };
    const next = await consoleApi.put<typeof form & { version?: string }>('/settings', payload);
    Object.assign(form, {
      brand_name: next.brand_name,
      site_url: next.site_url,
      login_captcha: next.login_captcha,
      log_retention_days: next.log_retention_days,
      log_retention_op_days: next.log_retention_op_days,
    });
    if (next.version) serverVersion.value = next.version;
    store.setSiteUrl(next.site_url);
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
    await consoleApi.download('POST', '/backup/download', 'mixrauth-backup.db');
    notify.success('数据库热备快照已开始下载');
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    backingUp.value = false;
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
        <div class="flex-row" style="gap: 8px;">
          <h1 class="page-head-title">系统设置</h1>
          <NTag v-if="serverVersion" size="small" :bordered="false" type="info" class="mono">v{{ serverVersion }}</NTag>
        </div>
        <p class="page-head-sub">全局品牌、站点地址、验证码策略与日志留存配置，保存后即时生效</p>
      </div>
    </div>

    <NAlert v-if="!canWriteSettings" type="info" :show-icon="false">
      当前账号为只读查看权限，仅具备系统设置写权限的超级管理员可修改平台配置或导出数据库备份。
    </NAlert>

    <!-- 严格 50% 中轴等高双栏：所有卡片操作统一收口至 #footer 右下角 -->
    <div class="grid-2-col" style="flex: 1; min-height: 0; align-items: stretch;">
      <NCard title="常规配置" bordered class="eq-card">
        <template #header-extra>
          <span class="muted" style="font-size: 12px;">全平台全局生效</span>
        </template>

        <NForm label-placement="top">
          <NFormItem label="品牌名称">
            <NInput v-model:value="form.brand_name" :maxlength="40" placeholder="如 MixrAuth" :disabled="!canWriteSettings" />
          </NFormItem>
          <NFormItem label="站点访问域名">
            <NInput v-model:value="form.site_url" placeholder="如 https://auth.mixrnet.com" :disabled="!canWriteSettings" />
          </NFormItem>
          <NFormItem label="登录图形验证码">
            <NSelect v-model:value="form.login_captcha" :options="captchaOptions" :disabled="!canWriteSettings" />
          </NFormItem>
          <div class="form-grid-2">
            <NFormItem label="业务日志留存（天）" :show-feedback="false">
              <NInputNumber v-model:value="form.log_retention_days" :min="0" :max="3650" :disabled="!canWriteSettings" style="width: 100%;" />
            </NFormItem>
            <NFormItem label="审计日志留存（天）" :show-feedback="false">
              <NInputNumber v-model:value="form.log_retention_op_days" :min="0" :max="3650" :disabled="!canWriteSettings" style="width: 100%;" />
            </NFormItem>
          </div>
        </NForm>

        <template #footer>
          <div class="flex-between">
            <span class="muted" style="font-size: 12px;">0 表示永久留存不自动清理</span>
            <NButton v-if="canWriteSettings" type="primary" size="small" :loading="saving" @click="saveSettings">
              <template #icon><NIcon :size="14"><Save /></NIcon></template>
              保存设置
            </NButton>
          </div>
        </template>
      </NCard>

      <div class="flex-col" style="height: 100%; gap: 14px; min-width: 0;">
        <NCard v-if="canWriteSettings" title="数据库快照热备" bordered class="eq-card" style="height: auto;">
          <template #header-extra>
            <span class="mono muted" style="font-size: 12px;">SQLite WAL</span>
          </template>
          <p class="text-secondary" style="margin: 0; font-size: 13px; line-height: 1.65;">
            导出包含全部应用、独立 ECDSA 签名密钥、卡密、代理账本与系统设置的单文件 SQLite 完整热备快照，过程不阻塞线上验签与心跳读写。
          </p>
          <p class="muted" style="margin: 8px 0 0; font-size: 12px; line-height: 1.55;">
            提示：云端静态资源文件的二进制实体存储在服务端 <code class="mono">data/blobs/</code> 目录，整站迁移时请连同该目录一起备份。
          </p>
          <template #footer>
            <div class="flex-between">
              <span class="muted" style="font-size: 12px;">热备导出不影响客户端在线校验</span>
              <NButton size="small" secondary :loading="backingUp" @click="downloadBackup">
                <template #icon><NIcon :size="14"><Download /></NIcon></template>
                下载 .db 快照
              </NButton>
            </div>
          </template>
        </NCard>

        <NCard title="个人账号与密码安全" bordered class="eq-card" style="flex: 1;">
          <template #header-extra>
            <NTag size="small" :bordered="false" type="primary">{{ authStore.roleLabel }}</NTag>
          </template>
          <div class="soft-panel flex-row" style="gap: 10px; padding: 12px 14px;">
            <NIcon :size="18" class="text-primary"><ShieldCheck /></NIcon>
            <div style="font-size: 13px; line-height: 1.6;">
              <div>当前登录账号：<strong class="mono">{{ authStore.userInfo?.username }}</strong></div>
              <div class="muted" style="font-size: 12px;">
                个人资料查看、登录密码修改与会话安全管理已统一收口至「账号与安全」中心。
              </div>
            </div>
          </div>
          <template #footer>
            <div class="flex-between">
              <span class="muted" style="font-size: 12px;">修改密码后将自动退出并重新验证</span>
              <NButton size="small" secondary type="primary" @click="router.push('/user-center')">
                前往账号与安全
                <template #icon><NIcon :size="14"><ArrowRight /></NIcon></template>
              </NButton>
            </div>
          </template>
        </NCard>
      </div>
    </div>
  </NScrollbar>
</template>

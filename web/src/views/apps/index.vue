<script setup lang="ts">
import type { FormInst, FormRules } from 'naive-ui';
import { Plus, RefreshCw } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { buildCppSnippet, fmtDuration, fmtTime } from '@/lib/format';
import { useAppStore, useAuthStore, type AppItem } from '@/store';
import { confirmAction, notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

const store = useAppStore();
const authStore = useAuthStore();
const router = useRouter();
const canWriteApps = computed(() => authStore.hasPerm('apps:write'));
const canDeleteApps = computed(() => authStore.hasPerm('apps:delete'));

const APP_GRADIENTS = [
  'linear-gradient(145deg, #0A84FF, #0058CC)',
  'linear-gradient(145deg, #5E5CE6, #3634A3)',
  'linear-gradient(145deg, #30D158, #1E9E3E)',
  'linear-gradient(145deg, #FF9F0A, #CC6E00)',
  'linear-gradient(145deg, #30B0C7, #1C7D91)',
  'linear-gradient(145deg, #BF5AF2, #8931B8)',
];

function appGlyphGradient(appId: string): string {
  let h = 0;
  for (let i = 0; i < appId.length; i += 1) {
    h = (h * 31 + appId.charCodeAt(i)) >>> 0;
  }
  return APP_GRADIENTS[h % APP_GRADIENTS.length];
}

function appGlyphText(a: AppItem): string {
  const s = (a.name || a.app_id || 'AP').trim();
  return s.slice(0, 2).toUpperCase();
}

function enterAppWorkspace(a: AppItem) {
  store.setCurrentAppId(a.app_id);
  router.push('/dashboard');
}

// 创建/编辑应用
const editOpen = ref(false);
const saving = ref(false);
const editingAppId = ref<string | null>(null);
const appFormRef = ref<FormInst | null>(null);
const appForm = reactive({
  app_id: '',
  name: '',
  status: 'enabled' as 'enabled' | 'disabled' | 'maintenance',
  maintenance_msg: '',
  latest_version: '1.0.0',
  min_version: '',
  force_update: false,
  update_url: '',
  update_notes: '',
  update_md5: '',
  heartbeat_interval: 30,
  allow_multi_login: false,
  max_unbinds: 3,
  unbind_deduct_hours: 0,
  trial_enabled: false,
  trial_seconds: 86400,
  integrity_mode: 'off' as 'off' | 'log' | 'enforce',
});
const appFormRules = computed<FormRules>(() => ({
  app_id: editingAppId.value
    ? []
    : [{ required: true, message: '请填写应用标识 (app_id)', trigger: ['blur', 'input'] }],
  name: [{ required: true, message: '请填写应用名称', trigger: ['blur', 'input'] }],
}));

function openCreate() {
  editingAppId.value = null;
  Object.assign(appForm, {
    app_id: '',
    name: '',
    status: 'enabled',
    maintenance_msg: '',
    latest_version: '1.0.0',
    min_version: '',
    force_update: false,
    update_url: '',
    update_notes: '',
    update_md5: '',
    heartbeat_interval: 30,
    allow_multi_login: false,
    max_unbinds: 3,
    unbind_deduct_hours: 0,
    trial_enabled: false,
    trial_seconds: 86400,
    integrity_mode: 'off',
  });
  editOpen.value = true;
  nextTick(() => appFormRef.value?.restoreValidation());
}

function openEdit(a: AppItem) {
  editingAppId.value = a.app_id;
  Object.assign(appForm, {
    app_id: a.app_id,
    name: a.name,
    status: a.status,
    maintenance_msg: a.maintenance_msg,
    latest_version: a.latest_version,
    min_version: a.min_version,
    force_update: Boolean(a.force_update),
    update_url: a.update_url,
    update_notes: a.update_notes,
    update_md5: a.update_md5,
    heartbeat_interval: a.heartbeat_interval,
    allow_multi_login: Boolean(a.allow_multi_login),
    max_unbinds: a.max_unbinds,
    unbind_deduct_hours: a.unbind_deduct_hours,
    trial_enabled: Boolean(a.trial_enabled),
    trial_seconds: a.trial_seconds,
    integrity_mode: a.integrity_mode,
  });
  editOpen.value = true;
  nextTick(() => appFormRef.value?.restoreValidation());
}

async function saveApp() {
  try {
    await appFormRef.value?.validate();
  } catch {
    return;
  }
  saving.value = true;
  const cleanPayload = {
    ...appForm,
    app_id: appForm.app_id.trim(),
    name: appForm.name.trim(),
    heartbeat_interval: Math.max(5, Math.min(3600, Math.floor(appForm.heartbeat_interval ?? 30))),
    max_unbinds: Math.max(-1, Math.min(1000, Math.floor(appForm.max_unbinds ?? 3))),
    unbind_deduct_hours: Math.max(0, Number(appForm.unbind_deduct_hours ?? 0)),
    trial_seconds: Math.max(60, Math.floor(appForm.trial_seconds ?? 86400)),
  };
  try {
    if (editingAppId.value) {
      const { app_id: _, ...patch } = cleanPayload;
      await consoleApi.put(`/apps/${encodeURIComponent(editingAppId.value)}`, patch);
      notify.success('应用配置已保存');
    } else {
      await consoleApi.post('/apps', cleanPayload);
      notify.success('应用创建成功，已生成独立 ECDSA P-256 密钥与默认卡种');
    }
    editOpen.value = false;
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

async function toggleFreeze(a: AppItem) {
  const isFrozen = !!a.frozen_at;
  const ok = await confirmAction({
    title: isFrozen ? `解冻应用「${a.name}」` : `全局冻结应用「${a.name}」`,
    message: isFrozen
      ? '解冻后将自动补偿该应用全部冻结期间的卡密剩余时长。'
      : '冻结期间所有用户无法登录且在线会话将被下线，卡密剩余时间暂停计时，解冻后自动补回。',
    confirmText: isFrozen ? '确认解冻' : '确认冻结',
    danger: !isFrozen,
  });
  if (!ok) return;
  try {
    await consoleApi.post(`/apps/${encodeURIComponent(a.app_id)}/${isFrozen ? 'unfreeze' : 'freeze'}`);
    notify.success(isFrozen ? '应用已解冻' : '应用已全局冻结');
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function removeApp(a: AppItem) {
  const ok = await confirmAction({
    title: `删除应用「${a.name}」`,
    message: `此操作将级联删除应用 ${a.app_id} 下的全部卡密、云函数、变量、资源与公告，且不可恢复！`,
    confirmText: '永久删除',
    danger: true,
  });
  if (!ok) return;
  try {
    await consoleApi.del(`/apps/${encodeURIComponent(a.app_id)}`);
    notify.success('应用已删除');
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// SDK 接入与签名密钥弹窗
const keyModalApp = ref<AppItem | null>(null);
const keyModalOpen = computed({
  get: () => Boolean(keyModalApp.value),
  set: (v: boolean) => {
    if (!v) keyModalApp.value = null;
  },
});
const resetPassword = ref('');
const resettingKey = ref(false);

function openKeyModal(a: AppItem) {
  keyModalApp.value = a;
  resetPassword.value = '';
}

async function resetSignKey() {
  if (!keyModalApp.value) return;
  if (!resetPassword.value) return notify.error('请输入当前超级管理员密码');
  const ok = await confirmAction({
    title: `重置应用「${keyModalApp.value.app_id}」验签密钥`,
    message: '重置后将立即生成全新的 ECDSA P-256 密钥对。所有旧版客户端必须替换为新公钥并重新编译，否则无法通过验签，确认继续？',
    confirmText: '确认重置',
    danger: true,
  });
  if (!ok) return;
  resettingKey.value = true;
  try {
    const updated = await consoleApi.post<AppItem>(`/apps/${encodeURIComponent(keyModalApp.value.app_id)}/sign-key/reset`, {
      password: resetPassword.value,
    });
    keyModalApp.value = updated;
    resetPassword.value = '';
    notify.success('已重置验签密钥，请及时替换客户端中的公钥常量');
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    resettingKey.value = false;
  }
}

// 版本发布弹窗
const verModalApp = ref<AppItem | null>(null);
const verModalOpen = computed({
  get: () => Boolean(verModalApp.value),
  set: (v: boolean) => {
    if (!v) verModalApp.value = null;
  },
});
const verList = ref<any[]>([]);
const verFormRef = ref<FormInst | null>(null);
const verForm = reactive({ version: '', min_version: '', force_update: false, update_url: '', update_notes: '', update_md5: '' });
const verFormRules: FormRules = {
  version: [{ required: true, message: '请输入版本号', trigger: ['blur', 'input'] }],
  update_url: [
    {
      validator: (_rule, val: string) =>
        !val?.trim() || /^https?:\/\/.+/i.test(val.trim()) ? true : new Error('请输入 http:// 或 https:// 开头的有效下载地址'),
      trigger: ['blur', 'input'],
    },
  ],
};

async function openVersions(a: AppItem) {
  verModalApp.value = a;
  Object.assign(verForm, {
    version: a.latest_version,
    min_version: a.min_version,
    force_update: Boolean(a.force_update),
    update_url: a.update_url,
    update_notes: a.update_notes,
    update_md5: a.update_md5,
  });
  nextTick(() => verFormRef.value?.restoreValidation());
  try {
    verList.value = await consoleApi.get(`/apps/${encodeURIComponent(a.app_id)}/versions`);
  } catch (e: any) {
    notify.error(e.message || '加载版本记录失败');
    verList.value = [];
  }
}

async function publishVer() {
  if (!verModalApp.value) return;
  try {
    await verFormRef.value?.validate();
  } catch {
    return;
  }
  try {
    await consoleApi.post(`/apps/${encodeURIComponent(verModalApp.value.app_id)}/versions`, {
      ...verForm,
      version: verForm.version.trim(),
      update_url: verForm.update_url.trim(),
      apply_to_app: true,
    });
    notify.success(`版本 ${verForm.version} 已发布并生效`);
    verList.value = await consoleApi.get(`/apps/${encodeURIComponent(verModalApp.value.app_id)}/versions`);
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function deleteVer(v: any) {
  if (!verModalApp.value) return;
  try {
    await consoleApi.del(`/versions/${v.id}`);
    notify.success(`版本 v${v.version} 记录已删除`);
    verList.value = await consoleApi.get(`/apps/${encodeURIComponent(verModalApp.value.app_id)}/versions`);
  } catch (e: any) {
    notify.error(e.message);
  }
}

function integrityLabel(mode: string) {
  if (mode === 'enforce') return '强制拦截';
  if (mode === 'log') return '仅记录';
  return '关闭';
}

function appStatusTag(a: AppItem) {
  if (a.frozen_at) return { label: '已冻结', type: 'warning' as const };
  if (a.status === 'enabled') return { label: '运行中', type: 'success' as const };
  if (a.status === 'maintenance') return { label: '维护中', type: 'warning' as const };
  return { label: '已停用', type: 'error' as const };
}

const statusOptions = [
  { label: '运行中', value: 'enabled' },
  { label: '维护中', value: 'maintenance' },
  { label: '已停用', value: 'disabled' },
];

const integrityOptions = [
  { label: '关闭', value: 'off' },
  { label: '仅记录风控日志', value: 'log' },
  { label: '强制拦截未登记哈希', value: 'enforce' },
];
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">应用管理</h1>
        <p class="page-head-sub">每个应用拥有独立的 ECDSA P-256 签名密钥、卡种规则、云端配置与版本策略</p>
      </div>
      <n-tooltip :disabled="canWriteApps">
        <template #trigger>
          <n-button type="primary" :disabled="!canWriteApps" @click="openCreate">
            <template #icon><n-icon :size="15"><Plus /></n-icon></template>
            新建应用
          </n-button>
        </template>
        当前角色无应用写权限
      </n-tooltip>
    </div>

    <n-scrollbar style="flex: 1; min-height: 0;">
      <n-card v-if="store.apps.length === 0" bordered>
        <n-empty description="还没有任何应用，创建一个应用后将自动生成独立签名密钥与默认卡种" style="padding: 40px 0;">
          <template #extra>
            <n-button v-if="canWriteApps" type="primary" @click="openCreate">新建应用</n-button>
          </template>
        </n-empty>
      </n-card>

      <!-- 严格对齐规范蓝图 Section 2：12:12 双列三段式等高实体卡 -->
      <n-grid v-else cols="1 m:2" responsive="screen" :x-gap="14" :y-gap="14">
        <n-grid-item v-for="a in store.apps" :key="a.app_id">
          <n-card bordered class="eq-card">
            <template #header>
              <div class="flex-row" style="min-width: 0; gap: 11px;">
                <div
                  class="sf-app-squircle"
                  :style="{ background: appGlyphGradient(a.app_id) }"
                >
                  {{ appGlyphText(a) }}
                </div>
                <div style="min-width: 0; flex: 1;">
                  <div class="truncate" style="font-size: 15px; font-weight: 600; line-height: 1.3;">{{ a.name }}</div>
                  <div class="mono muted truncate" style="font-size: 11.5px; margin-top: 1px;">{{ a.app_id }} · v{{ a.latest_version }}</div>
                </div>
              </div>
            </template>
            <template #header-extra>
              <n-tag size="small" :bordered="false" :type="appStatusTag(a).type">{{ appStatusTag(a).label }}</n-tag>
            </template>

            <div class="spec-grid-2x2">
              <div class="spec-cell">
                <div class="spec-cell-label">在线 / 卡密总数</div>
                <div class="spec-cell-val mono">
                  <span class="text-primary">{{ a.online_count ?? 0 }}</span>
                  <span class="muted" style="margin: 0 4px;">/</span>
                  <span>{{ a.card_count ?? 0 }}</span>
                </div>
              </div>
              <div class="spec-cell">
                <div class="spec-cell-label">心跳周期</div>
                <div class="spec-cell-val mono">{{ a.heartbeat_interval }}s</div>
              </div>
              <div class="spec-cell">
                <div class="spec-cell-label">自助解绑策略</div>
                <div class="spec-cell-val mono">
                  {{ a.max_unbinds < 0 ? '不限次' : `上限 ${a.max_unbinds} 次` }} · 扣 {{ a.unbind_deduct_hours }}h
                </div>
              </div>
              <div class="spec-cell">
                <div class="spec-cell-label">指纹校验 / 免费试用</div>
                <div class="spec-cell-val">
                  <span :class="a.integrity_mode === 'enforce' ? 'text-danger' : ''">{{ integrityLabel(a.integrity_mode) }}</span>
                  <span class="muted" style="margin: 0 5px;">·</span>
                  <span class="mono">{{ a.trial_enabled ? fmtDuration(a.trial_seconds) : '无试用' }}</span>
                </div>
              </div>
            </div>

            <div v-if="a.sign_pub" class="sf-pubkey-strip">
              <span class="mono muted truncate" style="font-size: 11.5px;">P-256 · {{ a.sign_pub.slice(0, 28) }}…</span>
              <CopyBtn :text="a.sign_pub" button-text="复制公钥" label="已复制 ECDSA P-256 公钥" size="tiny" quaternary />
            </div>

            <template #footer>
              <div class="flex-between">
                <div class="flex-row" style="gap: 10px; flex-wrap: wrap;">
                  <n-button secondary size="tiny" type="primary" @click="enterAppWorkspace(a)">进入工作区</n-button>
                  <n-button text size="small" type="primary" @click="openKeyModal(a)">公钥与 SDK</n-button>
                  <n-button text size="small" @click="openVersions(a)">版本发布</n-button>
                  <n-button v-if="canWriteApps" text size="small" @click="openEdit(a)">配置</n-button>
                </div>
                <div class="flex-row" style="gap: 12px;">
                  <n-button
                    v-if="canWriteApps"
                    text
                    size="small"
                    :type="a.frozen_at ? 'success' : 'warning'"
                    @click="toggleFreeze(a)"
                  >
                    {{ a.frozen_at ? '解冻' : '冻结' }}
                  </n-button>
                  <n-button v-if="canDeleteApps" text size="small" type="error" @click="removeApp(a)">删除</n-button>
                </div>
              </div>
            </template>
          </n-card>
        </n-grid-item>
      </n-grid>
    </n-scrollbar>

    <!-- 新建/编辑应用 Modal（680px） -->
    <n-modal v-model:show="editOpen" preset="card" :title="editingAppId ? `编辑应用 · ${editingAppId}` : '新建应用'" style="width: 680px; max-width: 94vw;">
      <n-form ref="appFormRef" :model="appForm" :rules="appFormRules" label-placement="top">
        <div class="form-grid-2">
          <n-form-item label="应用标识 (app_id)" path="app_id">
            <n-input v-model:value="appForm.app_id" :disabled="!!editingAppId" placeholder="如 my-tool" class="mono" />
          </n-form-item>
          <n-form-item label="应用名称" path="name">
            <n-input v-model:value="appForm.name" placeholder="如 我的工具" />
          </n-form-item>
          <n-form-item label="运行状态">
            <n-select v-model:value="appForm.status" :options="statusOptions" :disabled="!editingAppId" />
          </n-form-item>
          <n-form-item label="程序指纹校验模式">
            <n-select v-model:value="appForm.integrity_mode" :options="integrityOptions" />
          </n-form-item>
        </div>

        <n-form-item v-if="appForm.status === 'maintenance'" label="维护提示语">
          <n-input v-model:value="appForm.maintenance_msg" placeholder="系统维护中，预计 30 分钟恢复" />
        </n-form-item>

        <div class="form-grid-2">
          <n-form-item label="心跳间隔（秒）">
            <n-input-number v-model:value="appForm.heartbeat_interval" :min="5" :max="3600" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="最大自助解绑次数（-1 不限）">
            <n-input-number v-model:value="appForm.max_unbinds" :min="-1" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="超出免费次数每次解绑扣时（小时）">
            <n-input-number v-model:value="appForm.unbind_deduct_hours" :min="0" :step="0.5" style="width: 100%;" />
          </n-form-item>
          <n-form-item label="免费试用时长（秒，86400 = 24h）">
            <n-input-number v-model:value="appForm.trial_seconds" :min="60" style="width: 100%;" />
          </n-form-item>
        </div>

        <div class="soft-panel flex-row" style="gap: 28px; flex-wrap: wrap;">
          <div class="flex-row">
            <n-switch v-model:value="appForm.trial_enabled" size="small" />
            <span style="font-size: 13px;">开启按设备免费试用</span>
          </div>
          <div class="flex-row">
            <n-switch v-model:value="appForm.allow_multi_login" size="small" />
            <span style="font-size: 13px;">允许同设备多开登录（不互踢）</span>
          </div>
        </div>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="editOpen = false">取消</n-button>
          <n-button type="primary" :loading="saving" @click="saveApp">保存配置</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 公钥与 SDK Modal（680px） -->
    <n-modal v-model:show="keyModalOpen" preset="card" :title="`SDK 接入与签名密钥 · ${keyModalApp?.app_id}`" style="width: 680px;">
      <div v-if="keyModalApp" class="flex-col" style="gap: 16px;">
        <div>
          <div class="flex-between" style="margin-bottom: 6px;">
            <span style="font-size: 13px; font-weight: 500;">应用验签公钥 (sign_pub)</span>
            <CopyBtn :text="keyModalApp.sign_pub" button-text="复制公钥" label="已复制验签公钥" size="small" secondary />
          </div>
          <div class="code-box code-box-wrap">{{ keyModalApp.sign_pub }}</div>
        </div>

        <div>
          <div class="flex-between" style="margin-bottom: 6px;">
            <span style="font-size: 13px; font-weight: 500;">C SDK 快速接入配置</span>
            <CopyBtn
              :text="buildCppSnippet(store.siteUrl || '', keyModalApp.app_id, keyModalApp.sign_pub)"
              button-text="复制代码"
              label="已复制 C SDK 代码"
              size="small"
              secondary
            />
          </div>
          <pre class="code-box" style="margin: 0;">{{ buildCppSnippet(store.siteUrl || '', keyModalApp.app_id, keyModalApp.sign_pub) }}</pre>
        </div>

        <div v-if="canDeleteApps" class="soft-panel flex-col" style="gap: 10px;">
          <div class="flex-row" style="font-weight: 600; font-size: 13.5px;">
            <n-icon :size="15" class="text-danger"><RefreshCw /></n-icon>
            <span>重置验签密钥</span>
          </div>
          <div class="muted" style="font-size: 12.5px; line-height: 1.55;">
            如怀疑私钥泄露，可立即生成全新 ECDSA P-256 密钥对替换旧密钥。重置后旧版客户端将无法通过验签，需替换新公钥重新编译发布。
          </div>
          <div class="flex-row" style="width: 100%;">
            <n-input v-model:value="resetPassword" type="password" show-password-on="click" placeholder="输入超级管理员密码确认" style="flex: 1; min-width: 200px;" />
            <n-button type="error" secondary :loading="resettingKey" @click="resetSignKey">
              重置验签密钥
            </n-button>
          </div>
        </div>
      </div>
    </n-modal>

    <!-- 版本发布 Modal（680px） -->
    <n-modal v-model:show="verModalOpen" preset="card" :title="`版本管理 · ${verModalApp?.app_id}`" style="width: 680px;">
      <div class="flex-col" style="gap: 16px;">
        <div v-if="canWriteApps" class="soft-panel">
          <n-form ref="verFormRef" :model="verForm" :rules="verFormRules" label-placement="top">
            <div style="display: grid; grid-template-columns: 1fr 1fr; gap: 0 12px;">
              <n-form-item label="最新版本号" path="version">
                <n-input v-model:value="verForm.version" placeholder="1.1.0" class="mono" />
              </n-form-item>
              <n-form-item label="最低允许版本（低于拒绝登录）">
                <n-input v-model:value="verForm.min_version" placeholder="留空不限制" class="mono" />
              </n-form-item>
            </div>
            <n-form-item label="更新包下载地址 (http/https)" path="update_url">
              <n-input v-model:value="verForm.update_url" placeholder="https://..." />
            </n-form-item>
            <n-form-item label="更新包 MD5（可选）">
              <n-input v-model:value="verForm.update_md5" placeholder="留空不校验下载包哈希" class="mono" />
            </n-form-item>
            <n-form-item label="更新日志">
              <n-input v-model:value="verForm.update_notes" type="textarea" :rows="2" placeholder="说明本次版本修复或新增内容" />
            </n-form-item>
            <div class="flex-between" style="padding-top: 4px;">
              <div class="flex-row">
                <n-switch v-model:value="verForm.force_update" size="small" />
                <span style="font-size: 13px;">强制更新（客户端需升级后方可使用）</span>
              </div>
              <n-button type="primary" @click="publishVer">发布并设为当前版本</n-button>
            </div>
          </n-form>
        </div>

        <div class="flex-col" style="gap: 8px; max-height: 220px; overflow-y: auto;">
          <div v-for="v in verList" :key="v.id" class="soft-panel flex-between" style="padding: 10px 14px; gap: 12px;">
            <div style="min-width: 0; flex: 1;">
              <div class="flex-row">
                <strong class="mono">v{{ v.version }}</strong>
                <span v-if="v.min_version" class="mono muted" style="font-size: 12px;">最低 v{{ v.min_version }}</span>
                <n-tag v-if="v.force_update" size="small" :bordered="false" type="warning">强制更新</n-tag>
              </div>
              <div v-if="v.update_notes" class="text-secondary" style="font-size: 12.5px; margin-top: 4px;">{{ v.update_notes }}</div>
            </div>
            <div class="flex-row" style="gap: 10px; flex-shrink: 0;">
              <span class="mono muted" style="font-size: 12px;">{{ fmtTime(v.created_at) }}</span>
              <n-popconfirm v-if="canWriteApps" @positive-click="deleteVer(v)">
                <template #trigger>
                  <n-button text size="small" type="error">删除</n-button>
                </template>
                确认删除历史版本记录 v{{ v.version }}？（不影响应用当前已生效版本号）
              </n-popconfirm>
            </div>
          </div>
          <n-empty v-if="verList.length === 0" size="small" description="暂无历史发布记录" />
        </div>
      </div>
    </n-modal>
  </div>
</template>

<style scoped>
.sf-app-squircle {
  width: 38px;
  height: 38px;
  border-radius: 10px;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  color: #ffffff;
  font-size: 13.5px;
  font-weight: 700;
  letter-spacing: -0.02em;
  flex-shrink: 0;
  box-shadow: 0 3px 10px rgba(0, 0, 0, 0.14);
}

.sf-pubkey-strip {
  margin-top: 10px;
  padding: 5px 8px 5px 11px;
  border-radius: 9px;
  background-color: var(--yq-fill);
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}
</style>

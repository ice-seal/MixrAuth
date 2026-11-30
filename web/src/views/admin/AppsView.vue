<script setup lang="ts">
import { reactive, ref } from 'vue';
import { Plus, KeyRound, Settings2, Snowflake, Sun, Trash2, Upload, RefreshCw } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { buildCppSnippet, fmtTime } from '@/lib/format';
import { useAppStore, type AppItem } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
import UiSwitch from '@/ui/UiSwitch.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';
import UiEmpty from '@/ui/UiEmpty.vue';

const store = useAppStore();

// 创建/编辑应用
const editOpen = ref(false);
const editingAppId = ref<string | null>(null);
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
}

async function saveApp() {
  try {
    if (editingAppId.value) {
      const { app_id: _, ...patch } = appForm;
      await adminApi.put(`/apps/${encodeURIComponent(editingAppId.value)}`, patch);
      notify.success('应用配置已保存');
    } else {
      await adminApi.post('/apps', appForm);
      notify.success('应用创建成功，已生成独立 ECDSA P-256 密钥与默认卡种');
    }
    editOpen.value = false;
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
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
    await adminApi.post(`/apps/${encodeURIComponent(a.app_id)}/${isFrozen ? 'unfreeze' : 'freeze'}`);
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
    await adminApi.del(`/apps/${encodeURIComponent(a.app_id)}`);
    notify.success('应用已删除');
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// SDK 密钥与轮换弹窗
const keyModalApp = ref<AppItem | null>(null);
const rotatePassword = ref('');

function openKeyModal(a: AppItem) {
  keyModalApp.value = a;
  rotatePassword.value = '';
}

async function generateStandby() {
  if (!keyModalApp.value) return;
  if (!rotatePassword.value) return notify.error('请输入当前管理员密码');
  try {
    const updated = await adminApi.post<AppItem>(`/apps/${encodeURIComponent(keyModalApp.value.app_id)}/sign-key/standby`, {
      password: rotatePassword.value,
    });
    keyModalApp.value = updated;
    rotatePassword.value = '';
    notify.success('已生成备用签名密钥，请先发布新版客户端并同时配置主/备公钥');
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function promoteStandby() {
  if (!keyModalApp.value) return;
  if (!rotatePassword.value) return notify.error('请输入当前管理员密码');
  try {
    const updated = await adminApi.post<AppItem>(`/apps/${encodeURIComponent(keyModalApp.value.app_id)}/sign-key/promote`, {
      password: rotatePassword.value,
    });
    keyModalApp.value = updated;
    rotatePassword.value = '';
    notify.success('已切换为新主签名密钥');
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 发布版本弹窗
const verModalApp = ref<AppItem | null>(null);
const verList = ref<any[]>([]);
const verForm = reactive({ version: '', min_version: '', force_update: false, update_url: '', update_notes: '', update_md5: '' });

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
  verList.value = await adminApi.get(`/apps/${encodeURIComponent(a.app_id)}/versions`);
}

async function publishVer() {
  if (!verModalApp.value || !verForm.version.trim()) return notify.error('请输入版本号');
  try {
    await adminApi.post(`/apps/${encodeURIComponent(verModalApp.value.app_id)}/versions`, { ...verForm, apply_to_app: true });
    notify.success(`版本 ${verForm.version} 已发布并生效`);
    verList.value = await adminApi.get(`/apps/${encodeURIComponent(verModalApp.value.app_id)}/versions`);
    await store.loadApps();
  } catch (e: any) {
    notify.error(e.message);
  }
}

function integrityLabel(mode: string) {
  if (mode === 'enforce') return '强制拦截';
  if (mode === 'log') return '仅记录';
  return '关闭';
}
</script>

<template>
  <div class="space-y-5">
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">应用管理</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">每个应用拥有独立的 ECDSA P-256 签名密钥、卡种规则、云端配置与版本策略</p>
      </div>
      <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-primary" @click="openCreate">
        <Plus class="h-3.5 w-3.5" /> 新建应用
      </button>
    </div>

    <div v-if="store.apps.length === 0" class="ui-card">
      <UiEmpty title="还没有任何应用" description="创建一个应用后，系统会自动生成独立签名密钥和默认卡种">
        <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-primary" @click="openCreate">
          <Plus class="h-3.5 w-3.5" /> 新建应用
        </button>
      </UiEmpty>
    </div>

    <!-- 严格等高 2 列三段式应用卡片（对齐 Spec Section 3 Row B） -->
    <div v-else class="grid items-stretch gap-4 md:grid-cols-2">
      <article v-for="a in store.apps" :key="a.app_id" class="ui-card flex flex-col">
        <!-- 48px 固定顶栏 -->
        <div class="ui-card-header">
          <div class="flex min-w-0 items-center gap-2">
            <h2 class="truncate text-[14px] font-semibold text-[var(--mx-ink)]">{{ a.name }}</h2>
            <span class="shrink-0 rounded bg-[var(--mx-rail)] px-1.5 py-0.5 font-mono text-[11px] text-[var(--mx-ink-secondary)]">{{ a.app_id }}</span>
          </div>
          <div class="flex shrink-0 items-center gap-2">
            <UiBadge v-if="a.frozen_at" tone="blue">已冻结</UiBadge>
            <UiBadge v-else-if="a.status === 'enabled'" tone="emerald">运行中</UiBadge>
            <UiBadge v-else-if="a.status === 'maintenance'" tone="amber">维护中</UiBadge>
            <UiBadge v-else tone="rose">已停用</UiBadge>
          </div>
        </div>

        <!-- flex-1 统一 2×2 元数据网格 -->
        <div class="ui-card-body flex-1 space-y-3">
          <div class="grid grid-cols-2 gap-2.5">
            <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
              <p class="text-[11px] text-[var(--mx-ink-muted)]">在线 / 卡密</p>
              <p class="mt-1 font-mono text-[13px] font-semibold">
                <span class="text-[#15803D] dark:text-[#34D399]">{{ a.online_count ?? 0 }}</span>
                <span class="mx-1 text-[var(--mx-ink-muted)]">/</span>
                <span class="text-[var(--mx-ink)]">{{ a.card_count ?? 0 }}</span>
              </p>
            </div>
            <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
              <p class="text-[11px] text-[var(--mx-ink-muted)]">版本 / 心跳</p>
              <p class="mt-1 font-mono text-[13px] font-semibold text-[var(--mx-ink)]">
                v{{ a.latest_version }} · {{ a.heartbeat_interval }}s
              </p>
            </div>
            <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
              <p class="text-[11px] text-[var(--mx-ink-muted)]">自助解绑策略</p>
              <p class="mt-1 font-mono text-[13px] font-medium text-[var(--mx-ink)]">
                {{ a.max_unbinds < 0 ? '不限次' : `上限 ${a.max_unbinds} 次` }} · 扣 {{ a.unbind_deduct_hours }}h
              </p>
            </div>
            <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
              <p class="text-[11px] text-[var(--mx-ink-muted)]">指纹校验 / 试用</p>
              <p class="mt-1 text-[13px] font-medium text-[var(--mx-ink)]">
                <span :class="a.integrity_mode === 'enforce' ? 'text-[#BE123C] dark:text-[#FB7185]' : ''">{{ integrityLabel(a.integrity_mode) }}</span>
                <span class="mx-1 text-[var(--mx-ink-muted)]">·</span>
                <span class="font-mono">{{ a.trial_enabled ? `${Math.round(a.trial_seconds / 3600)}h` : '无试用' }}</span>
              </p>
            </div>
          </div>
        </div>

        <!-- 44px 对齐底栏 + 统一 28px 按钮 -->
        <div class="ui-card-footer flex-wrap">
          <div class="flex flex-wrap items-center gap-1.5">
            <button type="button" class="ui-btn ui-btn-secondary ui-btn-sm" @click="openKeyModal(a)">
              <KeyRound class="h-3.5 w-3.5" /> 公钥与 SDK
            </button>
            <button type="button" class="ui-btn ui-btn-secondary ui-btn-sm" @click="openVersions(a)">
              <Upload class="h-3.5 w-3.5" /> 版本发布
            </button>
            <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-secondary ui-btn-sm" @click="openEdit(a)">
              <Settings2 class="h-3.5 w-3.5" /> 配置
            </button>
            <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-ghost ui-btn-sm" @click="toggleFreeze(a)">
              <Sun v-if="a.frozen_at" class="h-3.5 w-3.5 text-[#B45309] dark:text-[#FBBF24]" />
              <Snowflake v-else class="h-3.5 w-3.5 text-[#0369A1] dark:text-[#38BDF8]" />
              {{ a.frozen_at ? '解冻' : '冻结' }}
            </button>
          </div>
          <button
            v-if="store.isSuper"
            type="button"
            class="ui-btn ui-btn-danger-soft ui-btn-sm ui-btn-icon"
            title="删除应用"
            @click="removeApp(a)"
          >
            <Trash2 class="h-3.5 w-3.5" />
          </button>
        </div>
      </article>
    </div>

    <!-- 新建/编辑应用弹窗（720px） -->
    <UiModal :open="editOpen" :title="editingAppId ? `编辑应用 · ${editingAppId}` : '新建应用'" size="lg" @close="editOpen = false">
      <div class="grid gap-4 sm:grid-cols-2">
        <div>
          <label class="ui-label">应用标识 (app_id)</label>
          <input v-model="appForm.app_id" class="ui-input font-mono" :disabled="!!editingAppId" placeholder="如 my-tool" />
        </div>
        <div>
          <label class="ui-label">应用名称</label>
          <input v-model="appForm.name" class="ui-input" placeholder="如 我的工具" />
        </div>
        <div v-if="editingAppId">
          <label class="ui-label">运行状态</label>
          <select v-model="appForm.status" class="ui-input">
            <option value="enabled">运行中</option>
            <option value="maintenance">维护中</option>
            <option value="disabled">已停用</option>
          </select>
        </div>
        <div>
          <label class="ui-label">程序指纹校验模式</label>
          <select v-model="appForm.integrity_mode" class="ui-input">
            <option value="off">关闭</option>
            <option value="log">仅记录风控日志</option>
            <option value="enforce">强制拦截未登记哈希</option>
          </select>
        </div>
        <div v-if="appForm.status === 'maintenance'" class="sm:col-span-2">
          <label class="ui-label">维护提示语</label>
          <input v-model="appForm.maintenance_msg" class="ui-input" placeholder="系统维护中，预计 30 分钟恢复" />
        </div>
        <div>
          <label class="ui-label">心跳间隔（秒）</label>
          <input v-model.number="appForm.heartbeat_interval" type="number" min="5" max="3600" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">最大自助解绑次数（-1 不限）</label>
          <input v-model.number="appForm.max_unbinds" type="number" min="-1" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">超出免费次数后每次解绑扣时（小时）</label>
          <input v-model.number="appForm.unbind_deduct_hours" type="number" step="0.5" min="0" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">免费试用时长（秒，86400 = 24h）</label>
          <input v-model.number="appForm.trial_seconds" type="number" min="60" class="ui-input font-mono" />
        </div>
        <div class="flex flex-wrap items-center gap-6 rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3.5 sm:col-span-2">
          <UiSwitch v-model="appForm.trial_enabled" label="开启按设备免费试用" />
          <UiSwitch v-model="appForm.allow_multi_login" label="允许同设备多开登录（不互踢）" />
        </div>
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="editOpen = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="saveApp">保存配置</button>
      </template>
    </UiModal>

    <!-- SDK 与按应用独立签名密钥轮换弹窗（720px） -->
    <UiModal
      :open="!!keyModalApp"
      :title="`SDK 接入与签名密钥 · ${keyModalApp?.app_id}`"
      subtitle="按应用独立 ECDSA P-256 密钥对，私钥不出服务端，支持两步无停机轮换"
      size="lg"
      @close="keyModalApp = null"
    >
      <div v-if="keyModalApp" class="space-y-4">
        <div>
          <div class="mb-1.5 flex items-center justify-between">
            <label class="ui-label !mb-0">当前主公钥 (sign_pub)</label>
            <UiCopyBtn :text="keyModalApp.sign_pub" label="复制主公钥" toast="已复制主公钥" variant="secondary" size="sm" />
          </div>
          <div class="break-all rounded-[8px] border border-[var(--mx-border)] bg-[var(--mx-surface-subtle)] p-3 font-mono text-xs text-[var(--mx-ink)]">
            {{ keyModalApp.sign_pub }}
          </div>
        </div>

        <div v-if="keyModalApp.sign_pub_next">
          <div class="mb-1.5 flex items-center justify-between">
            <label class="ui-label !mb-0 !text-[#B45309] dark:!text-[#FBBF24]">轮换过渡期备用公钥 (sign_pub_backup)</label>
            <UiCopyBtn :text="keyModalApp.sign_pub_next" label="复制备用公钥" toast="已复制备用公钥" variant="secondary" size="sm" />
          </div>
          <div class="break-all rounded-[8px] border border-[#B45309]/30 bg-[#FFFBEB] p-3 font-mono text-xs text-[var(--mx-ink)] dark:border-amber-400/25 dark:bg-amber-500/10">
            {{ keyModalApp.sign_pub_next }}
          </div>
        </div>

        <div>
          <div class="mb-1.5 flex items-center justify-between">
            <label class="ui-label !mb-0">C SDK 快速接入配置（sdk/cpp/main.cpp 顶部）</label>
            <UiCopyBtn
              :text="buildCppSnippet(store.siteUrl || '', keyModalApp.app_id, keyModalApp.sign_pub)"
              label="复制代码"
              toast="已复制 C SDK 代码"
              variant="secondary"
              size="sm"
            />
          </div>
          <pre class="overflow-x-auto rounded-[8px] border border-white/10 bg-[#0F1115] p-3.5 font-mono text-[11px] leading-relaxed text-[#E5E7EB]">{{ buildCppSnippet(store.siteUrl || '', keyModalApp.app_id, keyModalApp.sign_pub) }}</pre>
        </div>

        <div v-if="store.isSuper" class="rounded-[10px] border border-[var(--mx-border)] bg-[var(--mx-surface-subtle)] p-4">
          <h4 class="flex items-center gap-1.5 text-[13px] font-semibold text-[var(--mx-ink)]">
            <RefreshCw class="h-3.5 w-3.5 text-[var(--mx-accent)]" /> 两步无停机密钥轮换
          </h4>
          <p class="mt-1 text-xs leading-relaxed text-[var(--mx-ink-secondary)]">
            第 1 步先生成备用密钥并发布同时携带主/备公钥的客户端；待旧客户端升级完毕，第 2 步升格备用密钥为主密钥。
          </p>
          <div class="mt-3 flex flex-wrap items-center gap-2">
            <input
              v-model="rotatePassword"
              type="password"
              class="ui-input max-w-xs"
              placeholder="输入超级管理员密码确认"
            />
            <button type="button" class="ui-btn ui-btn-secondary" @click="generateStandby">
              1. {{ keyModalApp.sign_pub_next ? '重新生成备用密钥' : '生成备用密钥' }}
            </button>
            <button v-if="keyModalApp.sign_pub_next" type="button" class="ui-btn ui-btn-primary" @click="promoteStandby">
              2. 升格为主密钥
            </button>
          </div>
        </div>
      </div>
    </UiModal>

    <!-- 版本发布弹窗（720px） -->
    <UiModal :open="!!verModalApp" :title="`版本管理 · ${verModalApp?.app_id}`" size="lg" @close="verModalApp = null">
      <div class="space-y-4">
        <div v-if="store.canWrite" class="grid gap-3.5 rounded-[10px] border border-[var(--mx-border)] bg-[var(--mx-surface-subtle)] p-4 sm:grid-cols-2">
          <div>
            <label class="ui-label">最新版本号</label>
            <input v-model="verForm.version" class="ui-input font-mono" placeholder="1.1.0" />
          </div>
          <div>
            <label class="ui-label">最低允许版本（低于拒绝登录）</label>
            <input v-model="verForm.min_version" class="ui-input font-mono" placeholder="留空不限制" />
          </div>
          <div class="sm:col-span-2">
            <label class="ui-label">更新包下载地址 (http/https)</label>
            <input v-model="verForm.update_url" class="ui-input" placeholder="https://..." />
          </div>
          <div>
            <label class="ui-label">更新包 MD5（可选）</label>
            <input v-model="verForm.update_md5" class="ui-input font-mono" />
          </div>
          <div class="flex items-end pb-1.5">
            <UiSwitch v-model="verForm.force_update" label="标记为强制更新" />
          </div>
          <div class="sm:col-span-2">
            <label class="ui-label">更新日志</label>
            <textarea v-model="verForm.update_notes" rows="2" class="ui-input" />
          </div>
          <div class="flex justify-end sm:col-span-2">
            <button type="button" class="ui-btn ui-btn-primary" @click="publishVer">发布并设为当前版本</button>
          </div>
        </div>

        <div class="divide-y divide-[var(--mx-border-subtle)] overflow-hidden rounded-[10px] border border-[var(--mx-border)]">
          <div v-for="v in verList" :key="v.id" class="flex items-center justify-between gap-3 px-4 py-3 text-xs">
            <div class="min-w-0">
              <div class="flex items-center gap-2">
                <span class="font-mono font-semibold text-[var(--mx-ink)]">v{{ v.version }}</span>
                <span v-if="v.min_version" class="font-mono text-[var(--mx-ink-muted)]">最低 v{{ v.min_version }}</span>
                <UiBadge v-if="v.force_update" tone="amber">强制更新</UiBadge>
              </div>
              <p v-if="v.update_notes" class="mt-1 text-[var(--mx-ink-secondary)]">{{ v.update_notes }}</p>
            </div>
            <span class="shrink-0 font-mono text-[var(--mx-ink-muted)]">{{ fmtTime(v.created_at) }}</span>
          </div>
          <div v-if="verList.length === 0" class="py-6 text-center text-xs text-[var(--mx-ink-muted)]">暂无历史发布记录</div>
        </div>
      </div>
    </UiModal>
  </div>
</template>

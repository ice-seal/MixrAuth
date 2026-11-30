<script setup lang="ts">
import { reactive, ref } from 'vue';
import { Plus, KeyRound, Settings2, Snowflake, Sun, Trash2, Copy, Upload, RefreshCw } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { buildCppSnippet, copyText, fmtTime } from '@/lib/format';
import { useAppStore, type AppItem } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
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
</script>

<template>
  <div class="space-y-5">
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">应用管理</h1>
        <p class="text-xs text-zinc-500">每个应用独立生成 ECDSA P-256 签名密钥、卡种与版本策略</p>
      </div>
      <button v-if="store.canWrite" class="ui-btn ui-btn-primary" @click="openCreate">
        <Plus class="h-4 w-4" /> 新建应用
      </button>
    </div>

    <div v-if="store.apps.length === 0" class="ui-card">
      <UiEmpty title="还没有任何应用" description="创建一个应用后，系统会自动生成独立签名密钥和默认卡种">
        <button v-if="store.canWrite" class="ui-btn ui-btn-primary" @click="openCreate">新建应用</button>
      </UiEmpty>
    </div>

    <div v-else class="grid gap-4 md:grid-cols-2">
      <div v-for="a in store.apps" :key="a.app_id" class="ui-card flex flex-col justify-between p-5">
        <div>
          <div class="flex items-start justify-between gap-3">
            <div>
              <div class="flex items-center gap-2">
                <h2 class="text-base font-semibold">{{ a.name }}</h2>
                <UiBadge v-if="a.frozen_at" tone="blue">已冻结</UiBadge>
                <UiBadge v-else-if="a.status === 'enabled'" tone="emerald">运行中</UiBadge>
                <UiBadge v-else-if="a.status === 'maintenance'" tone="amber">维护中</UiBadge>
                <UiBadge v-else tone="rose">已停用</UiBadge>
              </div>
              <p class="mt-1 font-mono text-xs text-zinc-500">
                ID: {{ a.app_id }} · v{{ a.latest_version }} · 完整度校验: {{ a.integrity_mode }}
              </p>
            </div>
            <div class="text-right font-mono text-xs text-zinc-500">
              <div>在线 <strong class="text-emerald-600 dark:text-emerald-400">{{ a.online_count ?? 0 }}</strong></div>
              <div>卡密 <strong class="text-zinc-900 dark:text-zinc-100">{{ a.card_count ?? 0 }}</strong></div>
            </div>
          </div>

          <div class="mt-4 grid grid-cols-2 gap-2 rounded-lg bg-zinc-50 p-3 text-xs text-zinc-600 dark:bg-zinc-900/70 dark:text-zinc-400">
            <div>心跳间隔：<span class="font-mono text-zinc-900 dark:text-zinc-200">{{ a.heartbeat_interval }}s</span></div>
            <div>最大解绑：<span class="font-mono text-zinc-900 dark:text-zinc-200">{{ a.max_unbinds < 0 ? '不限' : a.max_unbinds }}</span></div>
            <div>解绑扣时：<span class="font-mono text-zinc-900 dark:text-zinc-200">{{ a.unbind_deduct_hours }}h</span></div>
            <div>免费试用：<span class="font-mono text-zinc-900 dark:text-zinc-200">{{ a.trial_enabled ? `${Math.round(a.trial_seconds / 3600)}h` : '关闭' }}</span></div>
          </div>
        </div>

        <div class="mt-4 flex flex-wrap items-center gap-2 border-t border-zinc-100 pt-3.5 dark:border-zinc-800/80">
          <button class="ui-btn ui-btn-secondary !px-2.5 !py-1.5 text-xs" @click="openKeyModal(a)">
            <KeyRound class="h-3.5 w-3.5" /> SDK 与公钥
          </button>
          <button class="ui-btn ui-btn-secondary !px-2.5 !py-1.5 text-xs" @click="openVersions(a)">
            <Upload class="h-3.5 w-3.5" /> 版本发布
          </button>
          <button v-if="store.canWrite" class="ui-btn ui-btn-secondary !px-2.5 !py-1.5 text-xs" @click="openEdit(a)">
            <Settings2 class="h-3.5 w-3.5" /> 设置
          </button>
          <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2.5 !py-1.5 text-xs" @click="toggleFreeze(a)">
            <Sun v-if="a.frozen_at" class="h-3.5 w-3.5 text-amber-500" />
            <Snowflake v-else class="h-3.5 w-3.5 text-sky-500" />
            {{ a.frozen_at ? '解冻' : '冻结' }}
          </button>
          <button
            v-if="store.isSuper"
            class="ui-btn ui-btn-ghost !ml-auto !px-2 !py-1.5 text-xs text-rose-600 hover:bg-rose-50 dark:text-rose-400 dark:hover:bg-rose-950/40"
            @click="removeApp(a)"
          >
            <Trash2 class="h-3.5 w-3.5" />
          </button>
        </div>
      </div>
    </div>

    <!-- 新建/编辑应用弹窗 -->
    <UiModal :open="editOpen" :title="editingAppId ? `编辑应用 · ${editingAppId}` : '新建应用'" size="lg" @close="editOpen = false">
      <div class="grid gap-4 sm:grid-cols-2">
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">应用标识 (app_id)</label>
          <input v-model="appForm.app_id" class="ui-input font-mono" :disabled="!!editingAppId" placeholder="如 my-tool" />
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">应用名称</label>
          <input v-model="appForm.name" class="ui-input" placeholder="如 我的工具" />
        </div>
        <div v-if="editingAppId">
          <label class="mb-1 block text-xs font-medium text-zinc-500">运行状态</label>
          <select v-model="appForm.status" class="ui-input">
            <option value="enabled">运行中</option>
            <option value="maintenance">维护中</option>
            <option value="disabled">已停用</option>
          </select>
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">程序指纹校验模式</label>
          <select v-model="appForm.integrity_mode" class="ui-input">
            <option value="off">关闭</option>
            <option value="log">仅记录风控日志</option>
            <option value="enforce">强制拦截未登记哈希</option>
          </select>
        </div>
        <div v-if="appForm.status === 'maintenance'" class="sm:col-span-2">
          <label class="mb-1 block text-xs font-medium text-zinc-500">维护提示语</label>
          <input v-model="appForm.maintenance_msg" class="ui-input" placeholder="系统维护中，预计 30 分钟恢复" />
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">心跳间隔（秒）</label>
          <input v-model.number="appForm.heartbeat_interval" type="number" min="5" max="3600" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">最大自助解绑次数（-1 不限）</label>
          <input v-model.number="appForm.max_unbinds" type="number" min="-1" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">超出免费次数后每次解绑扣时（小时）</label>
          <input v-model.number="appForm.unbind_deduct_hours" type="number" step="0.5" min="0" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">免费试用时长（秒，86400 = 24h）</label>
          <input v-model.number="appForm.trial_seconds" type="number" min="60" class="ui-input font-mono" />
        </div>
        <div class="flex items-center gap-6 sm:col-span-2">
          <label class="flex cursor-pointer items-center gap-2 text-sm">
            <input v-model="appForm.trial_enabled" type="checkbox" class="h-4 w-4 accent-zinc-900 dark:accent-zinc-100" />
            开启按设备免费试用
          </label>
          <label class="flex cursor-pointer items-center gap-2 text-sm">
            <input v-model="appForm.allow_multi_login" type="checkbox" class="h-4 w-4 accent-zinc-900 dark:accent-zinc-100" />
            允许同设备多开登录（不互踢）
          </label>
        </div>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="editOpen = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="saveApp">保存</button>
      </template>
    </UiModal>

    <!-- SDK 与按应用独立签名密钥轮换弹窗 -->
    <UiModal
      :open="!!keyModalApp"
      :title="`SDK 接入与签名密钥 · ${keyModalApp?.app_id}`"
      subtitle="每个应用拥有独立 ECDSA P-256 密钥对，私钥不出服务端，支持两步无停机轮换"
      size="lg"
      @close="keyModalApp = null"
    >
      <div v-if="keyModalApp" class="space-y-4">
        <div>
          <div class="mb-1 flex items-center justify-between text-xs font-medium text-zinc-500">
            <span>当前主公钥 (sign_pub)</span>
            <button class="text-zinc-700 hover:underline dark:text-zinc-300 cursor-pointer" @click="copyText(keyModalApp.sign_pub, '已复制主公钥')">
              复制公钥
            </button>
          </div>
          <div class="break-all rounded-lg border border-zinc-200 bg-zinc-50 p-2.5 font-mono text-xs dark:border-zinc-800 dark:bg-zinc-950">
            {{ keyModalApp.sign_pub }}
          </div>
        </div>

        <div v-if="keyModalApp.sign_pub_next">
          <div class="mb-1 flex items-center justify-between text-xs font-medium text-amber-600 dark:text-amber-400">
            <span>轮换过渡期备用公钥 (sign_pub_backup)</span>
            <button class="hover:underline cursor-pointer" @click="copyText(keyModalApp.sign_pub_next, '已复制备用公钥')">复制备用公钥</button>
          </div>
          <div class="break-all rounded-lg border border-amber-200 bg-amber-50/50 p-2.5 font-mono text-xs dark:border-amber-900/50 dark:bg-amber-950/20">
            {{ keyModalApp.sign_pub_next }}
          </div>
        </div>

        <div>
          <div class="mb-1 flex items-center justify-between text-xs font-medium text-zinc-500">
            <span>C++ SDK 接入代码（sdk/cpp/main.cpp 顶部）</span>
            <button
              class="inline-flex items-center gap-1 text-zinc-700 hover:underline dark:text-zinc-300 cursor-pointer"
              @click="copyText(buildCppSnippet(store.siteUrl || '', keyModalApp.app_id, keyModalApp.sign_pub), '已复制 C++ 代码')"
            >
              <Copy class="h-3 w-3" /> 一键复制
            </button>
          </div>
          <pre class="overflow-x-auto rounded-xl bg-zinc-950 p-3.5 font-mono text-[11px] leading-relaxed text-zinc-100">{{ buildCppSnippet(store.siteUrl || '', keyModalApp.app_id, keyModalApp.sign_pub) }}</pre>
        </div>

        <div v-if="store.isSuper" class="rounded-xl border border-zinc-200 p-4 dark:border-zinc-800">
          <h4 class="flex items-center gap-1.5 text-sm font-semibold">
            <RefreshCw class="h-4 w-4" /> 两步无停机密钥轮换
          </h4>
          <p class="mt-1 text-xs text-zinc-500">
            第 1 步先生成备用密钥并发布同时配置主/备公钥的客户端；待旧版本升级完成后，第 2 步升格备用密钥为主密钥。
          </p>
          <div class="mt-3 flex flex-wrap items-center gap-2">
            <input
              v-model="rotatePassword"
              type="password"
              class="ui-input max-w-xs text-xs"
              placeholder="输入当前超级管理员密码确认"
            />
            <button class="ui-btn ui-btn-secondary text-xs" @click="generateStandby">
              1. {{ keyModalApp.sign_pub_next ? '重新生成备用密钥' : '生成备用密钥' }}
            </button>
            <button v-if="keyModalApp.sign_pub_next" class="ui-btn ui-btn-primary text-xs" @click="promoteStandby">
              2. 升格为主密钥
            </button>
          </div>
        </div>
      </div>
    </UiModal>

    <!-- 版本发布弹窗 -->
    <UiModal :open="!!verModalApp" :title="`版本管理 · ${verModalApp?.app_id}`" size="lg" @close="verModalApp = null">
      <div class="space-y-4">
        <div v-if="store.canWrite" class="grid gap-3 rounded-xl border border-zinc-200 p-4 sm:grid-cols-2 dark:border-zinc-800">
          <div>
            <label class="mb-1 block text-xs text-zinc-500">最新版本号</label>
            <input v-model="verForm.version" class="ui-input font-mono text-xs" placeholder="1.1.0" />
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">最低允许版本（低于此版本拒绝登录）</label>
            <input v-model="verForm.min_version" class="ui-input font-mono text-xs" placeholder="留空不限制" />
          </div>
          <div class="sm:col-span-2">
            <label class="mb-1 block text-xs text-zinc-500">更新包下载地址 (http/https)</label>
            <input v-model="verForm.update_url" class="ui-input text-xs" placeholder="https://..." />
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">更新包 MD5（可选）</label>
            <input v-model="verForm.update_md5" class="ui-input font-mono text-xs" />
          </div>
          <div class="flex items-end">
            <label class="flex cursor-pointer items-center gap-2 pb-2 text-xs">
              <input v-model="verForm.force_update" type="checkbox" class="h-4 w-4 accent-zinc-900 dark:accent-zinc-100" />
              标记为强制更新
            </label>
          </div>
          <div class="sm:col-span-2">
            <label class="mb-1 block text-xs text-zinc-500">更新日志</label>
            <textarea v-model="verForm.update_notes" rows="2" class="ui-input text-xs" />
          </div>
          <div class="sm:col-span-2 flex justify-end">
            <button class="ui-btn ui-btn-primary text-xs" @click="publishVer">发布并设为当前版本</button>
          </div>
        </div>

        <div class="divide-y divide-zinc-100 rounded-xl border border-zinc-200 dark:divide-zinc-800 dark:border-zinc-800">
          <div v-for="v in verList" :key="v.id" class="flex items-center justify-between px-4 py-2.5 text-xs">
            <div>
              <span class="font-mono font-semibold">v{{ v.version }}</span>
              <span v-if="v.min_version" class="ml-2 text-zinc-400">最低 v{{ v.min_version }}</span>
              <UiBadge v-if="v.force_update" tone="amber" class="ml-2">强更</UiBadge>
              <p v-if="v.update_notes" class="mt-0.5 text-zinc-500">{{ v.update_notes }}</p>
            </div>
            <span class="font-mono text-zinc-400">{{ fmtTime(v.created_at) }}</span>
          </div>
          <div v-if="verList.length === 0" class="py-6 text-center text-xs text-zinc-400">暂无历史发布记录</div>
        </div>
      </div>
    </UiModal>
  </div>
</template>

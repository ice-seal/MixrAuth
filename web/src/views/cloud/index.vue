<script setup lang="ts">
import { computed, h, onMounted, reactive, ref, watch } from 'vue';
import {
  NCard,
  NTabs,
  NTab,
  NButton,
  NIcon,
  NDataTable,
  NTag,
  NModal,
  NForm,
  NFormItem,
  NInput,
  NInputNumber,
  NSelect,
  NSwitch,
  NPopconfirm,
  NScrollbar,
  NEmpty,
  NTooltip,
  type DataTableColumns,
} from 'naive-ui';
import { Plus, Upload } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtBytes, fmtTime } from '@/lib/format';
import { useAppStore, useAuthStore } from '@/store';
import { confirmAction, notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';
import CloudFunctionWorkbench, { type CloudFunctionRecord } from '@/components/CloudFunctionWorkbench.vue';

const store = useAppStore();
const authStore = useAuthStore();
const tab = ref<'vars' | 'functions' | 'resources' | 'announcements'>('vars');

// 1. 远程变量
const vars = ref<any[]>([]);
const varModal = ref(false);
const varForm = reactive({ key: '', value: '', remark: '', trial_visible: false });

async function loadVars() {
  if (!store.activeAppId) {
    vars.value = [];
    return;
  }
  try {
    vars.value = await consoleApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/variables`);
  } catch (e: any) {
    notify.error(e.message || '加载远程变量失败');
  }
}

function openVar(v?: any) {
  Object.assign(
    varForm,
    v
      ? { key: v.key, value: v.value, remark: v.remark, trial_visible: Boolean(v.trial_visible) }
      : { key: '', value: '', remark: '', trial_visible: false },
  );
  varModal.value = true;
}

async function saveVar() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  if (!varForm.key.trim()) return notify.error('请填写变量键名');
  try {
    await consoleApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/variables`, varForm);
    notify.success('远程变量已保存，客户端将在下次心跳热更新');
    varModal.value = false;
    await loadVars();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delVar(key: string) {
  if (!store.activeAppId) return;
  try {
    await consoleApi.del(`/apps/${encodeURIComponent(store.activeAppId)}/variables/${encodeURIComponent(key)}`);
    notify.success('变量已删除');
    await loadVars();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 2. 云函数
const funcs = ref<any[]>([]);
const fnModal = ref(false);
const fnEditing = ref<CloudFunctionRecord | null>(null);

async function loadFuncs() {
  if (!store.activeAppId) {
    funcs.value = [];
    return;
  }
  try {
    funcs.value = await consoleApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/functions`);
  } catch (e: any) {
    notify.error(e.message || '加载云函数失败');
  }
}

function openFn(f?: any) {
  fnEditing.value = f ? { ...f } : null;
  fnModal.value = true;
}

async function delFn(f: any) {
  if (!(await confirmAction({ title: `删除云函数「${f.name}」`, message: '客户端将无法再调用此函数。', danger: true }))) return;
  try {
    await consoleApi.del(`/functions/${f.id}`);
    notify.success('云函数已删除');
    await loadFuncs();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 3. 资源文件
const resources = ref<any[]>([]);
const resModal = ref(false);
const resFileInput = ref<HTMLInputElement | null>(null);
const resForm = reactive({ name: '', filename: '', content_type: '', data_base64: '', remark: '', enabled: true, trial_visible: false });
const resUploading = ref(false);

async function loadResources() {
  if (!store.activeAppId) {
    resources.value = [];
    return;
  }
  try {
    resources.value = await consoleApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/resources`);
  } catch (e: any) {
    notify.error(e.message || '加载资源文件失败');
  }
}

function openResModal() {
  Object.assign(resForm, { name: '', filename: '', content_type: '', data_base64: '', remark: '', enabled: true, trial_visible: false });
  if (resFileInput.value) resFileInput.value.value = '';
  resModal.value = true;
}

function onPickFile(e: Event) {
  const file = (e.target as HTMLInputElement).files?.[0];
  if (!file) return;
  resForm.filename = file.name;
  if (!resForm.name) resForm.name = file.name.replace(/[^a-zA-Z0-9_.-]/g, '_').slice(0, 64);
  resForm.content_type = file.type || 'application/octet-stream';
  const reader = new FileReader();
  reader.onload = () => {
    const str = String(reader.result || '');
    resForm.data_base64 = str.includes(',') ? str.split(',')[1]! : str;
  };
  reader.readAsDataURL(file);
}

async function uploadResource() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  if (!resForm.name.trim() || !resForm.data_base64) return notify.error('请选择文件并填写资源名');
  resUploading.value = true;
  try {
    await consoleApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/resources`, resForm);
    notify.success('资源文件已上传');
    resModal.value = false;
    Object.assign(resForm, { name: '', filename: '', content_type: '', data_base64: '', remark: '', enabled: true, trial_visible: false });
    if (resFileInput.value) resFileInput.value.value = '';
    await loadResources();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    resUploading.value = false;
  }
}

async function toggleResource(r: any) {
  try {
    await consoleApi.put(`/resources/${r.id}`, { enabled: !r.enabled });
    await loadResources();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function toggleResourceTrial(r: any) {
  try {
    await consoleApi.put(`/resources/${r.id}`, { trial_visible: !r.trial_visible });
    await loadResources();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delResource(r: any) {
  try {
    await consoleApi.del(`/resources/${r.id}`);
    notify.success('资源已删除');
    await loadResources();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 4. 客户端公告
const announcements = ref<any[]>([]);
const annModal = ref(false);
const annForm = reactive({ id: 0, title: '', content: '', type: 'info' as 'info' | 'warning' | 'popup', enabled: true, sort: 0 });

async function loadAnnouncements() {
  if (!store.activeAppId) {
    announcements.value = [];
    return;
  }
  try {
    announcements.value = await consoleApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/announcements`);
  } catch (e: any) {
    notify.error(e.message || '加载客户端公告失败');
  }
}

function openAnn(a?: any) {
  Object.assign(
    annForm,
    a
      ? { id: a.id, title: a.title, content: a.content, type: a.type, enabled: Boolean(a.enabled), sort: a.sort }
      : { id: 0, title: '', content: '', type: 'info', enabled: true, sort: 0 },
  );
  annModal.value = true;
}

async function saveAnn() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  if (!annForm.title.trim()) return notify.error('请填写公告标题');
  const payload = { ...annForm, sort: Math.floor(annForm.sort ?? 0) };
  try {
    if (annForm.id) {
      await consoleApi.put(`/apps/${encodeURIComponent(store.activeAppId)}/announcements/${annForm.id}`, payload);
    } else {
      await consoleApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/announcements`, payload);
    }
    notify.success('公告已保存');
    annModal.value = false;
    await loadAnnouncements();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delAnn(id: number) {
  try {
    await consoleApi.del(`/announcements/${id}`);
    notify.success('公告已删除');
    await loadAnnouncements();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function loadAll() {
  await Promise.all([loadVars(), loadFuncs(), loadResources(), loadAnnouncements()]);
}

watch(() => store.activeAppId, loadAll);
onMounted(loadAll);

const varColumns = computed<DataTableColumns<any>>(() => [
  {
    title: '键名',
    key: 'key',
    width: 180,
    render: (v) => h('span', { class: 'mono text-primary', style: 'font-weight:600;font-size:13px;' }, v.key),
  },
  {
    title: '变量值',
    key: 'value',
    minWidth: 260,
    ellipsis: { tooltip: true },
    render: (v) =>
      h('div', { style: 'display:flex;align-items:center;gap:4px;' }, [
        h('span', { class: 'mono truncate', style: 'font-size:12.5px;max-width:340px;' }, v.value),
        h(CopyBtn, { text: v.value, label: '已复制变量值' }),
      ]),
  },
  {
    title: '试用可见',
    key: 'trial_visible',
    width: 110,
    render: (v) => h(NTag, { size: 'small', bordered: false, type: v.trial_visible ? 'success' : 'default' }, () => (v.trial_visible ? '试用可见' : '仅正式卡')),
  },
  { title: '备注', key: 'remark', width: 200, ellipsis: { tooltip: true }, render: (v) => v.remark || '—' },
  {
    title: '操作',
    key: 'actions',
    width: 112,
    fixed: 'right',
    render: (v) =>
      authStore.canWrite
        ? h('div', { style: 'display:inline-flex;gap:12px;white-space:nowrap;' }, [
            h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => openVar(v) }, () => '编辑'),
            h(
              NPopconfirm,
              { onPositiveClick: () => delVar(v.key) },
              {
                trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '删除'),
                default: () => `删除变量「${v.key}」？`,
              },
            ),
          ])
        : h('span', { class: 'muted' }, '只读'),
  },
]);

const fnColumns = computed<DataTableColumns<any>>(() => [
  {
    title: '函数名',
    key: 'name',
    width: 180,
    render: (f) => h('span', { class: 'mono text-primary', style: 'font-weight:600;font-size:13px;' }, f.name),
  },
  {
    title: '单次扣点',
    key: 'cost',
    width: 96,
    render: (f) =>
      f.cost > 0
        ? h('span', { class: 'mono text-primary', style: 'font-size:12.5px;' }, `${f.cost} 点`)
        : h('span', { class: 'mono muted', style: 'font-size:12.5px;' }, '免费'),
  },
  {
    title: '单卡日限',
    key: 'daily_limit',
    width: 96,
    render: (f) =>
      f.daily_limit > 0
        ? h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, `${f.daily_limit} 次`)
        : h('span', { class: 'mono muted', style: 'font-size:12.5px;' }, '不限'),
  },
  {
    title: '累计调用',
    key: 'call_count',
    width: 96,
    render: (f) => h('span', { class: 'mono text-secondary' }, String(f.call_count)),
  },
  {
    title: '状态',
    key: 'enabled',
    width: 84,
    render: (f) => h(NTag, { size: 'small', bordered: false, type: f.enabled ? 'success' : 'default' }, () => (f.enabled ? '启用' : '停用')),
  },
  { title: '说明', key: 'remark', minWidth: 180, ellipsis: { tooltip: true }, render: (f) => f.remark || '—' },
  {
    title: '操作',
    key: 'actions',
    width: 146,
    fixed: 'right',
    render: (f) =>
      authStore.isSuperAdmin
        ? h('div', { style: 'display:inline-flex;gap:12px;white-space:nowrap;' }, [
            h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => openFn(f) }, () => '编辑 / 调试'),
            h(NButton, { text: true, size: 'small', type: 'error', onClick: () => delFn(f) }, () => '删除'),
          ])
        : h('span', { class: 'muted' }, '需超管'),
  },
]);

const resColumns = computed<DataTableColumns<any>>(() => [
  {
    title: '资源标识',
    key: 'name',
    width: 180,
    render: (r) => h('span', { class: 'mono', style: 'font-weight:600;' }, r.name),
  },
  {
    title: '文件名',
    key: 'filename',
    width: 190,
    ellipsis: { tooltip: true },
    render: (r) => h('span', null, r.filename || '—'),
  },
  {
    title: '文件大小',
    key: 'size',
    width: 100,
    render: (r) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, fmtBytes(r.size)),
  },
  {
    title: 'MD5 校验值',
    key: 'md5',
    minWidth: 260,
    render: (r) =>
      h('div', { style: 'display:flex;align-items:center;gap:4px;' }, [
        h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, r.md5),
        h(CopyBtn, { text: r.md5, label: '已复制 MD5' }),
      ]),
  },
  {
    title: '试用下载',
    key: 'trial_visible',
    width: 100,
    render: (r) => h(NTag, { size: 'small', bordered: false, type: r.trial_visible ? 'info' : 'default' }, () => (r.trial_visible ? '试用可下' : '仅正式卡')),
  },
  {
    title: '状态',
    key: 'enabled',
    width: 96,
    render: (r) => h(NTag, { size: 'small', bordered: false, type: r.enabled ? 'success' : 'default' }, () => (r.enabled ? '开放下载' : '已停用')),
  },
  {
    title: '操作',
    key: 'actions',
    width: 176,
    fixed: 'right',
    render: (r) =>
      authStore.canWrite
        ? h('div', { style: 'display:inline-flex;gap:10px;white-space:nowrap;' }, [
            h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => toggleResource(r) }, () => (r.enabled ? '停用' : '启用')),
            h(NButton, { text: true, size: 'small', onClick: () => toggleResourceTrial(r) }, () => (r.trial_visible ? '仅正式卡' : '放行试用')),
            h(
              NPopconfirm,
              { onPositiveClick: () => delResource(r) },
              {
                trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '删除'),
                default: () => `删除资源「${r.name}」？`,
              },
            ),
          ])
        : h('span', { class: 'muted' }, '只读'),
  },
]);

const annTypeOptions = [
  { label: '普通通知 (info)', value: 'info' },
  { label: '重要警告 (warning)', value: 'warning' },
  { label: '弹窗强提示 (popup)', value: 'popup' },
];
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">云端配置</h1>
        <p class="page-head-sub">管理远程变量热更新、隔离沙箱云函数、云端资源与客户端公告</p>
      </div>
      <div>
        <NTooltip v-if="tab === 'vars'" :disabled="authStore.canWrite">
          <template #trigger>
            <NButton type="primary" :disabled="!authStore.canWrite" @click="openVar()">
              <template #icon><NIcon :size="15"><Plus /></NIcon></template>
              新增变量
            </NButton>
          </template>
          只读观察者无权操作
        </NTooltip>
        <NTooltip v-else-if="tab === 'functions'" :disabled="authStore.isSuperAdmin">
          <template #trigger>
            <NButton type="primary" :disabled="!authStore.isSuperAdmin" @click="openFn()">
              <template #icon><NIcon :size="15"><Plus /></NIcon></template>
              新建云函数
            </NButton>
          </template>
          仅超级管理员可读写沙箱云函数
        </NTooltip>
        <NTooltip v-else-if="tab === 'resources'" :disabled="authStore.canWrite">
          <template #trigger>
            <NButton type="primary" :disabled="!authStore.canWrite" @click="openResModal">
              <template #icon><NIcon :size="15"><Upload /></NIcon></template>
              上传资源
            </NButton>
          </template>
          只读观察者无权上传
        </NTooltip>
        <NTooltip v-else :disabled="authStore.canWrite">
          <template #trigger>
            <NButton type="primary" :disabled="!authStore.canWrite" @click="openAnn()">
              <template #icon><NIcon :size="15"><Plus /></NIcon></template>
              发布公告
            </NButton>
          </template>
          只读观察者无权发布公告
        </NTooltip>
      </div>
    </div>

    <NTabs v-model:value="tab" type="line" style="flex-shrink: 0;">
      <NTab name="vars">远程变量 ({{ vars.length }})</NTab>
      <NTab name="functions">云函数 ({{ funcs.length }})</NTab>
      <NTab name="resources">资源文件 ({{ resources.length }})</NTab>
      <NTab name="announcements">客户端公告 ({{ announcements.length }})</NTab>
    </NTabs>

    <NCard v-if="tab === 'vars'" bordered class="table-card-fill">
      <NDataTable :columns="varColumns" :data="vars" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="880" flex-height />
    </NCard>

    <NCard v-else-if="tab === 'functions'" bordered class="table-card-fill">
      <NDataTable :columns="fnColumns" :data="funcs" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="920" flex-height />
    </NCard>

    <NCard v-else-if="tab === 'resources'" bordered class="table-card-fill">
      <NDataTable :columns="resColumns" :data="resources" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="960" flex-height />
    </NCard>

    <NCard v-else bordered class="table-card-fill">
      <NScrollbar style="flex: 1; min-height: 0;" content-style="padding: 16px 20px;">
        <NEmpty v-if="announcements.length === 0" description="暂无客户端公告" style="padding: 48px 0;" />
        <div v-else class="flex-col" style="gap: 12px;">
          <div v-for="a in announcements" :key="a.id" class="soft-panel flex-between" style="align-items: flex-start;">
            <div style="min-width: 0; flex: 1;">
              <div class="flex-row" style="flex-wrap: wrap;">
                <strong style="font-size: 14px;">{{ a.title }}</strong>
                <NTag size="small" :bordered="false" :type="a.type === 'warning' ? 'warning' : 'info'">
                  {{ a.type === 'warning' ? '重要警告' : a.type === 'popup' ? '弹窗公告' : '普通通知' }}
                </NTag>
                <NTag size="small" :bordered="false" :type="a.enabled ? 'success' : 'default'">{{ a.enabled ? '生效中' : '已关闭' }}</NTag>
              </div>
              <p class="text-secondary" style="margin: 6px 0 0; font-size: 13px; white-space: pre-line;">{{ a.content }}</p>
              <div class="mono muted" style="font-size: 11.5px; margin-top: 6px;">{{ fmtTime(a.created_at) }}</div>
            </div>
            <div v-if="authStore.canWrite" class="flex-row" style="flex-shrink: 0; gap: 12px;">
              <NButton text size="small" type="primary" @click="openAnn(a)">编辑</NButton>
              <NPopconfirm @positive-click="delAnn(a.id)">
                <template #trigger>
                  <NButton text size="small" type="error">删除</NButton>
                </template>
                确认删除此公告？
              </NPopconfirm>
            </div>
          </div>
        </div>
      </NScrollbar>
    </NCard>

    <!-- 变量 Modal（520px） -->
    <NModal v-model:show="varModal" preset="card" title="保存远程变量" style="width: 520px;">
      <NForm label-placement="top">
        <NFormItem label="变量键名">
          <NInput v-model:value="varForm.key" placeholder="如 api_url" class="mono" />
        </NFormItem>
        <NFormItem label="变量值（支持纯文本或 JSON）">
          <NInput v-model:value="varForm.value" type="textarea" :rows="4" class="mono" />
        </NFormItem>
        <NFormItem label="备注">
          <NInput v-model:value="varForm.remark" placeholder="可选" />
        </NFormItem>
        <div class="soft-panel flex-between">
          <div>
            <div style="font-size: 13px; font-weight: 500;">允许免费试用会话读取</div>
            <div class="muted" style="font-size: 12px;">核心业务参数建议保持关闭</div>
          </div>
          <NSwitch v-model:value="varForm.trial_visible" />
        </div>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="varModal = false">取消</NButton>
          <NButton type="primary" @click="saveVar">保存变量</NButton>
        </div>
      </template>
    </NModal>

    <!-- 宽屏分栏云函数工作台（左编辑+模拟 ctx/console 调试｜右交互式 params/ctx 字典+点击插入+C++ SDK 示例） -->
    <CloudFunctionWorkbench
      v-model:show="fnModal"
      :app-id="store.activeAppId"
      :latest-version="store.activeApp?.latest_version"
      :editing="fnEditing"
      :remote-vars="vars"
      @saved="loadFuncs"
    />

    <!-- 上传资源 Modal（520px） -->
    <NModal v-model:show="resModal" preset="card" title="上传资源文件" style="width: 520px;">
      <NForm label-placement="top">
        <NFormItem label="选择本地文件">
          <input ref="resFileInput" type="file" style="font-size: 13px;" @change="onPickFile" />
        </NFormItem>
        <NFormItem label="资源标识（SDK 按此名下载）">
          <NInput v-model:value="resForm.name" :maxlength="64" placeholder="如 plugin.dll" class="mono" />
        </NFormItem>
        <NFormItem label="备注">
          <NInput v-model:value="resForm.remark" placeholder="可选" />
        </NFormItem>
        <div class="soft-panel flex-between">
          <div>
            <div style="font-size: 13px; font-weight: 500;">允许免费试用会话下载</div>
            <div class="muted" style="font-size: 12px;">付费核心资源建议保持关闭（默认仅正式卡可下）</div>
          </div>
          <NSwitch v-model:value="resForm.trial_visible" />
        </div>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="resModal = false">取消</NButton>
          <NButton type="primary" :loading="resUploading" @click="uploadResource">上传资源</NButton>
        </div>
      </template>
    </NModal>

    <!-- 公告 Modal（520px） -->
    <NModal v-model:show="annModal" preset="card" :title="annForm.id ? '编辑公告' : '发布客户端公告'" style="width: 520px;">
      <NForm label-placement="top">
        <NFormItem label="公告标题">
          <NInput v-model:value="annForm.title" placeholder="简明标题" />
        </NFormItem>
        <div style="display: grid; grid-template-columns: 1fr 1fr; gap: 12px;">
          <NFormItem label="展示类型">
            <NSelect v-model:value="annForm.type" :options="annTypeOptions" />
          </NFormItem>
          <NFormItem label="排序值">
            <NInputNumber v-model:value="annForm.sort" style="width: 100%;" />
          </NFormItem>
        </div>
        <NFormItem label="正文内容">
          <NInput v-model:value="annForm.content" type="textarea" :rows="4" />
        </NFormItem>
        <div class="flex-row">
          <NSwitch v-model:value="annForm.enabled" size="small" />
          <span style="font-size: 13px;">立即生效</span>
        </div>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="annModal = false">取消</NButton>
          <NButton type="primary" @click="saveAnn">保存公告</NButton>
        </div>
      </template>
    </NModal>
  </div>
</template>

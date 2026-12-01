<script setup lang="ts">
import type { DataTableColumns, FormInst, FormRules, UploadFileInfo } from 'naive-ui'
import { NButton, NTag, NPopconfirm, NTooltip } from 'naive-ui'
import { Plus, Upload, Search, FileUp } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtBytes, fmtTime } from '@/lib/format';
import { useAppStore, useAuthStore } from '@/store';
import { confirmAction, notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';
import CloudFunctionWorkbench, { type CloudFunctionRecord } from '@/components/CloudFunctionWorkbench.vue';

const store = useAppStore();
const authStore = useAuthStore();
const canWriteCloud = computed(() => authStore.hasPerm('cloud:write'));
const canWriteFunctions = computed(() => authStore.hasPerm('functions:write'));
const tab = ref<'vars' | 'functions' | 'resources'>('vars');
const keyword = ref('');
const resFileSize = ref(0);

watch(tab, () => {
  keyword.value = '';
});

// 1. 远程变量
const vars = ref<any[]>([]);
const varModal = ref(false);
const varEditing = ref(false);
const varFormRef = ref<FormInst | null>(null);
const varForm = reactive({ key: '', value: '', remark: '', trial_visible: false, start_at: null as number | null });
const varFormRules: FormRules = {
  key: [{ required: true, message: '请输入变量键名', trigger: ['blur', 'input'] }],
};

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
  varEditing.value = Boolean(v);
  Object.assign(
    varForm,
    v
      ? {
          key: v.key,
          value: v.value,
          remark: v.remark || '',
          trial_visible: Boolean(v.trial_visible),
          start_at: v.start_at ?? null,
        }
      : { key: '', value: '', remark: '', trial_visible: false, start_at: null },
  );
  varModal.value = true;
  nextTick(() => varFormRef.value?.restoreValidation());
}

async function saveVar() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  try {
    await varFormRef.value?.validate();
  } catch {
    return;
  }
  try {
    await consoleApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/variables`, {
      key: varForm.key.trim(),
      value: varForm.value,
      remark: varForm.remark,
      trial_visible: varForm.trial_visible,
      start_at: varForm.start_at,
    });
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
const resFormRef = ref<FormInst | null>(null);
const resForm = reactive({ name: '', filename: '', content_type: '', data_base64: '', remark: '', enabled: true, trial_visible: false });
const resFormRules: FormRules = {
  data_base64: [{ required: true, message: '请先选择要上传的本地文件', trigger: 'change' }],
  name: [{ required: true, message: '请输入资源标识', trigger: ['blur', 'input'] }],
};
const resUploading = ref(false);
const resEditModal = ref(false);
const resEditId = ref<number | null>(null);
const resEditSaving = ref(false);
const resEditForm = reactive({ name: '', filename: '', remark: '', enabled: true, trial_visible: false });

function openResEdit(r: any) {
  resEditId.value = r.id;
  resEditForm.name = r.name || '';
  resEditForm.filename = r.filename || '';
  resEditForm.remark = r.remark || '';
  resEditForm.enabled = Boolean(r.enabled);
  resEditForm.trial_visible = Boolean(r.trial_visible);
  resEditModal.value = true;
}

async function saveResEdit() {
  if (!resEditId.value) return;
  resEditSaving.value = true;
  try {
    await consoleApi.put(`/resources/${resEditId.value}`, {
      filename: resEditForm.filename.trim(),
      remark: resEditForm.remark,
      enabled: resEditForm.enabled,
      trial_visible: resEditForm.trial_visible,
    });
    notify.success('资源属性已更新');
    resEditModal.value = false;
    await loadResources();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    resEditSaving.value = false;
  }
}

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
  resFileSize.value = 0;
  resModal.value = true;
  nextTick(() => resFormRef.value?.restoreValidation());
}

function onUploadFileChange(options: { file: UploadFileInfo }) {
  const file = options.file.file;
  if (!file) return;
  resForm.filename = file.name;
  resFileSize.value = file.size;
  if (!resForm.name) resForm.name = file.name.replace(/[^a-zA-Z0-9_.-]/g, '_').slice(0, 64);
  resForm.content_type = file.type || 'application/octet-stream';
  const reader = new FileReader();
  reader.onload = () => {
    const str = String(reader.result || '');
    resForm.data_base64 = str.includes(',') ? str.split(',')[1]! : str;
    nextTick(() => resFormRef.value?.restoreValidation());
  };
  reader.readAsDataURL(file);
}

async function uploadResource() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  try {
    await resFormRef.value?.validate();
  } catch {
    return;
  }
  resUploading.value = true;
  try {
    await consoleApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/resources`, resForm);
    notify.success('资源文件已上传');
    resModal.value = false;
    Object.assign(resForm, { name: '', filename: '', content_type: '', data_base64: '', remark: '', enabled: true, trial_visible: false });
    resFileSize.value = 0;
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

async function loadAll() {
  await Promise.all([loadVars(), loadFuncs(), loadResources()]);
}

watch(() => store.activeAppId, loadAll);
onMounted(loadAll);

const filteredVars = computed(() => {
  const kw = keyword.value.trim().toLowerCase();
  if (!kw) return vars.value;
  return vars.value.filter((v) => `${v.key} ${v.value} ${v.remark || ''}`.toLowerCase().includes(kw));
});

const filteredFuncs = computed(() => {
  const kw = keyword.value.trim().toLowerCase();
  if (!kw) return funcs.value;
  return funcs.value.filter((f) => `${f.name} ${f.remark || ''}`.toLowerCase().includes(kw));
});

const filteredResources = computed(() => {
  const kw = keyword.value.trim().toLowerCase();
  if (!kw) return resources.value;
  return resources.value.filter((r) => `${r.name} ${r.filename || ''} ${r.remark || ''} ${r.md5 || ''}`.toLowerCase().includes(kw));
});

const varColumns = computed<DataTableColumns<any>>(() => [
  {
    title: '键名',
    key: 'key',
    minWidth: 170,
    render: (v) => h('span', { class: 'mono text-primary', style: 'font-weight:600;font-size:13px;' }, v.key),
  },
  {
    title: '变量值',
    key: 'value',
    minWidth: 260,
    ellipsis: { tooltip: true },
    render: (v) =>
      h('div', { style: 'display:flex;align-items:center;gap:4px;' }, [
        h('span', { class: 'mono truncate', style: 'font-size:12.5px;max-width:360px;' }, v.value),
        h(CopyBtn, { text: v.value, label: '已复制变量值' }),
      ]),
  },
  {
    title: '定时生效',
    key: 'start_at',
    width: 158,
    render: (v) => {
      if (!v.start_at) return h('span', { class: 'muted', style: 'font-size:12px;' }, '立即生效');
      const pending = v.start_at > Date.now();
      return pending
        ? h(NTag, { size: 'small', bordered: false, type: 'warning', class: 'mono' }, () => `待生效 ${fmtTime(v.start_at)}`)
        : h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, fmtTime(v.start_at));
    },
  },
  {
    title: '试用可见',
    key: 'trial_visible',
    width: 104,
    render: (v) => h(NTag, { size: 'small', bordered: false, type: v.trial_visible ? 'success' : 'default' }, () => (v.trial_visible ? '试用可见' : '仅正式卡')),
  },
  { title: '备注', key: 'remark', minWidth: 170, ellipsis: { tooltip: true }, render: (v) => v.remark || '—' },
  {
    title: '操作',
    key: 'actions',
    width: 112,
    align: 'right',
    fixed: 'right',
    render: (v) =>
      canWriteCloud.value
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
    minWidth: 170,
    render: (f) => h('span', { class: 'mono text-primary', style: 'font-weight:600;font-size:13px;' }, f.name),
  },
  {
    title: '单次扣点',
    key: 'cost',
    width: 92,
    render: (f) =>
      f.cost > 0
        ? h('span', { class: 'mono text-primary', style: 'font-size:12.5px;' }, `${f.cost} 点`)
        : h('span', { class: 'mono muted', style: 'font-size:12.5px;' }, '免费'),
  },
  {
    title: '单卡日限',
    key: 'daily_limit',
    width: 92,
    render: (f) =>
      f.daily_limit > 0
        ? h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, `${f.daily_limit} 次`)
        : h('span', { class: 'mono muted', style: 'font-size:12.5px;' }, '不限'),
  },
  {
    title: '超时上限',
    key: 'timeout_ms',
    width: 92,
    render: (f) => h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, `${f.timeout_ms ?? 1000}ms`),
  },
  {
    title: '累计调用',
    key: 'call_count',
    width: 92,
    render: (f) => h('span', { class: 'mono text-secondary' }, String(f.call_count)),
  },
  {
    title: '状态',
    key: 'enabled',
    width: 118,
    render: (f) =>
      h('div', { style: 'display:inline-flex;align-items:center;gap:6px;' }, [
        h(NTag, { size: 'small', bordered: false, type: f.enabled ? 'success' : 'default' }, () => (f.enabled ? '启用' : '停用')),
        f.last_error
          ? h(
              NTooltip,
              null,
              {
                trigger: () => h(NTag, { size: 'small', bordered: false, type: 'error' }, () => '最近异常'),
                default: () => f.last_error,
              },
            )
          : null,
      ]),
  },
  { title: '说明', key: 'remark', minWidth: 160, ellipsis: { tooltip: true }, render: (f) => f.remark || '—' },
  {
    title: '操作',
    key: 'actions',
    width: 146,
    align: 'right',
    fixed: 'right',
    render: (f) =>
      canWriteFunctions.value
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
    minWidth: 160,
    render: (r) => h('span', { class: 'mono', style: 'font-weight:600;' }, r.name),
  },
  {
    title: '文件名',
    key: 'filename',
    minWidth: 160,
    ellipsis: { tooltip: true },
    render: (r) => h('span', null, r.filename || '—'),
  },
  {
    title: '大小',
    key: 'size',
    width: 92,
    render: (r) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, fmtBytes(r.size)),
  },
  {
    title: 'MD5 校验值',
    key: 'md5',
    minWidth: 230,
    render: (r) =>
      h('div', { style: 'display:flex;align-items:center;gap:4px;' }, [
        h('span', { class: 'mono text-secondary', style: 'font-size:12px;' }, r.md5),
        h(CopyBtn, { text: r.md5, label: '已复制 MD5' }),
      ]),
  },
  {
    title: '备注',
    key: 'remark',
    width: 150,
    ellipsis: { tooltip: true },
    render: (r) => h('span', { class: r.remark ? 'text-secondary' : 'muted', style: 'font-size:12px;' }, r.remark || '—'),
  },
  {
    title: '试用下载',
    key: 'trial_visible',
    width: 96,
    render: (r) => h(NTag, { size: 'small', bordered: false, type: r.trial_visible ? 'info' : 'default' }, () => (r.trial_visible ? '试用可下' : '仅正式卡')),
  },
  {
    title: '状态',
    key: 'enabled',
    width: 90,
    render: (r) => h(NTag, { size: 'small', bordered: false, type: r.enabled ? 'success' : 'default' }, () => (r.enabled ? '开放下载' : '已停用')),
  },
  {
    title: '操作',
    key: 'actions',
    width: 210,
    align: 'right',
    fixed: 'right',
    render: (r) =>
      canWriteCloud.value
        ? h('div', { style: 'display:inline-flex;gap:10px;white-space:nowrap;' }, [
            h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => openResEdit(r) }, () => '编辑'),
            h(NButton, { text: true, size: 'small', onClick: () => toggleResource(r) }, () => (r.enabled ? '停用' : '启用')),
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

</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">云端配置</h1>
        <p class="page-head-sub">管理远程变量热更新、隔离沙箱云函数与云端静态资源</p>
      </div>
      <div>
        <n-tooltip v-if="tab === 'vars'" :disabled="canWriteCloud">
          <template #trigger>
            <n-button type="primary" :disabled="!canWriteCloud" @click="openVar()">
              <template #icon><n-icon :size="15"><Plus /></n-icon></template>
              新增变量
            </n-button>
          </template>
          当前角色无云端配置写权限
        </n-tooltip>
        <n-tooltip v-else-if="tab === 'functions'" :disabled="canWriteFunctions">
          <template #trigger>
            <n-button type="primary" :disabled="!canWriteFunctions" @click="openFn()">
              <template #icon><n-icon :size="15"><Plus /></n-icon></template>
              新建云函数
            </n-button>
          </template>
          仅超级管理员可读写沙箱云函数
        </n-tooltip>
        <n-tooltip v-else :disabled="canWriteCloud">
          <template #trigger>
            <n-button type="primary" :disabled="!canWriteCloud" @click="openResModal">
              <template #icon><n-icon :size="15"><Upload /></n-icon></template>
              上传资源
            </n-button>
          </template>
          当前角色无云端资源写权限
        </n-tooltip>
      </div>
    </div>

    <n-card bordered class="table-card-fill">
      <div class="table-toolbar has-tabs">
        <n-tabs v-model:value="tab" type="line" size="small" class="table-toolbar-tabs">
          <n-tab name="vars">
            远程变量
            <span class="mono muted" style="font-size: 12px; margin-left: 6px;">{{ vars.length }}</span>
          </n-tab>
          <n-tab name="functions">
            云函数
            <span class="mono muted" style="font-size: 12px; margin-left: 6px;">{{ funcs.length }}</span>
          </n-tab>
          <n-tab name="resources">
            资源文件
            <span class="mono muted" style="font-size: 12px; margin-left: 6px;">{{ resources.length }}</span>
          </n-tab>
        </n-tabs>

        <div class="table-toolbar-right">
          <n-input
            v-model:value="keyword"
            size="small"
            clearable
            :placeholder="tab === 'vars' ? '搜索键名 / 变量值 / 备注' : tab === 'functions' ? '搜索函数名 / 说明' : '搜索资源标识 / 文件名 / 备注'"
            style="width: 224px;"
          >
            <template #prefix>
              <n-icon :size="13" class="muted"><Search /></n-icon>
            </template>
          </n-input>
        </div>
      </div>

      <n-data-table v-if="tab === 'vars'" :columns="varColumns" :data="filteredVars" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="960" flex-height />
      <n-data-table v-else-if="tab === 'functions'" :columns="fnColumns" :data="filteredFuncs" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="980" flex-height />
      <n-data-table v-else :columns="resColumns" :data="filteredResources" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="1120" flex-height />
    </n-card>

    <!-- 变量 Modal（520px） -->
    <n-modal v-model:show="varModal" preset="card" :title="varEditing ? '编辑远程变量' : '新增远程变量'" style="width: 520px;">
      <n-form ref="varFormRef" :model="varForm" :rules="varFormRules" label-placement="top">
        <n-form-item label="变量键名" path="key">
          <n-input v-model:value="varForm.key" :disabled="varEditing" placeholder="如 api_url" class="mono" />
        </n-form-item>
        <n-form-item label="变量值（支持纯文本或 JSON）">
          <n-input v-model:value="varForm.value" type="textarea" :rows="4" class="mono" />
        </n-form-item>
        <n-form-item label="定时生效时间（可选，留空立即下发）">
          <n-date-picker
            v-model:value="varForm.start_at"
            type="datetime"
            clearable
            placeholder="留空则保存后立即生效"
            style="width: 100%;"
          />
        </n-form-item>
        <n-form-item label="备注">
          <n-input v-model:value="varForm.remark" placeholder="可选" />
        </n-form-item>
        <div class="soft-panel flex-between">
          <div>
            <div style="font-size: 13px; font-weight: 500;">允许免费试用会话读取</div>
            <div class="muted" style="font-size: 12px;">核心业务参数建议保持关闭</div>
          </div>
          <n-switch v-model:value="varForm.trial_visible" />
        </div>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="varModal = false">取消</n-button>
          <n-button type="primary" @click="saveVar">保存变量</n-button>
        </div>
      </template>
    </n-modal>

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
    <n-modal v-model:show="resModal" preset="card" title="上传资源文件" style="width: 520px;">
      <n-form ref="resFormRef" :model="resForm" :rules="resFormRules" label-placement="top">
        <n-form-item label="选择本地文件" path="data_base64">
          <div class="soft-panel flex-between" style="width: 100%; padding: 10px 12px;">
            <div class="flex-row" style="min-width: 0; gap: 8px;">
              <n-icon :size="16" class="text-primary"><FileUp /></n-icon>
              <div style="min-width: 0;">
                <div class="truncate" style="font-size: 13px; font-weight: 500;">
                  {{ resForm.filename || '未选择文件' }}
                </div>
                <div class="mono muted" style="font-size: 11.5px;">
                  {{ resFileSize > 0 ? fmtBytes(resFileSize) : '点击右侧按钮选择要上传的本地文件' }}
                </div>
              </div>
            </div>
            <n-upload
              :default-upload="false"
              :show-file-list="false"
              :file-list="[]"
              style="width: auto; flex-shrink: 0;"
              @change="onUploadFileChange"
            >
              <n-button size="small" secondary>
                {{ resForm.filename ? '重新选择' : '选择文件' }}
              </n-button>
            </n-upload>
          </div>
        </n-form-item>
        <n-form-item label="资源标识（SDK 按此名下载）" path="name">
          <n-input v-model:value="resForm.name" :maxlength="64" placeholder="如 plugin.dll" class="mono" />
        </n-form-item>
        <n-form-item label="备注">
          <n-input v-model:value="resForm.remark" placeholder="可选" />
        </n-form-item>
        <div class="soft-panel flex-between">
          <div>
            <div style="font-size: 13px; font-weight: 500;">允许免费试用会话下载</div>
            <div class="muted" style="font-size: 12px;">付费核心资源建议保持关闭（默认仅正式卡可下）</div>
          </div>
          <n-switch v-model:value="resForm.trial_visible" />
        </div>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="resModal = false">取消</n-button>
          <n-button type="primary" :loading="resUploading" @click="uploadResource">上传资源</n-button>
        </div>
      </template>
    </n-modal>

    <!-- 编辑资源属性 Modal（460px） -->
    <n-modal v-model:show="resEditModal" preset="card" :title="`编辑资源属性 · ${resEditForm.name}`" style="width: 460px;">
      <n-form label-placement="top">
        <n-form-item label="下载文件名">
          <n-input v-model:value="resEditForm.filename" placeholder="客户端保存时建议使用的文件名" />
        </n-form-item>
        <n-form-item label="备注">
          <n-input v-model:value="resEditForm.remark" placeholder="资源用途或版本说明" />
        </n-form-item>
        <div class="flex-col" style="gap: 8px;">
          <div class="soft-panel flex-between">
            <div>
              <div style="font-size: 13px; font-weight: 500;">开放客户端下载</div>
              <div class="muted" style="font-size: 12px;">停用后客户端请求该资源将返回不可用</div>
            </div>
            <n-switch v-model:value="resEditForm.enabled" />
          </div>
          <div class="soft-panel flex-between">
            <div>
              <div style="font-size: 13px; font-weight: 500;">允许免费试用会话下载</div>
              <div class="muted" style="font-size: 12px;">付费核心资源建议保持关闭</div>
            </div>
            <n-switch v-model:value="resEditForm.trial_visible" />
          </div>
        </div>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="resEditModal = false">取消</n-button>
          <n-button type="primary" :loading="resEditSaving" @click="saveResEdit">保存修改</n-button>
        </div>
      </template>
    </n-modal>
  </div>
</template>

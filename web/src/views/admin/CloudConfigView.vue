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
import { Plus, Play, Upload } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtBytes, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

const store = useAppStore();
const tab = ref<'vars' | 'functions' | 'resources' | 'announcements'>('vars');

// 1. 远程变量
const vars = ref<any[]>([]);
const varModal = ref(false);
const varForm = reactive({ key: '', value: '', remark: '', trial_visible: false });

async function loadVars() {
  if (!store.activeAppId) return;
  vars.value = await adminApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/variables`);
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
  if (!varForm.key.trim()) return notify.error('请填写变量键名');
  try {
    await adminApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/variables`, varForm);
    notify.success('远程变量已保存，客户端将在下次心跳热更新');
    varModal.value = false;
    await loadVars();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delVar(key: string) {
  await adminApi.del(`/apps/${encodeURIComponent(store.activeAppId)}/variables/${encodeURIComponent(key)}`);
  notify.success('变量已删除');
  await loadVars();
}

// 2. 云函数
const funcs = ref<any[]>([]);
const fnModal = ref(false);
const fnForm = reactive({
  id: 0,
  name: '',
  code: 'function main(params, ctx) {\n  return { ok: true, card: ctx.cardKey, params };\n}',
  enabled: true,
  timeout_ms: 1000,
  daily_limit: 0,
  cost: 0,
  remark: '',
});
const fnTestParams = ref('{"a": 1, "b": 2}');
const fnTestResult = ref('');
const fnTesting = ref(false);

async function loadFuncs() {
  if (!store.activeAppId) return;
  funcs.value = await adminApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/functions`);
}

function openFn(f?: any) {
  fnTestResult.value = '';
  Object.assign(
    fnForm,
    f
      ? {
          id: f.id,
          name: f.name,
          code: f.code || '',
          enabled: Boolean(f.enabled),
          timeout_ms: f.timeout_ms,
          daily_limit: f.daily_limit,
          cost: f.cost,
          remark: f.remark,
        }
      : {
          id: 0,
          name: '',
          code: 'function main(params, ctx) {\n  return { sum: (Number(params.a) || 0) + (Number(params.b) || 0) };\n}',
          enabled: true,
          timeout_ms: 1000,
          daily_limit: 0,
          cost: 0,
          remark: '',
        },
  );
  fnModal.value = true;
}

async function saveFn() {
  if (!fnForm.name.trim()) return notify.error('请填写函数名');
  try {
    if (fnForm.id) {
      await adminApi.put(`/functions/${fnForm.id}`, fnForm);
    } else {
      await adminApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/functions`, fnForm);
    }
    notify.success('云函数已保存');
    fnModal.value = false;
    await loadFuncs();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function testFn() {
  fnTesting.value = true;
  fnTestResult.value = '';
  try {
    const parsedParams = fnTestParams.value.trim() ? JSON.parse(fnTestParams.value) : {};
    const out = await adminApi.post<{ result: unknown; ms: number }>(
      `/apps/${encodeURIComponent(store.activeAppId)}/functions/test`,
      { code: fnForm.code, params: parsedParams, timeout_ms: fnForm.timeout_ms },
    );
    fnTestResult.value = `执行成功 (${out.ms} ms)\n${JSON.stringify(out.result, null, 2)}`;
  } catch (e: any) {
    fnTestResult.value = `执行出错: ${e.message}`;
  } finally {
    fnTesting.value = false;
  }
}

async function delFn(f: any) {
  if (!(await confirmAction({ title: `删除云函数「${f.name}」`, message: '客户端将无法再调用此函数。', danger: true }))) return;
  await adminApi.del(`/functions/${f.id}`);
  notify.success('云函数已删除');
  await loadFuncs();
}

// 3. 资源文件
const resources = ref<any[]>([]);
const resModal = ref(false);
const resForm = reactive({ name: '', filename: '', content_type: '', data_base64: '', remark: '', enabled: true });
const resUploading = ref(false);

async function loadResources() {
  if (!store.activeAppId) return;
  resources.value = await adminApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/resources`);
}

function onPickFile(e: Event) {
  const file = (e.target as HTMLInputElement).files?.[0];
  if (!file) return;
  resForm.filename = file.name;
  if (!resForm.name) resForm.name = file.name.replace(/[^a-zA-Z0-9_.-]/g, '_');
  resForm.content_type = file.type || 'application/octet-stream';
  const reader = new FileReader();
  reader.onload = () => {
    const str = String(reader.result || '');
    resForm.data_base64 = str.includes(',') ? str.split(',')[1]! : str;
  };
  reader.readAsDataURL(file);
}

async function uploadResource() {
  if (!resForm.name.trim() || !resForm.data_base64) return notify.error('请选择文件并填写资源名');
  resUploading.value = true;
  try {
    await adminApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/resources`, resForm);
    notify.success('资源文件已上传');
    resModal.value = false;
    Object.assign(resForm, { name: '', filename: '', content_type: '', data_base64: '', remark: '', enabled: true });
    await loadResources();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    resUploading.value = false;
  }
}

async function toggleResource(r: any) {
  await adminApi.put(`/resources/${r.id}`, { enabled: !r.enabled });
  await loadResources();
}

async function delResource(r: any) {
  await adminApi.del(`/resources/${r.id}`);
  notify.success('资源已删除');
  await loadResources();
}

// 4. 客户端公告
const announcements = ref<any[]>([]);
const annModal = ref(false);
const annForm = reactive({ id: 0, title: '', content: '', type: 'info' as 'info' | 'warning' | 'popup', enabled: true, sort: 0 });

async function loadAnnouncements() {
  if (!store.activeAppId) return;
  announcements.value = await adminApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/announcements`);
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
  if (!annForm.title.trim()) return notify.error('请填写公告标题');
  try {
    if (annForm.id) {
      await adminApi.put(`/apps/${encodeURIComponent(store.activeAppId)}/announcements/${annForm.id}`, annForm);
    } else {
      await adminApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/announcements`, annForm);
    }
    notify.success('公告已保存');
    annModal.value = false;
    await loadAnnouncements();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delAnn(id: number) {
  await adminApi.del(`/announcements/${id}`);
  notify.success('公告已删除');
  await loadAnnouncements();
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
    width: 120,
    fixed: 'right',
    align: 'right',
    render: (v) =>
      store.canWrite
        ? h('div', { style: 'display:inline-flex;gap:12px;' }, [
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
    title: '扣点 / 单卡日限',
    key: 'cost',
    width: 150,
    render: (f) => h('span', { class: 'mono', style: 'font-size:12.5px;' }, `${f.cost} 点 / ${f.daily_limit || '不限'}`),
  },
  {
    title: '累计调用',
    key: 'call_count',
    width: 105,
    render: (f) => h('span', { class: 'mono text-secondary' }, String(f.call_count)),
  },
  {
    title: '状态',
    key: 'enabled',
    width: 90,
    render: (f) => h(NTag, { size: 'small', bordered: false, type: f.enabled ? 'success' : 'default' }, () => (f.enabled ? '启用' : '停用')),
  },
  { title: '说明', key: 'remark', minWidth: 180, ellipsis: { tooltip: true }, render: (f) => f.remark || '—' },
  {
    title: '操作',
    key: 'actions',
    width: 150,
    fixed: 'right',
    align: 'right',
    render: (f) =>
      store.isSuper
        ? h('div', { style: 'display:inline-flex;gap:12px;' }, [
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
    title: '文件名 / 大小',
    key: 'filename',
    width: 220,
    ellipsis: { tooltip: true },
    render: (r) =>
      h('span', null, [
        r.filename,
        h('span', { class: 'mono muted', style: 'margin-left:6px;font-size:12px;' }, `(${fmtBytes(r.size)})`),
      ]),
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
    title: '状态',
    key: 'enabled',
    width: 100,
    render: (r) => h(NTag, { size: 'small', bordered: false, type: r.enabled ? 'success' : 'default' }, () => (r.enabled ? '开放下载' : '已停用')),
  },
  {
    title: '操作',
    key: 'actions',
    width: 130,
    fixed: 'right',
    align: 'right',
    render: (r) =>
      store.canWrite
        ? h('div', { style: 'display:inline-flex;gap:12px;' }, [
            h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => toggleResource(r) }, () => (r.enabled ? '停用' : '启用')),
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
        <NTooltip v-if="tab === 'vars'" :disabled="store.canWrite">
          <template #trigger>
            <NButton type="primary" :disabled="!store.canWrite" @click="openVar()">
              <template #icon><NIcon :size="15"><Plus /></NIcon></template>
              新增变量
            </NButton>
          </template>
          只读观察者无权操作
        </NTooltip>
        <NTooltip v-else-if="tab === 'functions'" :disabled="store.isSuper">
          <template #trigger>
            <NButton type="primary" :disabled="!store.isSuper" @click="openFn()">
              <template #icon><NIcon :size="15"><Plus /></NIcon></template>
              新建云函数
            </NButton>
          </template>
          仅超级管理员可读写沙箱云函数
        </NTooltip>
        <NTooltip v-else-if="tab === 'resources'" :disabled="store.canWrite">
          <template #trigger>
            <NButton type="primary" :disabled="!store.canWrite" @click="resModal = true">
              <template #icon><NIcon :size="15"><Upload /></NIcon></template>
              上传资源
            </NButton>
          </template>
          只读观察者无权上传
        </NTooltip>
        <NTooltip v-else :disabled="store.canWrite">
          <template #trigger>
            <NButton type="primary" :disabled="!store.canWrite" @click="openAnn()">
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
      <NDataTable :columns="fnColumns" :data="funcs" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="880" flex-height />
    </NCard>

    <NCard v-else-if="tab === 'resources'" bordered class="table-card-fill">
      <NDataTable :columns="resColumns" :data="resources" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="880" flex-height />
    </NCard>

    <NCard v-else bordered class="table-card-fill">
      <NScrollbar style="flex: 1; min-height: 0;" content-style="padding: 16px 20px;">
        <NEmpty v-if="announcements.length === 0" description="暂无客户端公告" style="padding: 48px 0;" />
        <div v-else class="flex-col" style="gap: 12px;">
          <div v-for="a in announcements" :key="a.id" class="soft-panel flex-between" style="align-items: flex-start;">
            <div style="min-width: 0; flex: 1;">
              <div class="flex-row" style="flex-wrap: wrap;">
                <strong style="font-size: 14px;">{{ a.title }}</strong>
                <NTag size="small" :bordered="false" :type="a.type === 'warning' ? 'warning' : 'info'">{{ a.type }}</NTag>
                <NTag size="small" :bordered="false" :type="a.enabled ? 'success' : 'default'">{{ a.enabled ? '生效中' : '已关闭' }}</NTag>
              </div>
              <p class="text-secondary" style="margin: 6px 0 0; font-size: 13px; white-space: pre-line;">{{ a.content }}</p>
              <div class="mono muted" style="font-size: 11.5px; margin-top: 6px;">{{ fmtTime(a.created_at) }}</div>
            </div>
            <div v-if="store.canWrite" class="flex-row" style="flex-shrink: 0; gap: 12px;">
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

    <!-- 云函数 Modal（680px） -->
    <NModal v-model:show="fnModal" preset="card" :title="fnForm.id ? `编辑云函数 · ${fnForm.name}` : '新建云函数'" style="width: 680px;" :mask-closable="false">
      <NForm label-placement="top">
        <div style="display: grid; grid-template-columns: repeat(4, 1fr); gap: 10px;">
          <NFormItem label="函数名">
            <NInput v-model:value="fnForm.name" placeholder="add_fn" class="mono" />
          </NFormItem>
          <NFormItem label="每次扣点">
            <NInputNumber v-model:value="fnForm.cost" :min="0" style="width: 100%;" />
          </NFormItem>
          <NFormItem label="单卡日限 (0不限)">
            <NInputNumber v-model:value="fnForm.daily_limit" :min="0" style="width: 100%;" />
          </NFormItem>
          <NFormItem label="超时 (ms)">
            <NInputNumber v-model:value="fnForm.timeout_ms" :min="50" :max="5000" style="width: 100%;" />
          </NFormItem>
        </div>

        <NFormItem label="JavaScript 源码（需定义同步函数 function main(params, ctx)）">
          <NInput v-model:value="fnForm.code" type="textarea" :rows="9" class="mono" :input-props="{ spellcheck: false }" />
        </NFormItem>

        <div class="flex-between" style="margin-bottom: 14px;">
          <NInput v-model:value="fnForm.remark" placeholder="函数用途备注" style="max-width: 340px;" />
          <div class="flex-row">
            <NSwitch v-model:value="fnForm.enabled" size="small" />
            <span style="font-size: 13px;">启用此云函数</span>
          </div>
        </div>

        <div class="soft-panel flex-col" style="gap: 10px;">
          <div class="flex-between">
            <strong style="font-size: 13px;">沙箱在线调试</strong>
            <NButton size="small" secondary :loading="fnTesting" @click="testFn">
              <template #icon><NIcon :size="13"><Play /></NIcon></template>
              试运行
            </NButton>
          </div>
          <NInput v-model:value="fnTestParams" class="mono" placeholder='测试参数 JSON，如 {"a": 1, "b": 2}' />
          <pre v-if="fnTestResult" class="code-box" style="margin: 0; max-height: 140px; overflow: auto;">{{ fnTestResult }}</pre>
        </div>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="fnModal = false">取消</NButton>
          <NButton type="primary" @click="saveFn">保存函数</NButton>
        </div>
      </template>
    </NModal>

    <!-- 上传资源 Modal（520px） -->
    <NModal v-model:show="resModal" preset="card" title="上传资源文件" style="width: 520px;">
      <NForm label-placement="top">
        <NFormItem label="选择本地文件">
          <input type="file" style="font-size: 13px;" @change="onPickFile" />
        </NFormItem>
        <NFormItem label="资源标识（SDK 按此名下载）">
          <NInput v-model:value="resForm.name" placeholder="如 plugin.dll" class="mono" />
        </NFormItem>
        <NFormItem label="备注" :show-feedback="false">
          <NInput v-model:value="resForm.remark" placeholder="可选" />
        </NFormItem>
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

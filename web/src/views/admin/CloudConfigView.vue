<script setup lang="ts">
import { onMounted, reactive, ref, watch } from 'vue';
import { Plus, Trash2, Play, Pencil, Upload } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtBytes, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
import UiEmpty from '@/ui/UiEmpty.vue';

const store = useAppStore();
const tab = ref<'vars' | 'functions' | 'resources' | 'announcements'>('vars');

// ---------- 远程变量 ----------
const vars = ref<any[]>([]);
const varModal = ref(false);
const varForm = reactive({ key: '', value: '', remark: '', trial_visible: false });

async function loadVars() {
  if (!store.activeAppId) return;
  vars.value = await adminApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/variables`);
}

function openVar(v?: any) {
  Object.assign(varForm, v ? { key: v.key, value: v.value, remark: v.remark, trial_visible: Boolean(v.trial_visible) } : { key: '', value: '', remark: '', trial_visible: false });
  varModal.value = true;
}

async function saveVar() {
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
  notify.success('已删除');
  await loadVars();
}

// ---------- 云函数 ----------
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
const fnTestResult = ref<string>('');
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
    fnTestResult.value = `✓ 执行成功 (${out.ms} ms)\n${JSON.stringify(out.result, null, 2)}`;
  } catch (e: any) {
    fnTestResult.value = `✕ ${e.message}`;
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

// ---------- 资源文件 ----------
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
  if (!(await confirmAction({ title: `删除资源「${r.name}」`, message: '删除后客户端将无法下载。', danger: true }))) return;
  await adminApi.del(`/resources/${r.id}`);
  notify.success('资源已删除');
  await loadResources();
}

// ---------- 客户端公告 ----------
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
</script>

<template>
  <div class="space-y-4">
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">云端配置</h1>
        <p class="text-xs text-zinc-500">管理远程变量、服务端沙箱云函数、资源文件与客户端公告</p>
      </div>
      <div class="flex items-center gap-1 rounded-lg border border-zinc-200 bg-white p-1 text-xs dark:border-zinc-800 dark:bg-zinc-900">
        <button
          v-for="t in [
            { id: 'vars', label: `远程变量 (${vars.length})` },
            { id: 'functions', label: `云函数 (${funcs.length})` },
            { id: 'resources', label: `资源文件 (${resources.length})` },
            { id: 'announcements', label: `客户端公告 (${announcements.length})` },
          ]"
          :key="t.id"
          class="rounded-md px-3 py-1.5 font-medium transition cursor-pointer"
          :class="tab === t.id ? 'bg-zinc-900 text-white dark:bg-zinc-100 dark:text-zinc-900' : 'text-zinc-500 hover:text-zinc-900 dark:hover:text-zinc-100'"
          @click="tab = t.id as any"
        >
          {{ t.label }}
        </button>
      </div>
    </div>

    <!-- 1. 远程变量 -->
    <div v-if="tab === 'vars'" class="ui-card overflow-hidden">
      <div class="flex items-center justify-between border-b border-zinc-100 px-4 py-3 dark:border-zinc-800/80">
        <span class="text-xs text-zinc-500">客户端心跳自动检测变更并热拉取，无需重启软件</span>
        <button v-if="store.canWrite" class="ui-btn ui-btn-primary !py-1.5 text-xs" @click="openVar()">
          <Plus class="h-3.5 w-3.5" /> 新增变量
        </button>
      </div>
      <UiEmpty v-if="vars.length === 0" title="暂无远程变量" />
      <table v-else class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="px-4 py-2.5 font-medium">键名</th>
            <th class="px-3 py-2.5 font-medium">值</th>
            <th class="px-3 py-2.5 font-medium">试用可见</th>
            <th class="px-3 py-2.5 font-medium">备注</th>
            <th class="px-4 py-2.5 text-right font-medium">操作</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="v in vars" :key="v.id">
            <td class="px-4 py-2.5 font-mono font-semibold">{{ v.key }}</td>
            <td class="px-3 py-2.5 max-w-md truncate font-mono text-zinc-600 dark:text-zinc-300">{{ v.value }}</td>
            <td class="px-3 py-2.5"><UiBadge :tone="v.trial_visible ? 'emerald' : 'zinc'">{{ v.trial_visible ? '可见' : '仅正式卡' }}</UiBadge></td>
            <td class="px-3 py-2.5 text-zinc-500">{{ v.remark || '—' }}</td>
            <td class="px-4 py-2.5 text-right">
              <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1" @click="openVar(v)"><Pencil class="h-3.5 w-3.5" /></button>
              <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-rose-500" @click="delVar(v.key)"><Trash2 class="h-3.5 w-3.5" /></button>
            </td>
          </tr>
        </tbody>
      </table>
    </div>

    <!-- 2. 云函数 -->
    <div v-else-if="tab === 'functions'" class="ui-card overflow-hidden">
      <div class="flex items-center justify-between border-b border-zinc-100 px-4 py-3 dark:border-zinc-800/80">
        <span class="text-xs text-zinc-500">独立 Worker + 硬化 VM 沙箱执行，仅超级管理员可读写与在线调试</span>
        <button v-if="store.isSuper" class="ui-btn ui-btn-primary !py-1.5 text-xs" @click="openFn()">
          <Plus class="h-3.5 w-3.5" /> 新建云函数
        </button>
      </div>
      <UiEmpty v-if="funcs.length === 0" title="暂无云函数" />
      <table v-else class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="px-4 py-2.5 font-medium">函数名</th>
            <th class="px-3 py-2.5 font-medium">扣点 / 日限</th>
            <th class="px-3 py-2.5 font-medium">累计调用</th>
            <th class="px-3 py-2.5 font-medium">状态</th>
            <th class="px-3 py-2.5 font-medium">说明</th>
            <th class="px-4 py-2.5 text-right font-medium">操作</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="f in funcs" :key="f.id">
            <td class="px-4 py-2.5 font-mono font-semibold">{{ f.name }}</td>
            <td class="px-3 py-2.5 font-mono">{{ f.cost }} 点 / {{ f.daily_limit || '不限' }}</td>
            <td class="px-3 py-2.5 font-mono">{{ f.call_count }}</td>
            <td class="px-3 py-2.5"><UiBadge :tone="f.enabled ? 'emerald' : 'zinc'">{{ f.enabled ? '启用' : '停用' }}</UiBadge></td>
            <td class="px-3 py-2.5 text-zinc-500">{{ f.remark || '—' }}</td>
            <td class="px-4 py-2.5 text-right">
              <button v-if="store.isSuper" class="ui-btn ui-btn-ghost !px-2 !py-1 text-xs" @click="openFn(f)">编辑 / 调试</button>
              <button v-if="store.isSuper" class="ui-btn ui-btn-ghost !px-2 !py-1 text-rose-500" @click="delFn(f)"><Trash2 class="h-3.5 w-3.5" /></button>
            </td>
          </tr>
        </tbody>
      </table>
    </div>

    <!-- 3. 资源文件 -->
    <div v-else-if="tab === 'resources'" class="ui-card overflow-hidden">
      <div class="flex items-center justify-between border-b border-zinc-100 px-4 py-3 dark:border-zinc-800/80">
        <span class="text-xs text-zinc-500">支持客户端按短时令牌流式下载或直读内存（内置 MD5 校验）</span>
        <button v-if="store.canWrite" class="ui-btn ui-btn-primary !py-1.5 text-xs" @click="resModal = true">
          <Upload class="h-3.5 w-3.5" /> 上传资源
        </button>
      </div>
      <UiEmpty v-if="resources.length === 0" title="暂无资源文件" />
      <table v-else class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="px-4 py-2.5 font-medium">资源标识</th>
            <th class="px-3 py-2.5 font-medium">文件名 / 大小</th>
            <th class="px-3 py-2.5 font-medium">MD5</th>
            <th class="px-3 py-2.5 font-medium">状态</th>
            <th class="px-4 py-2.5 text-right font-medium">操作</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="r in resources" :key="r.id">
            <td class="px-4 py-2.5 font-mono font-semibold">{{ r.name }}</td>
            <td class="px-3 py-2.5">{{ r.filename }} <span class="font-mono text-zinc-400">({{ fmtBytes(r.size) }})</span></td>
            <td class="px-3 py-2.5 font-mono text-zinc-500">{{ r.md5 }}</td>
            <td class="px-3 py-2.5"><UiBadge :tone="r.enabled ? 'emerald' : 'zinc'">{{ r.enabled ? '开放' : '停用' }}</UiBadge></td>
            <td class="px-4 py-2.5 text-right">
              <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-xs" @click="toggleResource(r)">{{ r.enabled ? '停用' : '启用' }}</button>
              <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-rose-500" @click="delResource(r)"><Trash2 class="h-3.5 w-3.5" /></button>
            </td>
          </tr>
        </tbody>
      </table>
    </div>

    <!-- 4. 客户端公告 -->
    <div v-else class="ui-card overflow-hidden">
      <div class="flex items-center justify-between border-b border-zinc-100 px-4 py-3 dark:border-zinc-800/80">
        <span class="text-xs text-zinc-500">客户端登录或调用 announcements 接口自动获取</span>
        <button v-if="store.canWrite" class="ui-btn ui-btn-primary !py-1.5 text-xs" @click="openAnn()">
          <Plus class="h-3.5 w-3.5" /> 发布公告
        </button>
      </div>
      <UiEmpty v-if="announcements.length === 0" title="暂无公告" />
      <div v-else class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
        <div v-for="a in announcements" :key="a.id" class="flex items-start justify-between gap-4 px-5 py-3.5 text-xs">
          <div>
            <div class="flex items-center gap-2">
              <span class="font-semibold text-sm">{{ a.title }}</span>
              <UiBadge :tone="a.type === 'warning' ? 'amber' : a.type === 'popup' ? 'violet' : 'blue'">{{ a.type }}</UiBadge>
              <UiBadge :tone="a.enabled ? 'emerald' : 'zinc'">{{ a.enabled ? '生效' : '关闭' }}</UiBadge>
            </div>
            <p class="mt-1 whitespace-pre-line text-zinc-600 dark:text-zinc-400">{{ a.content }}</p>
            <p class="mt-1 font-mono text-[11px] text-zinc-400">{{ fmtTime(a.created_at) }}</p>
          </div>
          <div v-if="store.canWrite" class="flex shrink-0 items-center gap-1">
            <button class="ui-btn ui-btn-ghost !px-2 !py-1" @click="openAnn(a)"><Pencil class="h-3.5 w-3.5" /></button>
            <button class="ui-btn ui-btn-ghost !px-2 !py-1 text-rose-500" @click="delAnn(a.id)"><Trash2 class="h-3.5 w-3.5" /></button>
          </div>
        </div>
      </div>
    </div>

    <!-- 变量弹窗 -->
    <UiModal :open="varModal" title="保存远程变量" size="md" @close="varModal = false">
      <div class="space-y-3">
        <div>
          <label class="mb-1 block text-xs text-zinc-500">变量键名</label>
          <input v-model="varForm.key" class="ui-input font-mono" placeholder="如 api_url" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">变量值（支持纯文本或 JSON）</label>
          <textarea v-model="varForm.value" rows="4" class="ui-input font-mono text-xs" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">备注</label>
          <input v-model="varForm.remark" class="ui-input text-xs" />
        </div>
        <label class="flex cursor-pointer items-center gap-2 text-xs">
          <input v-model="varForm.trial_visible" type="checkbox" class="h-4 w-4 accent-zinc-900 dark:accent-zinc-100" />
          允许免费试用会话读取此变量
        </label>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="varModal = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="saveVar">保存</button>
      </template>
    </UiModal>

    <!-- 云函数编辑与沙箱调试弹窗 -->
    <UiModal :open="fnModal" :title="fnForm.id ? `编辑云函数 · ${fnForm.name}` : '新建云函数'" size="xl" @close="fnModal = false">
      <div class="space-y-4">
        <div class="grid gap-3 sm:grid-cols-4">
          <div>
            <label class="mb-1 block text-xs text-zinc-500">函数名</label>
            <input v-model="fnForm.name" class="ui-input font-mono text-xs" placeholder="add_fn" />
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">每次扣点（0 免费）</label>
            <input v-model.number="fnForm.cost" type="number" min="0" class="ui-input font-mono text-xs" />
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">每卡每日上限（0 不限）</label>
            <input v-model.number="fnForm.daily_limit" type="number" min="0" class="ui-input font-mono text-xs" />
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">超时（ms）</label>
            <input v-model.number="fnForm.timeout_ms" type="number" min="50" max="5000" class="ui-input font-mono text-xs" />
          </div>
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">JavaScript 代码（必须定义同步函数 <code class="font-mono">function main(params, ctx)</code>）</label>
          <textarea v-model="fnForm.code" rows="10" class="ui-input font-mono text-xs leading-relaxed" spellcheck="false" />
        </div>
        <div class="grid gap-3 sm:grid-cols-2">
          <input v-model="fnForm.remark" class="ui-input text-xs" placeholder="函数用途备注" />
          <label class="flex items-center gap-2 text-xs">
            <input v-model="fnForm.enabled" type="checkbox" class="h-4 w-4 accent-zinc-900 dark:accent-zinc-100" /> 启用此云函数
          </label>
        </div>

        <!-- 在线沙箱调试区 -->
        <div class="rounded-xl border border-zinc-200 bg-zinc-50/70 p-3.5 dark:border-zinc-800 dark:bg-zinc-950/60">
          <div class="flex items-center justify-between gap-2">
            <span class="text-xs font-semibold">沙箱在线调试</span>
            <button class="ui-btn ui-btn-secondary !px-2.5 !py-1 text-xs" :disabled="fnTesting" @click="testFn">
              <Play class="h-3.5 w-3.5" /> {{ fnTesting ? '执行中…' : '试运行' }}
            </button>
          </div>
          <input v-model="fnTestParams" class="ui-input mt-2 font-mono text-xs" placeholder='测试参数 JSON，如 {"a": 1, "b": 2}' />
          <pre v-if="fnTestResult" class="mt-2 overflow-x-auto rounded-lg bg-zinc-950 p-3 font-mono text-xs text-zinc-100">{{ fnTestResult }}</pre>
        </div>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="fnModal = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="saveFn">保存函数</button>
      </template>
    </UiModal>

    <!-- 上传资源弹窗 -->
    <UiModal :open="resModal" title="上传资源文件" size="md" @close="resModal = false">
      <div class="space-y-3">
        <div>
          <label class="mb-1 block text-xs text-zinc-500">选择本地文件</label>
          <input type="file" class="ui-input text-xs" @change="onPickFile" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">资源标识（SDK 按此名下载）</label>
          <input v-model="resForm.name" class="ui-input font-mono text-xs" placeholder="如 plugin.dll" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">备注</label>
          <input v-model="resForm.remark" class="ui-input text-xs" />
        </div>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="resModal = false">取消</button>
        <button class="ui-btn ui-btn-primary" :disabled="resUploading" @click="uploadResource">{{ resUploading ? '上传中…' : '上传' }}</button>
      </template>
    </UiModal>

    <!-- 公告弹窗 -->
    <UiModal :open="annModal" :title="annForm.id ? '编辑公告' : '发布客户端公告'" size="md" @close="annModal = false">
      <div class="space-y-3">
        <div>
          <label class="mb-1 block text-xs text-zinc-500">标题</label>
          <input v-model="annForm.title" class="ui-input" />
        </div>
        <div class="grid gap-3 sm:grid-cols-2">
          <div>
            <label class="mb-1 block text-xs text-zinc-500">类型</label>
            <select v-model="annForm.type" class="ui-input">
              <option value="info">普通通知 (info)</option>
              <option value="warning">重要警告 (warning)</option>
              <option value="popup">弹窗强提示 (popup)</option>
            </select>
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">排序</label>
            <input v-model.number="annForm.sort" type="number" class="ui-input font-mono" />
          </div>
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">正文内容</label>
          <textarea v-model="annForm.content" rows="4" class="ui-input text-xs" />
        </div>
        <label class="flex cursor-pointer items-center gap-2 text-xs">
          <input v-model="annForm.enabled" type="checkbox" class="h-4 w-4 accent-zinc-900 dark:accent-zinc-100" /> 立即生效
        </label>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="annModal = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="saveAnn">保存</button>
      </template>
    </UiModal>
  </div>
</template>

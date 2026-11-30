<script setup lang="ts">
import { onMounted, reactive, ref, watch } from 'vue';
import { Plus, Trash2, Play, Pencil, Upload } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtBytes, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
import UiSwitch from '@/ui/UiSwitch.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';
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
  Object.assign(
    varForm,
    v
      ? { key: v.key, value: v.value, remark: v.remark, trial_visible: Boolean(v.trial_visible) }
      : { key: '', value: '', remark: '', trial_visible: false },
  );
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
  <div class="space-y-5">
    <!-- 页头 -->
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">云端配置</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">管理远程变量热更新、隔离沙箱云函数、云端资源与客户端公告</p>
      </div>
      <div class="flex items-center gap-2">
        <button v-if="tab === 'vars' && store.canWrite" type="button" class="ui-btn ui-btn-primary" @click="openVar()">
          <Plus class="h-3.5 w-3.5" /> 新增变量
        </button>
        <button v-else-if="tab === 'functions' && store.isSuper" type="button" class="ui-btn ui-btn-primary" @click="openFn()">
          <Plus class="h-3.5 w-3.5" /> 新建云函数
        </button>
        <button v-else-if="tab === 'resources' && store.canWrite" type="button" class="ui-btn ui-btn-primary" @click="resModal = true">
          <Upload class="h-3.5 w-3.5" /> 上传资源
        </button>
        <button v-else-if="tab === 'announcements' && store.canWrite" type="button" class="ui-btn ui-btn-primary" @click="openAnn()">
          <Plus class="h-3.5 w-3.5" /> 发布公告
        </button>
      </div>
    </div>

    <!-- 统一下划线标签页 -->
    <div class="ui-tabs">
      <button
        v-for="t in [
          { id: 'vars', label: '远程变量', count: vars.length },
          { id: 'functions', label: '云函数', count: funcs.length },
          { id: 'resources', label: '资源文件', count: resources.length },
          { id: 'announcements', label: '客户端公告', count: announcements.length },
        ]"
        :key="t.id"
        type="button"
        class="ui-tab"
        :class="tab === t.id ? 'ui-tab-active' : ''"
        @click="tab = t.id as any"
      >
        <span>{{ t.label }}</span>
        <span class="rounded bg-[var(--mx-rail)] px-1.5 py-0.5 font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ t.count }}</span>
      </button>
    </div>

    <!-- 1. 远程变量 -->
    <section v-if="tab === 'vars'" class="ui-card overflow-hidden">
      <div class="ui-card-header">
        <h2 class="ui-card-title">远程变量列表</h2>
        <span class="text-xs text-[var(--mx-ink-muted)]">客户端心跳自动检测版本号并热拉取</span>
      </div>
      <UiEmpty v-if="vars.length === 0" title="暂无远程变量" description="将动态接口地址、开关参数托管在云端，随时热更新" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>键名</th>
              <th>变量值</th>
              <th>试用可见</th>
              <th>备注</th>
              <th class="ui-sticky-col text-right">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="v in vars" :key="v.id">
              <td class="whitespace-nowrap font-mono text-xs font-semibold text-[var(--mx-accent)]">{{ v.key }}</td>
              <td class="max-w-md">
                <div class="flex items-center gap-1">
                  <span class="truncate font-mono text-xs text-[var(--mx-ink)]" :title="v.value">{{ v.value }}</span>
                  <UiCopyBtn :text="v.value" toast="已复制变量值" size="xs" />
                </div>
              </td>
              <td class="whitespace-nowrap">
                <UiBadge :tone="v.trial_visible ? 'emerald' : 'zinc'">{{ v.trial_visible ? '试用可见' : '仅正式卡' }}</UiBadge>
              </td>
              <td class="max-w-[200px] truncate text-xs text-[var(--mx-ink-secondary)]">{{ v.remark || '—' }}</td>
              <td class="ui-sticky-col whitespace-nowrap text-right">
                <div v-if="store.canWrite" class="inline-flex items-center gap-1">
                  <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm" @click="openVar(v)">
                    <Pencil class="h-3.5 w-3.5" /> 编辑
                  </button>
                  <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]" @click="delVar(v.key)">
                    <Trash2 class="h-3.5 w-3.5" />
                  </button>
                </div>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </section>

    <!-- 2. 云函数 -->
    <section v-else-if="tab === 'functions'" class="ui-card overflow-hidden">
      <div class="ui-card-header">
        <h2 class="ui-card-title">服务端沙箱云函数</h2>
        <span class="text-xs text-[var(--mx-ink-muted)]">独立 Worker + 硬化 VM 沙箱执行，仅超级管理员可读写与在线调试</span>
      </div>
      <UiEmpty v-if="funcs.length === 0" title="暂无云函数" description="将核心算法或按次计费逻辑托管于服务端执行" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>函数名</th>
              <th>扣点 / 单卡日限</th>
              <th>累计调用</th>
              <th>状态</th>
              <th>说明</th>
              <th class="ui-sticky-col text-right">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="f in funcs" :key="f.id">
              <td class="whitespace-nowrap font-mono text-xs font-semibold text-[var(--mx-accent)]">{{ f.name }}</td>
              <td class="whitespace-nowrap font-mono text-xs">{{ f.cost }} 点 / {{ f.daily_limit || '不限' }}</td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ f.call_count }}</td>
              <td class="whitespace-nowrap"><UiBadge :tone="f.enabled ? 'emerald' : 'zinc'">{{ f.enabled ? '启用' : '停用' }}</UiBadge></td>
              <td class="max-w-[240px] truncate text-xs text-[var(--mx-ink-secondary)]">{{ f.remark || '—' }}</td>
              <td class="ui-sticky-col whitespace-nowrap text-right">
                <div v-if="store.isSuper" class="inline-flex items-center gap-1">
                  <button type="button" class="ui-btn ui-btn-secondary ui-btn-sm" @click="openFn(f)">编辑 / 调试</button>
                  <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]" @click="delFn(f)">
                    <Trash2 class="h-3.5 w-3.5" />
                  </button>
                </div>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </section>

    <!-- 3. 资源文件 -->
    <section v-else-if="tab === 'resources'" class="ui-card overflow-hidden">
      <div class="ui-card-header">
        <h2 class="ui-card-title">云端分发资源</h2>
        <span class="text-xs text-[var(--mx-ink-muted)]">短时随机令牌下载 + 内置 MD5 校验，支持直读内存</span>
      </div>
      <UiEmpty v-if="resources.length === 0" title="暂无资源文件" description="上传配置文件、插件或规则包供授权客户端安全拉取" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>资源标识</th>
              <th>文件名 / 大小</th>
              <th>MD5 校验值</th>
              <th>状态</th>
              <th class="ui-sticky-col text-right">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="r in resources" :key="r.id">
              <td class="whitespace-nowrap font-mono text-xs font-semibold text-[var(--mx-ink)]">{{ r.name }}</td>
              <td class="whitespace-nowrap text-xs">
                <span>{{ r.filename }}</span>
                <span class="ml-1.5 font-mono text-[var(--mx-ink-muted)]">({{ fmtBytes(r.size) }})</span>
              </td>
              <td class="whitespace-nowrap">
                <div class="flex items-center gap-1">
                  <span class="font-mono text-xs text-[var(--mx-ink-secondary)]">{{ r.md5 }}</span>
                  <UiCopyBtn :text="r.md5" toast="已复制 MD5" size="xs" />
                </div>
              </td>
              <td class="whitespace-nowrap"><UiBadge :tone="r.enabled ? 'emerald' : 'zinc'">{{ r.enabled ? '开放下载' : '已停用' }}</UiBadge></td>
              <td class="ui-sticky-col whitespace-nowrap text-right">
                <div v-if="store.canWrite" class="inline-flex items-center gap-1">
                  <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm" @click="toggleResource(r)">
                    {{ r.enabled ? '停用' : '启用' }}
                  </button>
                  <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]" @click="delResource(r)">
                    <Trash2 class="h-3.5 w-3.5" />
                  </button>
                </div>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </section>

    <!-- 4. 客户端公告 -->
    <section v-else class="ui-card overflow-hidden">
      <div class="ui-card-header">
        <h2 class="ui-card-title">客户端公告列表</h2>
        <span class="text-xs text-[var(--mx-ink-muted)]">随 mixrauth_init 初始化自动下发</span>
      </div>
      <UiEmpty v-if="announcements.length === 0" title="暂无公告" />
      <div v-else class="divide-y divide-[var(--mx-border-subtle)]">
        <div v-for="a in announcements" :key="a.id" class="flex items-start justify-between gap-4 px-5 py-4">
          <div class="min-w-0 flex-1">
            <div class="flex flex-wrap items-center gap-2">
              <span class="text-[14px] font-semibold text-[var(--mx-ink)]">{{ a.title }}</span>
              <UiBadge :tone="a.type === 'warning' ? 'amber' : a.type === 'popup' ? 'cobalt' : 'blue'">{{ a.type }}</UiBadge>
              <UiBadge :tone="a.enabled ? 'emerald' : 'zinc'">{{ a.enabled ? '生效中' : '已关闭' }}</UiBadge>
            </div>
            <p class="mt-1.5 whitespace-pre-line text-xs leading-relaxed text-[var(--mx-ink-secondary)]">{{ a.content }}</p>
            <p class="mt-1.5 font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ fmtTime(a.created_at) }}</p>
          </div>
          <div v-if="store.canWrite" class="flex shrink-0 items-center gap-1">
            <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm" @click="openAnn(a)">
              <Pencil class="h-3.5 w-3.5" /> 编辑
            </button>
            <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]" @click="delAnn(a.id)">
              <Trash2 class="h-3.5 w-3.5" />
            </button>
          </div>
        </div>
      </div>
    </section>

    <!-- 变量弹窗（540px） -->
    <UiModal :open="varModal" title="保存远程变量" size="md" @close="varModal = false">
      <div class="space-y-4">
        <div>
          <label class="ui-label">变量键名</label>
          <input v-model="varForm.key" class="ui-input font-mono" placeholder="如 api_url" />
        </div>
        <div>
          <label class="ui-label">变量值（支持纯文本或 JSON）</label>
          <textarea v-model="varForm.value" rows="4" class="ui-input font-mono text-xs" />
        </div>
        <div>
          <label class="ui-label">备注</label>
          <input v-model="varForm.remark" class="ui-input" placeholder="可选" />
        </div>
        <UiSwitch v-model="varForm.trial_visible" label="允许免费试用会话读取此变量" description="核心业务参数建议保持关闭" />
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="varModal = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="saveVar">保存变量</button>
      </template>
    </UiModal>

    <!-- 云函数编辑与沙箱调试弹窗（720px） -->
    <UiModal :open="fnModal" :title="fnForm.id ? `编辑云函数 · ${fnForm.name}` : '新建云函数'" size="lg" @close="fnModal = false">
      <div class="space-y-4">
        <div class="grid gap-3 sm:grid-cols-4">
          <div>
            <label class="ui-label">函数名</label>
            <input v-model="fnForm.name" class="ui-input font-mono" placeholder="add_fn" />
          </div>
          <div>
            <label class="ui-label">每次扣点</label>
            <input v-model.number="fnForm.cost" type="number" min="0" class="ui-input font-mono" />
          </div>
          <div>
            <label class="ui-label">单卡日限（0 不限）</label>
            <input v-model.number="fnForm.daily_limit" type="number" min="0" class="ui-input font-mono" />
          </div>
          <div>
            <label class="ui-label">超时（ms）</label>
            <input v-model.number="fnForm.timeout_ms" type="number" min="50" max="5000" class="ui-input font-mono" />
          </div>
        </div>
        <div>
          <label class="ui-label">JavaScript 源码（需定义同步函数 <code class="font-mono text-[var(--mx-accent)]">function main(params, ctx)</code>）</label>
          <textarea v-model="fnForm.code" rows="10" class="ui-input font-mono text-xs leading-relaxed" spellcheck="false" />
        </div>
        <div class="flex flex-wrap items-center justify-between gap-3">
          <input v-model="fnForm.remark" class="ui-input max-w-sm" placeholder="函数用途备注" />
          <UiSwitch v-model="fnForm.enabled" label="启用此云函数" />
        </div>

        <div class="rounded-[10px] border border-[var(--mx-border)] bg-[var(--mx-surface-subtle)] p-4 space-y-2.5">
          <div class="flex items-center justify-between gap-2">
            <span class="text-xs font-semibold text-[var(--mx-ink)]">沙箱在线调试</span>
            <button type="button" class="ui-btn ui-btn-secondary ui-btn-sm" :disabled="fnTesting" @click="testFn">
              <Play class="h-3.5 w-3.5" /> {{ fnTesting ? '执行中…' : '试运行' }}
            </button>
          </div>
          <input v-model="fnTestParams" class="ui-input font-mono text-xs" placeholder='测试参数 JSON，如 {"a": 1, "b": 2}' />
          <pre v-if="fnTestResult" class="overflow-x-auto rounded-[8px] border border-white/10 bg-[#0F1115] p-3 font-mono text-xs text-[#E5E7EB]">{{ fnTestResult }}</pre>
        </div>
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="fnModal = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="saveFn">保存函数</button>
      </template>
    </UiModal>

    <!-- 上传资源弹窗（540px） -->
    <UiModal :open="resModal" title="上传资源文件" size="md" @close="resModal = false">
      <div class="space-y-4">
        <div>
          <label class="ui-label">选择本地文件</label>
          <input type="file" class="ui-input !py-1.5 text-xs" @change="onPickFile" />
        </div>
        <div>
          <label class="ui-label">资源标识（SDK 按此名下载）</label>
          <input v-model="resForm.name" class="ui-input font-mono" placeholder="如 plugin.dll" />
        </div>
        <div>
          <label class="ui-label">备注</label>
          <input v-model="resForm.remark" class="ui-input" placeholder="可选" />
        </div>
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="resModal = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" :disabled="resUploading" @click="uploadResource">{{ resUploading ? '上传中…' : '上传资源' }}</button>
      </template>
    </UiModal>

    <!-- 公告弹窗（540px） -->
    <UiModal :open="annModal" :title="annForm.id ? '编辑公告' : '发布客户端公告'" size="md" @close="annModal = false">
      <div class="space-y-4">
        <div>
          <label class="ui-label">公告标题</label>
          <input v-model="annForm.title" class="ui-input" placeholder="简明标题" />
        </div>
        <div class="grid gap-3.5 sm:grid-cols-2">
          <div>
            <label class="ui-label">展示类型</label>
            <select v-model="annForm.type" class="ui-input">
              <option value="info">普通通知 (info)</option>
              <option value="warning">重要警告 (warning)</option>
              <option value="popup">弹窗强提示 (popup)</option>
            </select>
          </div>
          <div>
            <label class="ui-label">排序值</label>
            <input v-model.number="annForm.sort" type="number" class="ui-input font-mono" />
          </div>
        </div>
        <div>
          <label class="ui-label">正文内容</label>
          <textarea v-model="annForm.content" rows="4" class="ui-input" />
        </div>
        <UiSwitch v-model="annForm.enabled" label="立即生效" />
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="annModal = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="saveAnn">保存公告</button>
      </template>
    </UiModal>
  </div>
</template>

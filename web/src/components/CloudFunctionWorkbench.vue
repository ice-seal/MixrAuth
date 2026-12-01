<script setup lang="ts">
import { computed, nextTick, reactive, ref, watch } from 'vue';
import {
  NModal,
  NButton,
  NIcon,
  NInput,
  NInputNumber,
  NSwitch,
  NTabs,
  NTab,
  NTag,
  NScrollbar,
  NCollapseTransition,
} from 'naive-ui';
import { Play, Plus, BookOpen, ShieldCheck, Code2, Sparkles, Terminal } from 'lucide-vue-next';
import { consoleApi, HttpError } from '@/service';
import { notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

export interface CloudFunctionRecord {
  id: number;
  name: string;
  code?: string;
  enabled: boolean | number;
  timeout_ms: number;
  daily_limit: number;
  cost: number;
  remark: string;
}

export interface RemoteVarSummary {
  key: string;
  value?: string;
  remark?: string;
  trial_visible?: boolean | number;
}

const props = defineProps<{
  show: boolean;
  appId: string;
  latestVersion?: string;
  editing?: CloudFunctionRecord | null;
  remoteVars: RemoteVarSummary[];
}>();

const emit = defineEmits<{
  (e: 'update:show', value: boolean): void;
  (e: 'saved'): void;
}>();

interface FnTemplate {
  key: string;
  label: string;
  params: string;
  code: string;
}

const TEMPLATES: FnTemplate[] = [
  {
    key: 'calc',
    label: '基础计算',
    params: '{\n  "a": 18,\n  "b": 24\n}',
    code: `function main(params, ctx) {
  const a = Number(params.a) || 0;
  const b = Number(params.b) || 0;
  console.log('收到参数:', { a, b }, '来自设备:', ctx.hwid);
  return {
    sum: a + b,
    cardType: ctx.cardType,
    serverTime: ctx.now,
  };
}`,
  },
  {
    key: 'hmac',
    label: 'HMAC 令牌签名',
    params: '{\n  "nonce": "req_001"\n}',
    code: `function main(params, ctx) {
  // 建议在「远程变量」中配置 api_secret（关闭试用可读）
  const secret = ctx.vars.api_secret || 'change_me_in_vars';
  const nonce = String(params.nonce || ctx.randomHex(8));
  const raw = [ctx.appId, ctx.hwid, nonce, ctx.now].join('|');
  const sig = ctx.hmacSha256(secret, raw);
  return {
    nonce,
    timestamp: ctx.now,
    signature: sig,
  };
}`,
  },
  {
    key: 'tier',
    label: '权限与点卡校验',
    params: '{\n  "feature": "pro_export"\n}',
    code: `function main(params, ctx) {
  if (ctx.isTrial) {
    return { allowed: false, reason: '免费试用暂不支持高级功能' };
  }
  const feature = String(params.feature || '');
  console.log('鉴权卡密:', ctx.cardKey, '剩余点数:', ctx.points);
  return {
    allowed: true,
    feature,
    cardType: ctx.cardType,
    pointsLeft: ctx.points,
    expireAt: ctx.expireAt,
  };
}`,
  },
  {
    key: 'inspect',
    label: '回显完整 ctx',
    params: '{\n  "ping": "hello"\n}',
    code: `function main(params, ctx) {
  console.log('远程变量数量:', Object.keys(ctx.vars).length);
  return {
    params,
    ctx: {
      appId: ctx.appId,
      cardKey: ctx.cardKey,
      cardType: ctx.cardType,
      hwid: ctx.hwid,
      isTrial: ctx.isTrial,
      expireAt: ctx.expireAt,
      points: ctx.points,
      version: ctx.version,
      ip: ctx.ip,
      now: ctx.now,
      varKeys: Object.keys(ctx.vars),
    },
  };
}`,
  },
];

const CTX_FIELDS = [
  { name: 'ctx.appId', type: 'string', desc: '当前应用唯一标识（AppID）' },
  { name: 'ctx.cardKey', type: 'string', desc: '当前卡密字符串（试用会话为空串 ""）' },
  { name: 'ctx.cardType', type: 'string', desc: '卡种名称（如 "月卡" / "免费试用"）' },
  { name: 'ctx.hwid', type: 'string', desc: '客户端上报的机器码（HWID）' },
  { name: 'ctx.isTrial', type: 'boolean', desc: '是否为免费试用会话' },
  { name: 'ctx.expireAt', type: 'number | null', desc: '到期毫秒时间戳（永久卡为 null）' },
  { name: 'ctx.points', type: 'number | null', desc: '本次扣点后剩余点数（非点卡为 null）' },
  { name: 'ctx.version', type: 'string', desc: '客户端登录时上报的版本号' },
  { name: 'ctx.ip', type: 'string', desc: '本次请求的客户端来源 IP' },
  { name: 'ctx.now', type: 'number', desc: '服务端当前毫秒时间戳（防本地改时间）' },
  { name: 'ctx.vars', type: 'Record<string, string>', desc: '当前应用已生效的远程变量键值对' },
];

const CTX_HELPERS = [
  { label: 'ctx.sha256(str)', insert: "ctx.sha256('')", desc: '返回 64 位小写 SHA-256 十六进制摘要' },
  { label: 'ctx.md5(str)', insert: "ctx.md5('')", desc: '返回 32 位小写 MD5 十六进制摘要' },
  { label: 'ctx.hmacSha256(key, str)', insert: "ctx.hmacSha256(ctx.vars.secret || '', '')", desc: 'HMAC-SHA256 签名，适合防抓包与动态令牌' },
  { label: 'ctx.base64Encode(str)', insert: "ctx.base64Encode('')", desc: 'UTF-8 字符串编码为 Base64' },
  { label: 'ctx.base64Decode(b64)', insert: "ctx.base64Decode('')", desc: 'Base64 解码为 UTF-8 字符串' },
  { label: 'ctx.randomHex(bytes)', insert: 'ctx.randomHex(16)', desc: '生成 1~64 字节密码学安全随机十六进制串' },
];

const form = reactive({
  id: 0,
  name: '',
  code: TEMPLATES[0]!.code,
  enabled: true,
  timeout_ms: 1000,
  daily_limit: 0,
  cost: 0,
  remark: '',
});

const debugTab = ref<'params' | 'mock' | 'output'>('params');
const docTab = ref<'ref' | 'rules' | 'sdk'>('ref');
const testParams = ref(TEMPLATES[0]!.params);
const mockCtx = reactive({
  isTrial: false,
  cardType: '测试月卡',
  cardKey: 'TEST-CARD-0000-0000',
  hwid: 'TEST-HWID-0001',
  version: '1.0.0',
  points: 100 as number | null,
});

const testing = ref(false);
const saving = ref(false);
const showCtxSnapshot = ref(false);
const testRun = ref<{
  ok: boolean;
  ms?: number;
  resultText?: string;
  error?: string;
  logs: string[];
  ctx?: Record<string, unknown>;
} | null>(null);

const codeAreaRef = ref<HTMLTextAreaElement | null>(null);

watch(
  () => [props.show, props.editing] as const,
  ([visible, editing]) => {
    if (!visible) return;
    testRun.value = null;
    showCtxSnapshot.value = false;
    debugTab.value = 'params';
    mockCtx.version = props.latestVersion || '1.0.0';
    if (editing) {
      Object.assign(form, {
        id: editing.id,
        name: editing.name,
        code: editing.code || '',
        enabled: Boolean(editing.enabled),
        timeout_ms: editing.timeout_ms,
        daily_limit: editing.daily_limit,
        cost: editing.cost,
        remark: editing.remark || '',
      });
      testParams.value = '{\n  "a": 1,\n  "b": 2\n}';
    } else {
      Object.assign(form, {
        id: 0,
        name: '',
        code: TEMPLATES[0]!.code,
        enabled: true,
        timeout_ms: 1000,
        daily_limit: 0,
        cost: 0,
        remark: '',
      });
      testParams.value = TEMPLATES[0]!.params;
    }
  },
  { immediate: true },
);

function varAccessExpr(key: string): string {
  return /^[a-zA-Z_$][a-zA-Z0-9_$]*$/.test(key) ? `ctx.vars.${key}` : `ctx.vars[${JSON.stringify(key)}]`;
}

function applyTemplate(tpl: FnTemplate) {
  form.code = tpl.code;
  testParams.value = tpl.params;
  notify.info(`已套用「${tpl.label}」模板及配套测试参数`);
  void nextTick(() => codeAreaRef.value?.focus());
}

function insertAtCursor(snippet: string) {
  const el = codeAreaRef.value;
  if (!el) {
    form.code += snippet;
    return;
  }
  const start = el.selectionStart ?? form.code.length;
  const end = el.selectionEnd ?? form.code.length;
  form.code = form.code.slice(0, start) + snippet + form.code.slice(end);
  void nextTick(() => {
    el.focus();
    const pos = start + snippet.length;
    el.setSelectionRange(pos, pos);
  });
}

function onEditorKeydown(e: KeyboardEvent) {
  if (e.key === 'Tab') {
    e.preventDefault();
    insertAtCursor('  ');
  } else if ((e.ctrlKey || e.metaKey) && e.key === 'Enter') {
    e.preventDefault();
    void runTest();
  }
}

async function runTest() {
  if (!props.appId) return;
  let parsedParams: unknown = {};
  if (testParams.value.trim()) {
    try {
      parsedParams = JSON.parse(testParams.value);
    } catch (e: any) {
      debugTab.value = 'output';
      testRun.value = { ok: false, error: `测试参数不是合法 JSON：${e.message}`, logs: [] };
      return;
    }
  }
  testing.value = true;
  debugTab.value = 'output';
  try {
    const out = await consoleApi.post<{
      result: unknown;
      ms: number;
      logs?: string[];
      ctx?: Record<string, unknown>;
    }>(`/apps/${encodeURIComponent(props.appId)}/functions/test`, {
      code: form.code,
      params: parsedParams,
      timeout_ms: form.timeout_ms,
      mock_ctx: {
        isTrial: mockCtx.isTrial,
        cardType: mockCtx.cardType.trim() || '测试月卡',
        cardKey: mockCtx.cardKey.trim() || 'TEST-CARD-0000-0000',
        hwid: mockCtx.hwid.trim() || 'TEST-HWID-0001',
        version: mockCtx.version.trim() || '1.0.0',
        points: mockCtx.isTrial ? null : mockCtx.points,
      },
    });
    testRun.value = {
      ok: true,
      ms: out.ms,
      resultText: JSON.stringify(out.result, null, 2),
      logs: out.logs ?? [],
      ctx: out.ctx,
    };
  } catch (e: any) {
    const errData = e instanceof HttpError ? e.data : undefined;
    testRun.value = {
      ok: false,
      error: e.message || '执行失败',
      logs: Array.isArray(errData?.logs) ? (errData.logs as string[]) : [],
      ctx: (errData?.ctx as Record<string, unknown> | undefined) ?? undefined,
    };
  } finally {
    testing.value = false;
  }
}

async function save() {
  if (!props.appId && !form.id) return notify.error('请先选择应用');
  if (!form.name.trim()) return notify.error('请填写函数名（仅支持字母、数字、_ 或 -）');
  if (!form.code.trim()) return notify.error('请输入云函数 JavaScript 源码');
  saving.value = true;
  const payload = {
    name: form.name.trim(),
    code: form.code,
    enabled: form.enabled,
    timeout_ms: Math.max(50, Math.min(5000, Math.floor(form.timeout_ms ?? 1000))),
    daily_limit: Math.max(0, Math.floor(form.daily_limit ?? 0)),
    cost: Math.max(0, Math.floor(form.cost ?? 0)),
    remark: form.remark,
  };
  try {
    if (form.id) {
      await consoleApi.put(`/functions/${form.id}`, payload);
    } else {
      await consoleApi.post(`/apps/${encodeURIComponent(props.appId)}/functions`, payload);
    }
    notify.success('云函数已保存');
    emit('update:show', false);
    emit('saved');
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

const cppCallSnippet = computed(() => {
  const fnName = form.name.trim() || 'my_func';
  let compactJson = '{}';
  try {
    compactJson = testParams.value.trim() ? JSON.stringify(JSON.parse(testParams.value)) : '{}';
  } catch {
    compactJson = '{}';
  }
  const cEscaped = compactJson.replace(/\\/g, '\\\\').replace(/"/g, '\\"');
  return [
    `/* 先完成 mixrauth_login() 或 mixrauth_trial() 登录后调用 */`,
    `char result[4096] = {0};`,
    `int rc = mixrauth_call("${fnName}", "${cEscaped}", result, sizeof(result));`,
    `if (rc == MIXRAUTH_OK) {`,
    `  printf("返回 JSON: %s\\n", result);`,
    `} else {`,
    `  printf("调用失败 (%d): %s\\n", rc, mixrauth_last_msg());`,
    `}`,
  ].join('\n');
});
</script>

<template>
  <NModal
    :show="show"
    preset="card"
    :title="form.id ? `编辑云函数 · ${form.name}` : '新建云函数'"
    :mask-closable="false"
    style="width: min(1100px, 94vw);"
    content-style="padding: 14px 18px;"
    @update:show="(v: boolean) => emit('update:show', v)"
  >
    <template #header-extra>
      <div class="flex-row" style="gap: 8px; margin-right: 12px;">
        <NSwitch v-model:value="form.enabled" size="small" />
        <span style="font-size: 12.5px; color: var(--yq-ink-2);">{{ form.enabled ? '已启用' : '已禁用' }}</span>
      </div>
    </template>

    <div class="fn-wb-grid">
      <!-- ==================== 左侧：配置 + 代码编辑 + 在线调试 ==================== -->
      <div class="fn-wb-left">
        <!-- 紧凑基础配置行 -->
        <div class="fn-meta-row">
          <div class="fn-field" style="flex: 1.5;">
            <label class="fn-label">函数名 <span class="muted">(SDK 调用标识)</span></label>
            <NInput v-model:value="form.name" size="small" placeholder="如 sign_token" class="mono" />
          </div>
          <div class="fn-field" style="flex: 0.9;">
            <label class="fn-label">每次扣点</label>
            <NInputNumber v-model:value="form.cost" size="small" :min="0" style="width: 100%;" />
          </div>
          <div class="fn-field" style="flex: 1;">
            <label class="fn-label">单卡日限 <span class="muted">(0不限)</span></label>
            <NInputNumber v-model:value="form.daily_limit" size="small" :min="0" style="width: 100%;" />
          </div>
          <div class="fn-field" style="flex: 0.9;">
            <label class="fn-label">执行限时 (ms)</label>
            <NInputNumber v-model:value="form.timeout_ms" size="small" :min="50" :max="5000" style="width: 100%;" />
          </div>
        </div>

        <!-- 源码工具条：标题 + 4 套实战模板 -->
        <div class="fn-editor-bar">
          <div class="flex-row" style="gap: 6px;">
            <span style="font-size: 12.5px; font-weight: 500; color: var(--yq-ink);">JavaScript 源码</span>
            <span class="mono muted" style="font-size: 11.5px;">function main(params, ctx)</span>
          </div>
          <div class="flex-row" style="gap: 4px; flex-wrap: wrap;">
            <span class="muted" style="font-size: 11.5px; margin-right: 2px;">模板：</span>
            <NButton
              v-for="tpl in TEMPLATES"
              :key="tpl.key"
              size="tiny"
              secondary
              @click="applyTemplate(tpl)"
            >
              {{ tpl.label }}
            </NButton>
          </div>
        </div>

        <!-- 等宽代码编辑区（支持 Tab 缩进与光标处一键插入） -->
        <textarea
          ref="codeAreaRef"
          v-model="form.code"
          class="fn-code-textarea mono"
          spellcheck="false"
          placeholder="function main(params, ctx) {&#10;  return { ok: true };&#10;}"
          @keydown="onEditorKeydown"
        />

        <!-- 备注输入 -->
        <div class="flex-row" style="gap: 8px; flex-shrink: 0;">
          <span class="muted" style="font-size: 12px; flex-shrink: 0;">用途备注</span>
          <NInput v-model:value="form.remark" size="small" placeholder="可选：说明函数用途、参数格式或扣点策略" />
        </div>

        <!-- 底部沙箱调试区（参数 / 模拟 ctx / 运行结果与 console 日志） -->
        <div class="fn-debug-panel">
          <div class="fn-debug-head">
            <NTabs v-model:value="debugTab" type="line" size="small" style="flex: 1; min-width: 0;">
              <NTab name="params">参数 params</NTab>
              <NTab name="mock">模拟 ctx</NTab>
              <NTab name="output">
                运行结果
                <span v-if="testRun?.logs.length" class="mono text-primary" style="margin-left: 4px; font-size: 11px;">
                  · {{ testRun.logs.length }}
                </span>
              </NTab>
            </NTabs>
            <div class="flex-row" style="gap: 8px; flex-shrink: 0;">
              <NTag v-if="testRun?.ok" size="small" :bordered="false" type="success" class="mono">
                {{ testRun.ms }} ms
              </NTag>
              <NTag v-else-if="testRun && !testRun.ok" size="small" :bordered="false" type="error">
                执行出错
              </NTag>
              <NButton size="small" type="primary" secondary :loading="testing" @click="runTest">
                <template #icon><NIcon :size="13"><Play /></NIcon></template>
                试运行
              </NButton>
            </div>
          </div>

          <div class="fn-debug-body">
            <!-- Tab 1: params JSON -->
            <template v-if="debugTab === 'params'">
              <NInput
                v-model:value="testParams"
                type="textarea"
                :rows="5"
                size="small"
                class="mono"
                :input-props="{ spellcheck: false }"
                placeholder='输入合法 JSON，例如 {"a": 18, "b": 24}'
                @keydown.ctrl.enter.prevent="runTest"
                @keydown.meta.enter.prevent="runTest"
              />
            </template>

            <!-- Tab 2: 模拟 ctx -->
            <template v-else-if="debugTab === 'mock'">
              <div class="fn-mock-grid">
                <div class="fn-field">
                  <label class="fn-label">会话身份</label>
                  <div class="flex-row" style="height: 28px;">
                    <NSwitch v-model:value="mockCtx.isTrial" size="small" />
                    <span style="font-size: 12px;">{{ mockCtx.isTrial ? '免费试用 (自动过滤非试用变量)' : '正式卡密会话' }}</span>
                  </div>
                </div>
                <div class="fn-field">
                  <label class="fn-label">客户端版本 (ctx.version)</label>
                  <NInput v-model:value="mockCtx.version" size="small" class="mono" />
                </div>
                <div class="fn-field">
                  <label class="fn-label">卡种名 (ctx.cardType)</label>
                  <NInput v-model:value="mockCtx.cardType" size="small" :disabled="mockCtx.isTrial" />
                </div>
                <div class="fn-field">
                  <label class="fn-label">模拟剩余点数 (ctx.points)</label>
                  <NInputNumber v-model:value="mockCtx.points" size="small" :min="0" :disabled="mockCtx.isTrial" style="width: 100%;" />
                </div>
              </div>
            </template>

            <!-- Tab 3: 运行结果 + Console 日志 + ctx 快照 -->
            <template v-else>
              <NScrollbar style="height: 100%;">
                <div v-if="!testRun" class="muted" style="font-size: 12px; padding: 36px 0; text-align: center;">
                  点击右上角「试运行」或按 <span class="mono">Ctrl + Enter</span> 查看沙箱返回值与 <span class="mono">console.log</span> 输出
                </div>
                <div v-else class="flex-col" style="gap: 8px; padding-right: 4px;">
                  <div v-if="testRun.logs.length > 0" class="fn-console-box">
                    <div class="fn-console-title">
                      <NIcon :size="12"><Terminal /></NIcon>
                      <span>Console 输出 ({{ testRun.logs.length }})</span>
                    </div>
                    <div v-for="(line, idx) in testRun.logs" :key="idx" class="fn-console-line mono">{{ line }}</div>
                  </div>

                  <pre v-if="testRun.ok" class="code-box" style="margin: 0; padding: 8px 10px; font-size: 11.5px;">{{ testRun.resultText }}</pre>
                  <div v-else class="fn-err-box mono">{{ testRun.error }}</div>

                  <div v-if="testRun.ctx">
                    <NButton text size="tiny" type="primary" @click="showCtxSnapshot = !showCtxSnapshot">
                      {{ showCtxSnapshot ? '收起本次注入的 ctx 快照' : '查看本次注入的 ctx 快照' }}
                    </NButton>
                    <NCollapseTransition :show="showCtxSnapshot">
                      <pre class="code-box" style="margin: 6px 0 0; padding: 8px 10px; font-size: 11px;">{{ JSON.stringify(testRun.ctx, null, 2) }}</pre>
                    </NCollapseTransition>
                  </div>
                </div>
              </NScrollbar>
            </template>
          </div>
        </div>
      </div>

      <!-- ==================== 右侧：交互式开发者速查手册 ==================== -->
      <div class="fn-wb-right">
        <div class="fn-doc-header">
          <NTabs v-model:value="docTab" type="line" size="small">
            <NTab name="ref">
              <span class="flex-row" style="gap: 5px;">
                <NIcon :size="13"><BookOpen /></NIcon>
                params / ctx 字典
              </span>
            </NTab>
            <NTab name="rules">
              <span class="flex-row" style="gap: 5px;">
                <NIcon :size="13"><ShieldCheck /></NIcon>
                沙箱规范
              </span>
            </NTab>
            <NTab name="sdk">
              <span class="flex-row" style="gap: 5px;">
                <NIcon :size="13"><Code2 /></NIcon>
                C++ 调用
              </span>
            </NTab>
          </NTabs>
        </div>

        <div class="fn-doc-body">
          <NScrollbar style="height: 100%;" content-style="padding: 12px 14px;">
          <!-- Tab 1: params / ctx 交互式速查字典 -->
          <div v-if="docTab === 'ref'" class="flex-col" style="gap: 14px;">
            <div class="doc-section">
              <div class="doc-sec-title">
                <span>1. params 入参对象</span>
                <span class="muted" style="font-weight: 400; font-size: 11.5px;">点击任意项插入光标处</span>
              </div>
              <button type="button" class="doc-item" @click="insertAtCursor('params.')">
                <div class="flex-between">
                  <code class="doc-code">params</code>
                  <span class="doc-type mono">Record&lt;string, any&gt;</span>
                </div>
                <div class="doc-desc">客户端调用 <code class="mono">mixrauth_call(name, json)</code> 传入的 JSON 对象（未传时为 <code class="mono">{}</code>，上限 64 KB）。</div>
              </button>
            </div>

            <div class="doc-section">
              <div class="doc-sec-title">
                <span>2. ctx 只读上下文（11 个属性）</span>
              </div>
              <div class="doc-list">
                <button
                  v-for="item in CTX_FIELDS"
                  :key="item.name"
                  type="button"
                  class="doc-item"
                  @click="insertAtCursor(item.name)"
                >
                  <div class="flex-between">
                    <code class="doc-code">{{ item.name }}</code>
                    <span class="doc-type mono">{{ item.type }}</span>
                  </div>
                  <div class="doc-desc">{{ item.desc }}</div>
                </button>
              </div>
            </div>

            <div class="doc-section">
              <div class="doc-sec-title">
                <span>3. 当前应用远程变量 (ctx.vars)</span>
                <span class="mono muted" style="font-size: 11.5px;">{{ remoteVars.length }} 个</span>
              </div>
              <div v-if="remoteVars.length > 0" class="doc-list">
                <button
                  v-for="v in remoteVars"
                  :key="v.key"
                  type="button"
                  class="doc-item"
                  @click="insertAtCursor(varAccessExpr(v.key))"
                >
                  <div class="flex-between">
                    <code class="doc-code">{{ varAccessExpr(v.key) }}</code>
                    <NTag size="tiny" :bordered="false" :type="v.trial_visible ? 'info' : 'default'">
                      {{ v.trial_visible ? '试用可读' : '正式卡专属' }}
                    </NTag>
                  </div>
                  <div v-if="v.remark" class="doc-desc">{{ v.remark }}</div>
                </button>
              </div>
              <div v-else class="doc-empty muted">
                当前应用暂未配置远程变量；在「远程变量」页签添加后，这里会实时列出并支持一键插入。
              </div>
            </div>

            <div class="doc-section">
              <div class="doc-sec-title">
                <span>4. ctx 内置加密与编码工具（6 个）</span>
              </div>
              <div class="doc-list">
                <button
                  v-for="h in CTX_HELPERS"
                  :key="h.label"
                  type="button"
                  class="doc-item"
                  @click="insertAtCursor(h.insert)"
                >
                  <div class="flex-between">
                    <code class="doc-code">{{ h.label }}</code>
                    <span class="doc-insert-hint">
                      <NIcon :size="11"><Plus /></NIcon>插入
                    </span>
                  </div>
                  <div class="doc-desc">{{ h.desc }}</div>
                </button>
              </div>
            </div>
          </div>

          <!-- Tab 2: 沙箱执行规范 -->
          <div v-else-if="docTab === 'rules'" class="flex-col" style="gap: 10px;">
            <div class="rule-card">
              <div class="rule-title">仅支持同步入口 function main(params, ctx)</div>
              <p class="rule-text">
                脚本必须定义顶层同步函数 <code class="mono">main(params, ctx)</code>，不支持 <code class="mono">async</code> 或返回 <code class="mono">Promise</code>。返回值需可被 <code class="mono">JSON.stringify</code> 序列化（返回 <code class="mono">undefined</code> 会自动转为 <code class="mono">null</code>）。
              </p>
            </div>

            <div class="rule-card">
              <div class="rule-title">资源与体量限制</div>
              <p class="rule-text">
                入参 <code class="mono">params</code> 上限 <strong class="mono">64 KB</strong>，返回值上限 <strong class="mono">256 KB</strong>，执行超时可配置 <strong class="mono">50 ~ 5000 ms</strong>，单 Worker 堆内存上限 <strong class="mono">64 MB</strong>。
              </p>
            </div>

            <div class="rule-card">
              <div class="rule-title">安全沙箱边界</div>
              <p class="rule-text">
                代码运行在独立 Worker + 硬化 VM 沙箱中：无文件系统、无 <code class="mono">fetch / http</code> 网络访问、禁用 <code class="mono">eval</code> 与动态 <code class="mono">Function</code>；<code class="mono">ctx</code> 对象已冻结不可修改。
              </p>
            </div>

            <div class="rule-card">
              <div class="rule-title">点卡计费与失败自动退回</div>
              <p class="rule-text">
                当「每次扣点 &gt; 0」时仅允许正式点卡调用（试用会话返回 <code class="mono">1029</code>）。如果函数执行抛错或超时，<strong>已扣点数与当日调用计数会自动原子退回</strong>。
              </p>
            </div>

            <div class="rule-card">
              <div class="rule-title">console 调试日志</div>
              <p class="rule-text">
                支持在「试运行」中捕获 <code class="mono">console.log / info / warn / error</code>（单次最多 30 行）；线上客户端调用时自动静默忽略，零性能开销。
              </p>
            </div>
          </div>

          <!-- Tab 3: C++ SDK 实时调用示例 -->
          <div v-else class="flex-col" style="gap: 12px;">
            <div class="flex-between">
              <span style="font-size: 12.5px; font-weight: 500;">C / C++ 客户端调用代码</span>
              <CopyBtn
                :text="cppCallSnippet"
                button-text="复制调用代码"
                label="已复制 C++ 云函数调用代码"
                size="tiny"
                secondary
              />
            </div>
            <pre class="code-box" style="margin: 0; font-size: 11.5px;">{{ cppCallSnippet }}</pre>

            <div class="rule-card">
              <div class="rule-title">客户端常见返回码</div>
              <div class="flex-col" style="gap: 6px; margin-top: 6px; font-size: 12px;">
                <div class="flex-between"><code class="mono text-success">MIXRAUTH_OK (0)</code><span class="muted">执行成功，结果写入 out_json</span></div>
                <div class="flex-between"><code class="mono text-warning">MIXRAUTH_FUNC_NOT_FOUND (1024)</code><span class="muted">函数不存在或已禁用</span></div>
                <div class="flex-between"><code class="mono text-danger">MIXRAUTH_FUNC_ERROR (1025)</code><span class="muted">执行报错/超时（已自动退点）</span></div>
                <div class="flex-between"><code class="mono text-warning">MIXRAUTH_FUNC_LIMIT (1028)</code><span class="muted">达到单卡每日调用上限</span></div>
                <div class="flex-between"><code class="mono text-warning">MIXRAUTH_POINTS_EXHAUSTED (1029)</code><span class="muted">点数不足或非正式点卡</span></div>
              </div>
            </div>
          </div>
        </NScrollbar>
        </div>
      </div>
    </div>

    <template #footer>
      <div class="flex-between">
        <div class="flex-row muted" style="font-size: 12px; gap: 6px;">
          <NIcon :size="13"><Sparkles /></NIcon>
          <span>支持 <code class="mono">Tab</code> 缩进、<code class="mono">Ctrl+Enter</code> 试运行；点击右侧任意字段可插入光标处</span>
        </div>
        <div class="flex-row">
          <NButton secondary @click="emit('update:show', false)">取消</NButton>
          <NButton type="primary" :loading="saving" @click="save">保存函数</NButton>
        </div>
      </div>
    </template>
  </NModal>
</template>

<style scoped>
.fn-wb-grid {
  height: min(72vh, 620px);
  display: grid;
  grid-template-columns: minmax(0, 1.48fr) minmax(0, 1fr);
  grid-template-rows: minmax(0, 1fr);
  gap: 16px;
  overflow: hidden;
}

.fn-wb-left {
  height: 100%;
  display: flex;
  flex-direction: column;
  gap: 10px;
  min-height: 0;
  min-width: 0;
  overflow: hidden;
}

.fn-meta-row {
  display: flex;
  gap: 10px;
  flex-shrink: 0;
}

.fn-field {
  display: flex;
  flex-direction: column;
  gap: 4px;
  min-width: 0;
}

.fn-label {
  font-size: 12px;
  color: var(--yq-ink-2);
  white-space: nowrap;
}

.fn-editor-bar {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  flex-wrap: wrap;
  flex-shrink: 0;
}

.fn-code-textarea {
  flex: 1;
  min-height: 150px;
  width: 100%;
  resize: none;
  padding: 11px 13px;
  border-radius: 6px;
  border: 1px solid var(--yq-border);
  background-color: var(--yq-code-bg);
  color: var(--yq-ink);
  font-size: 12.5px;
  line-height: 1.6;
  outline: none;
  transition: border-color 140ms ease, box-shadow 140ms ease;
}

.fn-code-textarea:focus {
  border-color: var(--yq-primary);
  box-shadow: 0 0 0 2px var(--yq-primary-wash);
}

.fn-debug-panel {
  border: 1px solid var(--yq-border);
  border-radius: 6px;
  background-color: var(--yq-surface-subtle);
  display: flex;
  flex-direction: column;
  flex-shrink: 0;
  overflow: hidden;
}

.fn-debug-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  padding: 4px 12px 0;
  border-bottom: 1px solid var(--yq-divider);
}

.fn-debug-head :deep(.n-tabs-nav) {
  border-bottom: none;
}

.fn-debug-body {
  padding: 10px 12px;
  height: 148px;
  overflow: hidden;
}

.fn-mock-grid {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 8px 12px;
}

.fn-console-box {
  padding: 7px 10px;
  border-radius: 6px;
  background-color: var(--yq-surface-soft);
  border: 1px solid var(--yq-divider);
  display: flex;
  flex-direction: column;
  gap: 3px;
}

.fn-console-title {
  display: flex;
  align-items: center;
  gap: 5px;
  font-size: 11px;
  color: var(--yq-ink-3);
  margin-bottom: 2px;
}

.fn-console-line {
  font-size: 11.5px;
  color: var(--yq-ink-2);
  white-space: pre-wrap;
  word-break: break-all;
}

.fn-err-box {
  padding: 8px 10px;
  border-radius: 6px;
  font-size: 12px;
  color: var(--yq-danger);
  background-color: rgba(208, 48, 80, 0.08);
  border: 1px solid rgba(208, 48, 80, 0.22);
  white-space: pre-wrap;
  word-break: break-word;
}

/* 右侧速查栏 */
.fn-wb-right {
  height: 100%;
  border: 1px solid var(--yq-border);
  border-radius: 6px;
  background-color: var(--yq-surface-subtle);
  display: flex;
  flex-direction: column;
  min-height: 0;
  min-width: 0;
  overflow: hidden;
}

.fn-doc-header {
  padding: 4px 12px 0;
  border-bottom: 1px solid var(--yq-divider);
  background-color: var(--yq-surface);
  flex-shrink: 0;
}

.fn-doc-body {
  flex: 1;
  min-height: 0;
  overflow: hidden;
}

.doc-section {
  display: flex;
  flex-direction: column;
  gap: 6px;
}

.doc-sec-title {
  display: flex;
  align-items: center;
  justify-content: space-between;
  font-size: 12px;
  font-weight: 600;
  color: var(--yq-ink);
}

.doc-list {
  display: flex;
  flex-direction: column;
  gap: 5px;
}

.doc-item {
  width: 100%;
  text-align: left;
  padding: 7px 10px;
  border-radius: 6px;
  border: 1px solid var(--yq-divider);
  background-color: var(--yq-surface);
  cursor: pointer;
  display: flex;
  flex-direction: column;
  gap: 3px;
  transition: border-color 120ms ease, background-color 120ms ease;
}

.doc-item:hover {
  border-color: var(--yq-primary-border);
  background-color: var(--yq-primary-wash);
}

.doc-code {
  font-family: var(--yq-font-mono);
  font-size: 12px;
  font-weight: 600;
  color: var(--yq-primary);
}

.doc-type {
  font-size: 11px;
  color: var(--yq-ink-3);
}

.doc-insert-hint {
  display: inline-flex;
  align-items: center;
  gap: 2px;
  font-size: 11px;
  color: var(--yq-primary);
  opacity: 0.8;
}

.doc-desc {
  font-size: 11.5px;
  color: var(--yq-ink-2);
  line-height: 1.45;
}

.doc-empty {
  font-size: 12px;
  padding: 10px 12px;
  border-radius: 6px;
  border: 1px dashed var(--yq-border);
  line-height: 1.5;
}

.rule-card {
  padding: 10px 12px;
  border-radius: 6px;
  border: 1px solid var(--yq-divider);
  background-color: var(--yq-surface);
}

.rule-title {
  font-size: 12.5px;
  font-weight: 600;
  color: var(--yq-ink);
  margin-bottom: 4px;
}

.rule-text {
  margin: 0;
  font-size: 12px;
  line-height: 1.55;
  color: var(--yq-ink-2);
}

@media (max-width: 960px) {
  .fn-wb-grid {
    height: auto;
    max-height: 75vh;
    grid-template-columns: 1fr;
    grid-template-rows: auto auto;
    overflow-y: auto;
  }
  .fn-wb-right {
    height: 320px;
  }
}
</style>

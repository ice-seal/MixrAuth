<script setup lang="ts">
import { Plus, Code2, RotateCcw, CheckCircle2 } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtTime } from '@/lib/format';
import {
  auditActionLabel,
  auditActionTagType,
  auditDetailEntries,
  isIntegrityWhitelisted,
  parseAuditDetail,
} from '@/lib/audit';
import { useAuthStore } from '@/store';
import { notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

export interface AuditLogItem {
  id: number;
  action: string;
  app_id?: string | null;
  card_key?: string | null;
  ip?: string | null;
  operator_type?: string | null;
  operator_name?: string | null;
  detail?: unknown;
  hash_whitelisted?: boolean;
  created_at: number;
}

const props = defineProps<{
  show: boolean;
  row: AuditLogItem | null;
}>();

const emit = defineEmits<{
  (e: 'update:show', value: boolean): void;
  (e: 'hash-added'): void;
}>();

const store = useAuthStore();
const showRawJson = ref(false);
const addingHash = ref(false);
const justWhitelisted = ref(false);
const resettingLimit = ref(false);

watch([() => props.row?.id, () => props.row?.hash_whitelisted, () => props.show], () => {
  justWhitelisted.value = false;
});

const parsedDetail = computed(() => parseAuditDetail(props.row?.detail));
const entries = computed(() => (props.row ? auditDetailEntries(props.row.detail) : []));
const isWhitelisted = computed(() => justWhitelisted.value || isIntegrityWhitelisted(props.row));

const whitelistedMeta = computed(() => {
  const by = parsedDetail.value?.whitelisted_by ? String(parsedDetail.value.whitelisted_by) : '';
  const at = parsedDetail.value?.whitelisted_at ? fmtTime(Number(parsedDetail.value.whitelisted_at)) : '';
  if (!by && !at) return '';
  if (by && at) return `操作人：${by} · ${at}`;
  return by ? `操作人：${by}` : at;
});

const rawJsonText = computed(() => {
  if (!props.row?.detail) return '';
  if (typeof props.row.detail === 'string') {
    try {
      return JSON.stringify(JSON.parse(props.row.detail), null, 2);
    } catch {
      return props.row.detail;
    }
  }
  return JSON.stringify(props.row.detail, null, 2);
});

/** 如果这是「完整性拦截」且携带了合法 64 位 SHA-256，支持一键加入当前应用白名单 */
const reportedBinaryHash = computed(() => {
  if (!props.row || props.row.action !== 'integrity_fail') return '';
  const h = String(parsedDetail.value?.binary_hash ?? '').trim().toLowerCase();
  return /^[a-f0-9]{64}$/.test(h) ? h : '';
});

const missingBinaryHash = computed(() => {
  if (!props.row || props.row.action !== 'integrity_fail') return false;
  const h = String(parsedDetail.value?.binary_hash ?? '').trim();
  return !h || h === '(empty)';
});

/** 如果是「卡种限用拦截」且携带 card_type_id 与 hwid，支持一键重置该设备的该卡种限用记录 */
const cardTypeLimitTarget = computed(() => {
  if (!props.row || props.row.action !== 'card_type_limit') return null;
  const ctId = Number(parsedDetail.value?.card_type_id);
  const hwid = String(parsedDetail.value?.hwid ?? '').trim();
  if (!Number.isInteger(ctId) || ctId <= 0 || !hwid) return null;
  return {
    cardTypeId: ctId,
    cardTypeName: String(parsedDetail.value?.card_type ?? `卡种 #${ctId}`),
    hwid,
  };
});

const operatorDisplay = computed(() => {
  if (!props.row) return '—';
  if (props.row.operator_name) return props.row.operator_name;
  if (props.row.operator_type === 'client') return '客户端';
  if (props.row.operator_type === 'system') return '系统';
  return props.row.operator_type || '客户端';
});

async function quickAddWhitelist() {
  if (!props.row?.app_id || !reportedBinaryHash.value) return;
  addingHash.value = true;
  try {
    const res = await consoleApi.post<{ resolved_events?: number }>(`/apps/${encodeURIComponent(props.row.app_id)}/hashes`, {
      sha256: reportedBinaryHash.value,
      version: '',
      note: `由风控事件 #${props.row.id} 登记`,
    });
    justWhitelisted.value = true;
    const resolved = Number(res?.resolved_events ?? 0);
    notify.success(
      resolved > 0
        ? `已将该程序 SHA-256 加入白名单，并同步更新 ${resolved} 条历史拦截事件`
        : '已将该程序 SHA-256 加入白名单',
    );
    emit('hash-added');
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    addingHash.value = false;
  }
}

async function quickResetCardTypeLimit() {
  const t = cardTypeLimitTarget.value;
  if (!t) return;
  resettingLimit.value = true;
  try {
    const res = await consoleApi.post<{ deleted: number }>(`/card-types/${t.cardTypeId}/hwid-uses/reset`, {
      hwid: t.hwid,
    });
    notify.success(
      res.deleted > 0
        ? `已重置该设备在「${t.cardTypeName}」下的限用记录（清除 ${res.deleted} 条）`
        : `该设备在「${t.cardTypeName}」下已无占用的限用记录`,
    );
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    resettingLimit.value = false;
  }
}
</script>

<template>
  <n-drawer
    :show="show"
    :width="520"
    style="max-width: 96vw;"
    @update:show="(v: boolean) => { if (!v) showRawJson = false; emit('update:show', v); }"
  >
    <n-drawer-content v-if="row" :native-scrollbar="false" closable>
      <template #header>
        <div class="flex-row" style="gap: 8px; flex-wrap: wrap;">
          <span>事件详情</span>
          <n-tag size="small" :bordered="false" :type="isWhitelisted ? 'success' : auditActionTagType(row.action)">
            {{ isWhitelisted ? '拦截·已加白' : auditActionLabel(row.action) }}
          </n-tag>
          <span class="mono muted" style="font-size: 12px; font-weight: 400;">#{{ row.id }}</span>
        </div>
      </template>

      <div class="flex-col" style="gap: 14px;">
        <!-- 完整性拦截专项诊断提示 -->
        <n-alert v-if="missingBinaryHash" type="warning" :show-icon="false">
          <div style="font-weight: 600; margin-bottom: 4px;">拦截原因：客户端未上报程序 SHA-256</div>
          <div style="font-size: 12.5px; line-height: 1.55;">
            该请求未携带 <code class="mono">binary_hash</code> 字段（通常是旧版客户端或自定义请求未计算 EXE 指纹）。使用最新版 C/C++ SDK 调用 <code class="mono">mixrauth_init(...)</code> 即会自动上报。
          </div>
        </n-alert>

        <n-alert v-else-if="reportedBinaryHash && isWhitelisted" type="success" :show-icon="false">
          <div class="flex-between" style="gap: 8px; margin-bottom: 6px;">
            <strong class="flex-row" style="font-size: 13px; gap: 6px;">
              <n-icon :size="15"><CheckCircle2 /></n-icon>
              <span>该程序 SHA-256 已加入白名单</span>
            </strong>
            <n-tag size="tiny" :bordered="false" type="success">后续放行</n-tag>
          </div>
          <div class="mono" style="font-size: 11.5px; word-break: break-all;">{{ reportedBinaryHash }}</div>
          <div v-if="whitelistedMeta" class="muted" style="font-size: 11.5px; margin-top: 4px;">{{ whitelistedMeta }}</div>
        </n-alert>

        <n-alert v-else-if="reportedBinaryHash" type="error" :show-icon="false">
          <div class="flex-between" style="gap: 8px; margin-bottom: 6px;">
            <strong style="font-size: 13px;">上报的程序 SHA-256 未在白名单中</strong>
            <n-button
              v-if="store.hasPerm('apps:write') && row.app_id"
              size="tiny"
              type="primary"
              :loading="addingHash"
              @click="quickAddWhitelist"
            >
              <template #icon><n-icon :size="12"><Plus /></n-icon></template>
              一键加入白名单
            </n-button>
          </div>
          <div class="mono" style="font-size: 11.5px; word-break: break-all;">{{ reportedBinaryHash }}</div>
        </n-alert>

        <!-- 卡种限用拦截快捷重置 -->
        <n-alert v-else-if="cardTypeLimitTarget" type="warning" :show-icon="false">
          <div class="flex-between" style="gap: 8px; margin-bottom: 4px;">
            <strong style="font-size: 13px;">该设备触发了「{{ cardTypeLimitTarget.cardTypeName }}」单机限用</strong>
            <n-popconfirm v-if="store.hasPerm('card_types:write')" @positive-click="quickResetCardTypeLimit">
              <template #trigger>
                <n-button size="tiny" type="warning" :loading="resettingLimit">
                  <template #icon><n-icon :size="12"><RotateCcw /></n-icon></template>
                  重置该机限用
                </n-button>
              </template>
              确认清空设备「{{ cardTypeLimitTarget.hwid }}」在「{{ cardTypeLimitTarget.cardTypeName }}」下的使用计数？重置后该机可立即重新使用该卡种。
            </n-popconfirm>
          </div>
          <div class="mono" style="font-size: 11.5px; word-break: break-all;">设备码：{{ cardTypeLimitTarget.hwid }}</div>
        </n-alert>

        <!-- 基本信息 -->
        <n-descriptions bordered label-placement="left" :column="1" size="small" label-style="width: 112px;">
          <n-descriptions-item label="事件类型">
            <div class="flex-row" style="gap: 8px;">
              <n-tag size="small" :bordered="false" :type="isWhitelisted ? 'success' : auditActionTagType(row.action)">
                {{ isWhitelisted ? '拦截·已加白' : auditActionLabel(row.action) }}
              </n-tag>
              <span class="mono muted" style="font-size: 12px;">{{ row.action }}</span>
            </div>
          </n-descriptions-item>
          <n-descriptions-item label="发生时间">
            <span class="mono">{{ fmtTime(row.created_at) }}</span>
          </n-descriptions-item>
          <n-descriptions-item label="操作人 / 来源">
            <span>{{ operatorDisplay }}</span>
          </n-descriptions-item>
          <n-descriptions-item label="所属应用">
            <span class="mono">{{ row.app_id || '全局' }}</span>
          </n-descriptions-item>
          <n-descriptions-item label="关联卡密">
            <div v-if="row.card_key" class="flex-between" style="gap: 8px;">
              <span class="mono" style="word-break: break-all;">{{ row.card_key }}</span>
              <CopyBtn :text="row.card_key" label="已复制卡密" />
            </div>
            <span v-else class="muted">—</span>
          </n-descriptions-item>
          <n-descriptions-item label="来源 IP">
            <div v-if="row.ip" class="flex-between" style="gap: 8px;">
              <span class="mono">{{ row.ip }}</span>
              <CopyBtn :text="row.ip" label="已复制来源 IP" />
            </div>
            <span v-else class="muted">—</span>
          </n-descriptions-item>
        </n-descriptions>

        <!-- 结构化明细 -->
        <div v-if="entries.length > 0">
          <div style="font-size: 13px; font-weight: 600; color: var(--yq-ink); margin-bottom: 8px;">
            事件具体信息
          </div>
          <n-descriptions bordered label-placement="left" :column="1" size="small" label-style="width: 140px;">
            <n-descriptions-item v-for="item in entries" :key="item.key" :label="item.label">
              <div class="flex-between" style="gap: 8px; align-items: flex-start;">
                <span
                  :class="[
                    item.mono ? 'mono' : '',
                    item.tone === 'danger'
                      ? 'text-danger'
                      : item.tone === 'warning'
                        ? 'text-warning'
                        : item.tone === 'success'
                          ? 'text-success'
                          : '',
                  ]"
                  style="font-size: 12.5px; word-break: break-all; white-space: pre-wrap;"
                >
                  {{ item.value }}
                </span>
                <CopyBtn
                  v-if="item.copyable && item.rawValue"
                  :text="item.rawValue"
                  :label="`已复制${item.label}`"
                />
              </div>
            </n-descriptions-item>
          </n-descriptions>
        </div>

        <!-- 原始 JSON 折叠区 -->
        <div v-if="rawJsonText" class="soft-panel">
          <div class="flex-between">
            <n-button text size="small" type="primary" @click="showRawJson = !showRawJson">
              <template #icon><n-icon :size="13"><Code2 /></n-icon></template>
              {{ showRawJson ? '收起原始详情 JSON' : '查看原始详情 JSON' }}
            </n-button>
            <CopyBtn :text="rawJsonText" button-text="复制 JSON" label="已复制原始 JSON" size="tiny" secondary />
          </div>
          <n-collapse-transition :show="showRawJson">
            <pre class="code-box code-box-wrap" style="margin: 8px 0 0; font-size: 11.5px; max-height: 220px; overflow: auto;">{{ rawJsonText }}</pre>
          </n-collapse-transition>
        </div>
      </div>
    </n-drawer-content>
  </n-drawer>
</template>

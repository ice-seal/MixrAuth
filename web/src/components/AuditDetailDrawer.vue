<script setup lang="ts">
import { Plus, Code2, RotateCcw, CheckCircle2, Ban, ShieldOff, Check, EyeOff } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtTime } from '@/lib/format';
import {
  auditActionLabel,
  auditActionTagType,
  auditDetailEntries,
  isRiskAction,
  isRiskDisposed,
  parseAuditDetail,
  resolutionMeta,
} from '@/lib/audit';
import { useAppStore, useAuthStore } from '@/store';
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
  resolution?: string | null;
  resolution_action?: string | null;
  resolution_by?: string | null;
  resolution_at?: number | null;
  created_at: number;
}

const props = defineProps<{
  show: boolean;
  row: AuditLogItem | null;
}>();

const emit = defineEmits<{
  (e: 'update:show', value: boolean): void;
  (e: 'updated'): void;
}>();

const appStore = useAppStore();
const store = useAuthStore();
const showRawJson = ref(false);
const actionBusy = ref<string>('');
const localOverride = ref<Partial<AuditLogItem> | null>(null);

watch(
  [() => props.row?.id, () => props.row?.resolution, () => props.row?.resolution_action, () => props.show],
  () => {
    localOverride.value = null;
  },
);

const effectiveRow = computed<AuditLogItem | null>(() => {
  if (!props.row) return null;
  return localOverride.value ? { ...props.row, ...localOverride.value } : props.row;
});

const parsedDetail = computed(() => parseAuditDetail(effectiveRow.value?.detail));
const entries = computed(() => (effectiveRow.value ? auditDetailEntries(effectiveRow.value.detail) : []));
const isRisk = computed(() => isRiskAction(effectiveRow.value?.action));
const resInfo = computed(() => resolutionMeta(effectiveRow.value));
const disposed = computed(() => isRiskDisposed(effectiveRow.value));

const rawJsonText = computed(() => {
  const row = effectiveRow.value;
  if (!row?.detail) return '';
  if (typeof row.detail === 'string') {
    try {
      return JSON.stringify(JSON.parse(row.detail), null, 2);
    } catch {
      return row.detail;
    }
  }
  return JSON.stringify(row.detail, null, 2);
});

const reportedBinaryHash = computed(() => {
  if (!effectiveRow.value || effectiveRow.value.action !== 'integrity_fail') return '';
  const h = String(parsedDetail.value?.binary_hash ?? '').trim().toLowerCase();
  return /^[a-f0-9]{64}$/.test(h) ? h : '';
});

const missingBinaryHash = computed(() => {
  if (!effectiveRow.value || effectiveRow.value.action !== 'integrity_fail') return false;
  const h = String(parsedDetail.value?.binary_hash ?? '').trim();
  return !h || h === '(empty)';
});

const eventHwid = computed(() => String(parsedDetail.value?.hwid ?? '').trim());

const cardTypeLimitTarget = computed(() => {
  if (!effectiveRow.value || effectiveRow.value.action !== 'card_type_limit') return null;
  const ctId = Number(parsedDetail.value?.card_type_id);
  const hwid = eventHwid.value;
  if (!Number.isInteger(ctId) || ctId <= 0 || !hwid) return null;
  return {
    cardTypeId: ctId,
    cardTypeName: String(parsedDetail.value?.card_type ?? `卡种 #${ctId}`),
    hwid,
  };
});

const canWriteSecurity = computed(() => store.hasPerm('security:write'));
const canBanCard = computed(() => store.hasPerm('cards:ban') && canWriteSecurity.value);
const canReopen = computed(
  () =>
    canWriteSecurity.value &&
    disposed.value &&
    effectiveRow.value?.resolution_action !== 'whitelist_hash',
);

const operatorDisplay = computed(() => {
  const row = effectiveRow.value;
  if (!row) return '—';
  if (row.operator_name) return row.operator_name;
  if (row.operator_type === 'client') return '客户端';
  if (row.operator_type === 'system') return '系统';
  return row.operator_type || '客户端';
});

const dispositionMetaLine = computed(() => {
  const row = effectiveRow.value;
  if (!row || !row.resolution) return '';
  const parts: string[] = [];
  if (row.resolution_by) parts.push(`处置人：${row.resolution_by === 'system' ? '系统自动' : row.resolution_by}`);
  if (row.resolution_at) parts.push(fmtTime(row.resolution_at));
  return parts.join(' · ');
});

async function quickAddWhitelist() {
  const row = effectiveRow.value;
  if (!row?.app_id || !reportedBinaryHash.value) return;
  actionBusy.value = 'whitelist';
  try {
    const res = await consoleApi.post<{ resolved_events?: number }>(
      `/apps/${encodeURIComponent(row.app_id)}/hashes`,
      {
        sha256: reportedBinaryHash.value,
        version: '',
        note: `由风控事件 #${row.id} 登记`,
      },
    );
    localOverride.value = {
      resolution: 'resolved',
      resolution_action: 'whitelist_hash',
      resolution_by: store.userInfo?.username || 'admin',
      resolution_at: Date.now(),
    };
    const resolved = Number(res?.resolved_events ?? 0);
    notify.success(
      resolved > 0
        ? `已加入白名单，并同步处置 ${resolved} 条同指纹历史拦截事件`
        : '已将该程序 SHA-256 加入白名单',
    );
    emit('updated');
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    actionBusy.value = '';
  }
}

async function quickResetCardTypeLimit() {
  const t = cardTypeLimitTarget.value;
  if (!t) return;
  actionBusy.value = 'reset_limit';
  try {
    const res = await consoleApi.post<{ deleted: number; resolved_events?: number }>(
      `/card-types/${t.cardTypeId}/hwid-uses/reset`,
      { hwid: t.hwid },
    );
    localOverride.value = {
      resolution: 'resolved',
      resolution_action: 'reset_limit',
      resolution_by: store.userInfo?.username || 'admin',
      resolution_at: Date.now(),
    };
    notify.success(
      res.deleted > 0
        ? `已重置该设备在「${t.cardTypeName}」下的限用记录（清除 ${res.deleted} 条）`
        : `该设备在「${t.cardTypeName}」下已无占用的限用记录，事件已标记为已处置`,
    );
    emit('updated');
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    actionBusy.value = '';
  }
}

async function runResolveAction(
  action: 'resolve' | 'ignore' | 'reopen' | 'ban_card' | 'blacklist_hwid' | 'blacklist_ip',
) {
  const row = effectiveRow.value;
  if (!row) return;
  actionBusy.value = action;
  try {
    const res = await consoleApi.post<{ event: AuditLogItem; resolved_events: number }>(
      `/risk-events/${row.id}/resolve`,
      { action },
    );
    if (res?.event) {
      localOverride.value = {
        resolution: res.event.resolution,
        resolution_action: res.event.resolution_action,
        resolution_by: res.event.resolution_by,
        resolution_at: res.event.resolution_at,
      };
    }
    const n = Number(res?.resolved_events ?? 0);
    const msgMap: Record<typeof action, string> = {
      resolve: '事件已标记为已处理',
      ignore: '事件已标记为已忽略',
      reopen: '事件已重新打开为待处理',
      ban_card: n > 1 ? `已封禁卡密并同步处置 ${n} 条关联事件` : '已封禁关联卡密并处置该事件',
      blacklist_hwid: n > 1 ? `已拉黑设备并同步处置 ${n} 条关联事件` : '已拉黑该设备并处置该事件',
      blacklist_ip: n > 1 ? `已拉黑来源 IP 并同步处置 ${n} 条关联事件` : '已拉黑来源 IP 并处置该事件',
    };
    notify.success(msgMap[action]);
    emit('updated');
  } catch (e: any) {
    notify.error(e.message || '处置失败');
  } finally {
    actionBusy.value = '';
  }
}
</script>

<template>
  <n-drawer
    :show="show"
    :placement="appStore.isMobile ? 'bottom' : 'right'"
    :width="appStore.isMobile ? undefined : 520"
    :height="appStore.isMobile ? '84vh' : undefined"
    style="max-width: 100vw;"
    @update:show="(v: boolean) => { if (!v) showRawJson = false; emit('update:show', v); }"
  >
    <n-drawer-content v-if="effectiveRow" :native-scrollbar="false" closable>
      <template #header>
        <div class="flex-row" style="gap: 8px; flex-wrap: wrap;">
          <span>事件详情</span>
          <n-tag
            size="small"
            :bordered="false"
            :type="disposed ? 'default' : auditActionTagType(effectiveRow.action)"
          >
            {{ auditActionLabel(effectiveRow.action) }}
          </n-tag>
          <span class="mono muted" style="font-size: 12px; font-weight: 400;">#{{ effectiveRow.id }}</span>
        </div>
      </template>

      <div class="flex-col" style="gap: 14px;">
        <!-- 统一风控处置面板（覆盖全部 6 类风控拦截与上报事件） -->
        <template v-if="isRisk">
          <!-- A. 已处置 / 已忽略状态 -->
          <n-alert
            v-if="disposed"
            :type="resInfo.kind === 'resolved' ? 'success' : 'default'"
            :show-icon="false"
          >
            <div class="flex-between" style="gap: 8px; margin-bottom: 4px;">
              <strong class="flex-row" style="font-size: 13px; gap: 6px;">
                <n-icon :size="15">
                  <CheckCircle2 v-if="resInfo.kind === 'resolved'" />
                  <EyeOff v-else />
                </n-icon>
                <span>{{ resInfo.kind === 'resolved' ? `已处置 · ${resInfo.label}` : '已忽略' }}</span>
              </strong>
              <n-button
                v-if="canReopen"
                text
                size="tiny"
                type="primary"
                :loading="actionBusy === 'reopen'"
                @click="runResolveAction('reopen')"
              >
                重新打开
              </n-button>
            </div>
            <div style="font-size: 12.5px; line-height: 1.5;">{{ resInfo.fullLabel }}</div>
            <div v-if="reportedBinaryHash" class="mono muted" style="font-size: 11.5px; word-break: break-all; margin-top: 4px;">
              {{ reportedBinaryHash }}
            </div>
            <div v-if="dispositionMetaLine" class="muted" style="font-size: 11.5px; margin-top: 4px;">
              {{ dispositionMetaLine }}
            </div>
          </n-alert>

          <!-- B. 待处理状态：按事件类型提供精准的一键处置方案 -->
          <n-alert
            v-else
            :type="effectiveRow.action === 'integrity_fail' && reportedBinaryHash || effectiveRow.action === 'client_report' ? 'error' : 'warning'"
            :show-icon="false"
          >
            <!-- B1. 完整性拦截：未上报指纹 -->
            <template v-if="missingBinaryHash">
              <div style="font-weight: 600; font-size: 13px; margin-bottom: 4px;">待处理：客户端未上报程序 SHA-256</div>
              <div style="font-size: 12.5px; line-height: 1.55; margin-bottom: 10px;">
                该请求未携带 <code class="mono">binary_hash</code>（多为旧版客户端或自定义调用）。使用最新版 C/C++ SDK 调用 <code class="mono">mixrauth_init(...)</code> 即会自动上报。
              </div>
            </template>

            <!-- B2. 完整性拦截：指纹未在白名单 -->
            <template v-else-if="reportedBinaryHash">
              <div style="font-weight: 600; font-size: 13px; margin-bottom: 4px;">待处理：上报的程序 SHA-256 未在白名单中</div>
              <div class="mono" style="font-size: 11.5px; word-break: break-all; margin-bottom: 10px;">{{ reportedBinaryHash }}</div>
            </template>

            <!-- B3. 卡种单机周期限用 -->
            <template v-else-if="cardTypeLimitTarget">
              <div style="font-weight: 600; font-size: 13px; margin-bottom: 4px;">
                待处理：该设备触发了「{{ cardTypeLimitTarget.cardTypeName }}」单机限用
              </div>
              <div class="mono" style="font-size: 11.5px; word-break: break-all; margin-bottom: 10px;">
                设备码：{{ cardTypeLimitTarget.hwid }}
              </div>
            </template>

            <!-- B4. 客户端告警 / 异常上报 / 黑名单命中 / 云函数限流 -->
            <template v-else>
              <div style="font-weight: 600; font-size: 13px; margin-bottom: 4px;">
                待处理：{{ auditActionLabel(effectiveRow.action) }}
              </div>
              <div style="font-size: 12.5px; line-height: 1.5; margin-bottom: 10px;">
                <template v-if="parsedDetail?.reason">
                  命中原因：<code class="mono">{{ parsedDetail.reason }}</code>
                  <span v-if="parsedDetail.detail">（{{ parsedDetail.detail }}）</span>
                </template>
                <template v-else>
                  请核实触发来源并选择处置措施，或标记为已处理 / 忽略。
                </template>
              </div>
            </template>

            <!-- 统一处置动作栏 -->
            <div class="flex-row" style="gap: 8px; flex-wrap: wrap;">
              <n-button
                v-if="reportedBinaryHash && store.hasPerm('apps:write') && effectiveRow.app_id"
                size="tiny"
                type="primary"
                :loading="actionBusy === 'whitelist'"
                :disabled="Boolean(actionBusy && actionBusy !== 'whitelist')"
                @click="quickAddWhitelist"
              >
                <template #icon><n-icon :size="12"><Plus /></n-icon></template>
                加入白名单
              </n-button>

              <n-popconfirm
                v-if="cardTypeLimitTarget && store.hasPerm('card_types:write')"
                @positive-click="quickResetCardTypeLimit"
              >
                <template #trigger>
                  <n-button
                    size="tiny"
                    type="warning"
                    :loading="actionBusy === 'reset_limit'"
                    :disabled="Boolean(actionBusy && actionBusy !== 'reset_limit')"
                  >
                    <template #icon><n-icon :size="12"><RotateCcw /></n-icon></template>
                    重置该机限用
                  </n-button>
                </template>
                确认清空设备「{{ cardTypeLimitTarget.hwid }}」在「{{ cardTypeLimitTarget.cardTypeName }}」下的使用计数？
              </n-popconfirm>

              <n-popconfirm
                v-if="(effectiveRow.action === 'client_report' || effectiveRow.action === 'client_warn') && effectiveRow.card_key && canBanCard"
                @positive-click="runResolveAction('ban_card')"
              >
                <template #trigger>
                  <n-button
                    size="tiny"
                    type="error"
                    :loading="actionBusy === 'ban_card'"
                    :disabled="Boolean(actionBusy && actionBusy !== 'ban_card')"
                  >
                    <template #icon><n-icon :size="12"><Ban /></n-icon></template>
                    封禁卡密
                  </n-button>
                </template>
                确认永久封禁卡密「{{ effectiveRow.card_key }}」并强制踢下线？关联待处理风控事件将自动归档。
              </n-popconfirm>

              <n-popconfirm
                v-if="(effectiveRow.action === 'client_report' || effectiveRow.action === 'client_warn') && eventHwid && canWriteSecurity"
                @positive-click="runResolveAction('blacklist_hwid')"
              >
                <template #trigger>
                  <n-button
                    size="tiny"
                    type="warning"
                    secondary
                    :loading="actionBusy === 'blacklist_hwid'"
                    :disabled="Boolean(actionBusy && actionBusy !== 'blacklist_hwid')"
                  >
                    <template #icon><n-icon :size="12"><ShieldOff /></n-icon></template>
                    拉黑设备
                  </n-button>
                </template>
                确认将设备「{{ eventHwid }}」加入黑名单并立即踢下线？
              </n-popconfirm>

              <n-popconfirm
                v-if="(effectiveRow.action === 'client_report' || effectiveRow.action === 'client_warn') && effectiveRow.ip && canWriteSecurity"
                @positive-click="runResolveAction('blacklist_ip')"
              >
                <template #trigger>
                  <n-button
                    size="tiny"
                    type="warning"
                    secondary
                    :loading="actionBusy === 'blacklist_ip'"
                    :disabled="Boolean(actionBusy && actionBusy !== 'blacklist_ip')"
                  >
                    <template #icon><n-icon :size="12"><Ban /></n-icon></template>
                    拉黑 IP
                  </n-button>
                </template>
                确认将来源 IP「{{ effectiveRow.ip }}」加入黑名单并立即踢下线？
              </n-popconfirm>

              <n-button
                v-if="canWriteSecurity"
                size="tiny"
                secondary
                :loading="actionBusy === 'resolve'"
                :disabled="Boolean(actionBusy && actionBusy !== 'resolve')"
                @click="runResolveAction('resolve')"
              >
                <template #icon><n-icon :size="12"><Check /></n-icon></template>
                标记已处理
              </n-button>

              <n-button
                v-if="canWriteSecurity"
                size="tiny"
                quaternary
                :loading="actionBusy === 'ignore'"
                :disabled="Boolean(actionBusy && actionBusy !== 'ignore')"
                @click="runResolveAction('ignore')"
              >
                忽略
              </n-button>
            </div>
          </n-alert>
        </template>

        <!-- 基本信息 -->
        <n-descriptions bordered label-placement="left" :column="1" size="small" label-style="width: 112px;">
          <n-descriptions-item label="事件类型">
            <div class="flex-row" style="gap: 8px;">
              <n-tag
                size="small"
                :bordered="false"
                :type="disposed ? 'default' : auditActionTagType(effectiveRow.action)"
              >
                {{ auditActionLabel(effectiveRow.action) }}
              </n-tag>
              <span class="mono muted" style="font-size: 12px;">{{ effectiveRow.action }}</span>
            </div>
          </n-descriptions-item>
          <n-descriptions-item v-if="isRisk" label="处置状态">
            <div class="flex-row" style="gap: 6px; flex-wrap: wrap;">
              <span
                style="width: 7px; height: 7px; border-radius: 50%; flex-shrink: 0;"
                :style="{ backgroundColor: resInfo.dotColor }"
              />
              <span :class="resInfo.textClass" style="font-weight: 500;">{{ resInfo.label }}</span>
              <span v-if="dispositionMetaLine" class="muted" style="font-size: 12px;">({{ dispositionMetaLine }})</span>
            </div>
          </n-descriptions-item>
          <n-descriptions-item label="发生时间">
            <span class="mono">{{ fmtTime(effectiveRow.created_at) }}</span>
          </n-descriptions-item>
          <n-descriptions-item label="操作人 / 来源">
            <span>{{ operatorDisplay }}</span>
          </n-descriptions-item>
          <n-descriptions-item label="所属应用">
            <span class="mono">{{ effectiveRow.app_id || '全局' }}</span>
          </n-descriptions-item>
          <n-descriptions-item label="关联卡密">
            <div v-if="effectiveRow.card_key" class="flex-between" style="gap: 8px;">
              <span class="mono" style="word-break: break-all;">{{ effectiveRow.card_key }}</span>
              <CopyBtn :text="effectiveRow.card_key" label="已复制卡密" />
            </div>
            <span v-else class="muted">—</span>
          </n-descriptions-item>
          <n-descriptions-item label="来源 IP">
            <div v-if="effectiveRow.ip" class="flex-between" style="gap: 8px;">
              <span class="mono">{{ effectiveRow.ip }}</span>
              <CopyBtn :text="effectiveRow.ip" label="已复制来源 IP" />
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

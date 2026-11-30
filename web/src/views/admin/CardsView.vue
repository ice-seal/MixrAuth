<script setup lang="ts">
import { computed, onMounted, reactive, ref, watch } from 'vue';
import {
  Plus,
  Upload,
  Download,
  Search,
  Eye,
  Trash2,
  Unlink,
  Lock,
  Ban,
  ShieldCheck,
  Snowflake,
  Sun,
  Clock,
  Coins,
  X,
} from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { CARD_STATUS_META, fmtDuration, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
import UiDrawer from '@/ui/UiDrawer.vue';
import UiSwitch from '@/ui/UiSwitch.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';
import UiEmpty from '@/ui/UiEmpty.vue';
import UiPagination from '@/ui/UiPagination.vue';

const store = useAppStore();

const items = ref<any[]>([]);
const loading = ref(false);
const total = ref(0);
const page = ref(1);
const pageSize = 20;
const filterStatus = ref('');
const search = ref('');
const selected = ref<number[]>([]);
const cardTypes = ref<any[]>([]);

async function loadCardTypes() {
  if (!store.activeAppId) return;
  cardTypes.value = await adminApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/card-types`);
}

async function load() {
  loading.value = true;
  try {
    const qs = new URLSearchParams({
      page: String(page.value),
      pageSize: String(pageSize),
    });
    if (store.activeAppId) qs.set('app_id', store.activeAppId);
    if (filterStatus.value) qs.set('status', filterStatus.value);
    if (search.value.trim()) qs.set('q', search.value.trim());
    const res = await adminApi.get<{ total: number; items: any[] }>(`/cards?${qs}`);
    total.value = res.total;
    items.value = res.items;
    selected.value = [];
  } finally {
    loading.value = false;
  }
}

watch(() => store.activeAppId, () => {
  page.value = 1;
  loadCardTypes();
  load();
});
onMounted(() => {
  loadCardTypes();
  load();
});

const allSelected = computed(() => items.value.length > 0 && selected.value.length === items.value.length);
function toggleSelectAll() {
  selected.value = allSelected.value ? [] : items.value.map((c) => c.id);
}
function toggleRow(id: number) {
  const idx = selected.value.indexOf(id);
  if (idx >= 0) selected.value.splice(idx, 1);
  else selected.value.push(id);
}

// 批量生成卡密
const genOpen = ref(false);
const genForm = reactive({ card_type_id: 0, count: 10, prefix: '', note: '' });
const generatedKeys = ref<string[]>([]);

function openGenerate() {
  generatedKeys.value = [];
  genForm.card_type_id = cardTypes.value[0]?.id ?? 0;
  genForm.count = 10;
  genForm.prefix = '';
  genForm.note = '';
  genOpen.value = true;
}

async function doGenerate() {
  if (!store.activeAppId) return notify.error('请先选择应用');
  try {
    const res = await adminApi.post<{ batch_id: string; cards: string[] }>('/cards/generate', {
      app_id: store.activeAppId,
      card_type_id: genForm.card_type_id || undefined,
      count: genForm.count,
      prefix: genForm.prefix.trim() || undefined,
      note: genForm.note.trim(),
    });
    generatedKeys.value = res.cards;
    notify.success(`成功生成 ${res.cards.length} 张卡密`);
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 导入卡密
const impOpen = ref(false);
const impForm = reactive({ card_type_id: 0, text: '', note: '' });

function openImport() {
  impForm.card_type_id = cardTypes.value[0]?.id ?? 0;
  impForm.text = '';
  impForm.note = '';
  impOpen.value = true;
}

async function doImport() {
  const keys = impForm.text.split(/\r?\n/).map((s) => s.trim()).filter(Boolean);
  if (keys.length === 0) return notify.error('请输入至少一行卡密');
  try {
    const res = await adminApi.post<{ imported: number; skipped: number }>('/cards/import', {
      app_id: store.activeAppId,
      card_type_id: impForm.card_type_id || undefined,
      note: impForm.note.trim(),
      keys,
    });
    notify.success(`成功导入 ${res.imported} 张（跳过重复/无效 ${res.skipped} 张）`);
    impOpen.value = false;
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 通用单卡 / 批量操作
async function execCardAction(ids: number[], action: string, extra: Record<string, unknown> = {}, refreshDetailId?: number) {
  if (ids.length === 0) return;
  if (action === 'delete') {
    const ok = await confirmAction({
      title: ids.length > 1 ? `删除 ${ids.length} 张卡密` : '删除此卡密',
      message: '删除后不可恢复，在线设备也将被踢下线。',
      confirmText: '确认删除',
      danger: true,
    });
    if (!ok) return;
  }
  try {
    const res = await adminApi.post<{ affected: number }>('/cards/batch', {
      ids,
      action,
      ...extra,
    });
    const labelMap: Record<string, string> = {
      ban: '已封禁',
      unban: '已解封',
      freeze: '已冻结',
      unfreeze: '已解冻',
      unbind_all: '已解绑设备',
      add_time: '补时/扣时完成',
      add_points: '增减点数完成',
      delete: '已删除',
    };
    const label = labelMap[action] || '操作完成';
    notify.success(ids.length > 1 ? `${label}，影响 ${res.affected} 张卡密` : label);
    if (action === 'delete' && refreshDetailId && detail.value?.id === refreshDetailId) {
      detail.value = null;
    } else if (refreshDetailId && detail.value?.id === refreshDetailId) {
      await openDetail(refreshDetailId);
    }
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function runBatch(action: string, extra: Record<string, unknown> = {}) {
  await execCardAction(selected.value, action, extra);
}

// 封禁弹窗
const banTargetIds = ref<number[]>([]);
const banTargetDetailId = ref<number | undefined>(undefined);
const banForm = reactive({ hours: 0, reason: '', freeze: false });

function openBanModal(ids: number[], detailId?: number) {
  banTargetIds.value = [...ids];
  banTargetDetailId.value = detailId;
  banForm.hours = 0;
  banForm.reason = '';
  banForm.freeze = false;
}

async function submitBan() {
  const ids = banTargetIds.value;
  const detailId = banTargetDetailId.value;
  banTargetIds.value = [];
  await execCardAction(
    ids,
    'ban',
    {
      ban_hours: banForm.hours > 0 ? banForm.hours : 0,
      ban_reason: banForm.reason.trim(),
      ban_freeze: banForm.freeze,
    },
    detailId,
  );
}

// 补时/加点弹窗
const adjustOpen = ref<'time' | 'points' | null>(null);
const adjustTargetIds = ref<number[]>([]);
const adjustTargetDetailId = ref<number | undefined>(undefined);
const adjustVal = ref(24);

function openAdjust(mode: 'time' | 'points', ids: number[], detailId?: number) {
  adjustTargetIds.value = [...ids];
  adjustTargetDetailId.value = detailId;
  adjustVal.value = mode === 'time' ? 24 : 50;
  adjustOpen.value = mode;
}

async function submitAdjust() {
  const mode = adjustOpen.value;
  const ids = adjustTargetIds.value;
  const detailId = adjustTargetDetailId.value;
  adjustOpen.value = null;
  if (mode === 'time') {
    await execCardAction(ids, 'add_time', { delta_seconds: Math.round(adjustVal.value * 3600) }, detailId);
  } else if (mode === 'points') {
    await execCardAction(ids, 'add_points', { delta_points: Math.round(adjustVal.value) }, detailId);
  }
}

// 卡密详情右侧抽屉
const detail = ref<any | null>(null);
const kvForm = reactive({ key: '', value: '', locked: false });

async function openDetail(id: number) {
  detail.value = await adminApi.get(`/cards/${id}`);
  kvForm.key = '';
  kvForm.value = '';
  kvForm.locked = false;
}

async function unbindDevice(hwid?: string) {
  if (!detail.value) return;
  await adminApi.post(`/cards/${detail.value.id}/unbind`, hwid ? { hwid } : {});
  notify.success('设备已解绑');
  await openDetail(detail.value.id);
  await load();
}

async function saveCardKv() {
  if (!detail.value || !kvForm.key.trim()) return notify.error('请输入键名');
  try {
    await adminApi.post(`/cards/${detail.value.id}/data`, kvForm);
    notify.success('云端数据已保存');
    await openDetail(detail.value.id);
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delCardKv(key: string) {
  if (!detail.value) return;
  await adminApi.del(`/cards/${detail.value.id}/data/${encodeURIComponent(key)}`);
  notify.success('已删除');
  await openDetail(detail.value.id);
}

async function exportCards(format: 'csv' | 'txt') {
  const qs = new URLSearchParams({ format });
  if (store.activeAppId) qs.set('app_id', store.activeAppId);
  if (filterStatus.value) qs.set('status', filterStatus.value);
  if (search.value.trim()) qs.set('q', search.value.trim());
  try {
    await adminApi.download('GET', `/cards/export?${qs}`, `cards.${format}`);
  } catch (e: any) {
    notify.error(e.message);
  }
}

const statusTabs = [
  { v: '', label: '全部' },
  { v: 'active', label: '使用中' },
  { v: 'unused', label: '未使用' },
  { v: 'frozen', label: '已冻结' },
  { v: 'banned', label: '已封禁' },
  { v: 'expired', label: '已到期' },
];
</script>

<template>
  <div class="space-y-5">
    <!-- Zone 1: 页头（全部按钮严格 34px） -->
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">卡密管理</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">
          共 <span class="font-mono font-medium text-[var(--mx-ink)]">{{ total }}</span> 张卡密 · 支持时长卡、永久卡、点卡与多设备绑定
        </p>
      </div>
      <div class="flex flex-wrap items-center gap-2">
        <button type="button" class="ui-btn ui-btn-secondary" @click="exportCards('txt')">
          <Download class="h-3.5 w-3.5" /> 导出 TXT
        </button>
        <button type="button" class="ui-btn ui-btn-secondary" @click="exportCards('csv')">
          <Download class="h-3.5 w-3.5" /> 导出 CSV
        </button>
        <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-secondary" @click="openImport">
          <Upload class="h-3.5 w-3.5" /> 导入
        </button>
        <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-primary" @click="openGenerate">
          <Plus class="h-3.5 w-3.5" /> 生成卡密
        </button>
      </div>
    </div>

    <!-- Zone 2: 严格 34px 统一筛选工具栏 -->
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div class="ui-segmented max-w-full overflow-x-auto">
        <button
          v-for="tab in statusTabs"
          :key="tab.v"
          type="button"
          class="ui-seg-item"
          :class="filterStatus === tab.v ? 'ui-seg-item-active' : ''"
          @click="filterStatus = tab.v; page = 1; load()"
        >
          {{ tab.label }}
        </button>
      </div>

      <form class="flex items-center gap-2" @submit.prevent="page = 1; load()">
        <div class="relative w-60 sm:w-64">
          <Search class="pointer-events-none absolute top-1/2 left-3 h-3.5 w-3.5 -translate-y-1/2 text-[var(--mx-ink-muted)]" />
          <input v-model="search" class="ui-input !pl-8.5" placeholder="搜索卡密 / 设备码 / 备注" />
        </div>
        <button type="submit" class="ui-btn ui-btn-secondary">搜索</button>
      </form>
    </div>

    <!-- Zone 3: 全宽标准数据表（40px 表头 / 46px 行高 / 右侧吸附操作列） -->
    <div class="ui-card overflow-hidden">
      <div v-if="loading && items.length === 0" class="divide-y divide-[var(--mx-border-subtle)] p-4">
        <div v-for="i in 6" :key="i" class="flex h-[46px] items-center gap-4">
          <div class="ui-skeleton h-4 w-4" />
          <div class="ui-skeleton h-4 w-52" />
          <div class="ui-skeleton h-4 w-20" />
          <div class="ui-skeleton h-5 w-16" />
          <div class="ui-skeleton ml-auto h-6 w-36" />
        </div>
      </div>

      <UiEmpty v-else-if="items.length === 0" title="暂无卡密" description="点击右上角「生成卡密」或切换筛选条件">
        <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-primary" @click="openGenerate">
          <Plus class="h-3.5 w-3.5" /> 生成卡密
        </button>
      </UiEmpty>

      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th class="w-10">
                <input type="checkbox" class="ui-checkbox" :checked="allSelected" @change="toggleSelectAll" />
              </th>
              <th>卡密</th>
              <th>卡种</th>
              <th>状态</th>
              <th>剩余时长 / 点数</th>
              <th>设备</th>
              <th>备注 / 归属</th>
              <th class="ui-sticky-col text-right">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr
              v-for="c in items"
              :key="c.id"
              :class="selected.includes(c.id) ? 'bg-[var(--mx-accent-wash)]/50' : ''"
            >
              <td>
                <input type="checkbox" class="ui-checkbox" :checked="selected.includes(c.id)" @change="toggleRow(c.id)" />
              </td>
              <td class="whitespace-nowrap">
                <div class="flex items-center gap-1">
                  <span
                    class="font-mono text-[13px] font-medium"
                    :class="c.status === 'banned' ? 'text-[var(--mx-ink-muted)] line-through' : 'text-[var(--mx-ink)]'"
                  >
                    {{ c.card_key }}
                  </span>
                  <UiCopyBtn :text="c.card_key" toast="已复制卡密" size="xs" />
                </div>
                <p class="mt-0.5 font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ c.batch_id || fmtTime(c.created_at) }}</p>
              </td>
              <td class="whitespace-nowrap text-xs text-[var(--mx-ink-secondary)]">{{ c.card_type }}</td>
              <td class="whitespace-nowrap">
                <UiBadge :tone="CARD_STATUS_META[c.display_status]?.tone ?? 'zinc'">
                  {{ CARD_STATUS_META[c.display_status]?.label ?? c.display_status }}
                </UiBadge>
              </td>
              <td class="whitespace-nowrap font-mono text-xs">
                <div>{{ c.status === 'unused' ? fmtDuration(c.duration_seconds) : fmtDuration(c.remaining_seconds) }}</div>
                <div v-if="c.points !== null" class="mt-0.5 text-[11px] text-[var(--mx-accent)]">
                  {{ c.points }}/{{ c.points_total }} 点
                </div>
              </td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">
                {{ c.bound_devices }} / {{ c.max_devices }}
              </td>
              <td class="max-w-[180px] truncate text-xs text-[var(--mx-ink-secondary)]" :title="c.note || ''">
                <span v-if="c.owner_name" class="mr-1.5 rounded bg-[var(--mx-rail)] px-1.5 py-0.5 text-[11px] text-[var(--mx-ink)]">
                  {{ c.owner_name }}
                </span>
                <span>{{ c.note || '—' }}</span>
              </td>
              <td class="ui-sticky-col whitespace-nowrap text-right">
                <div class="inline-flex items-center justify-end gap-1">
                  <button
                    v-if="store.canWrite && c.display_status !== 'banned'"
                    type="button"
                    class="ui-btn ui-btn-ghost ui-btn-sm"
                    :title="c.frozen_by ? '解冻并补回冻结时长' : '冻结此卡密'"
                    @click="execCardAction([c.id], c.frozen_by ? 'unfreeze' : 'freeze')"
                  >
                    <Sun v-if="c.frozen_by" class="h-3.5 w-3.5 text-[#B45309] dark:text-[#FBBF24]" />
                    <Snowflake v-else class="h-3.5 w-3.5 text-[#0369A1] dark:text-[#38BDF8]" />
                    <span>{{ c.frozen_by ? '解冻' : '冻结' }}</span>
                  </button>
                  <button
                    v-if="store.canWrite"
                    type="button"
                    class="ui-btn ui-btn-ghost ui-btn-sm"
                    :class="
                      c.status === 'banned'
                        ? '!text-[#15803D] dark:!text-[#34D399]'
                        : '!text-[#BE123C] dark:!text-[#FB7185]'
                    "
                    @click="c.status === 'banned' ? execCardAction([c.id], 'unban') : openBanModal([c.id])"
                  >
                    <ShieldCheck v-if="c.status === 'banned'" class="h-3.5 w-3.5" />
                    <Ban v-else class="h-3.5 w-3.5" />
                    <span>{{ c.status === 'banned' ? '解封' : '封禁' }}</span>
                  </button>
                  <button type="button" class="ui-btn ui-btn-secondary ui-btn-sm" @click="openDetail(c.id)">
                    <Eye class="h-3.5 w-3.5" /> 详情
                  </button>
                  <button
                    v-if="store.canWrite"
                    type="button"
                    class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C] dark:hover:!text-[#FB7185]"
                    title="删除卡密"
                    @click="execCardAction([c.id], 'delete')"
                  >
                    <Trash2 class="h-3.5 w-3.5" />
                  </button>
                </div>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="page" :page-size="pageSize" :total="total" @change="(p) => { page = p; load(); }" />
    </div>

    <!-- 居中单行批量操作悬浮胶囊栏 -->
    <Transition name="fade">
      <div
        v-if="selected.length > 0 && store.canWrite"
        class="fixed bottom-5 left-1/2 z-30 flex max-w-[calc(100vw-2rem)] -translate-x-1/2 items-center gap-1.5 overflow-x-auto rounded-full border border-white/10 bg-[#14161B] px-4 py-2 text-xs text-white shadow-2xl dark:border-white/15 dark:bg-[#1C1F26]"
      >
        <span class="flex items-center gap-1.5 pr-1 font-medium whitespace-nowrap">
          <span class="h-1.5 w-1.5 rounded-full bg-[#4F7DF3]" />
          已选 <strong class="font-mono">{{ selected.length }}</strong> 张
        </span>
        <span class="h-3.5 w-px bg-white/15" />
        <button type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="openAdjust('time', selected)">补时</button>
        <button type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="openAdjust('points', selected)">加点</button>
        <button type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="runBatch('unbind_all')">解绑设备</button>
        <button type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="runBatch('freeze')">冻结</button>
        <button type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="runBatch('unfreeze')">解冻</button>
        <button type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="openBanModal(selected)">封禁</button>
        <button type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap hover:bg-white/10 cursor-pointer" @click="runBatch('unban')">解封</button>
        <span class="h-3.5 w-px bg-white/15" />
        <button type="button" class="h-[26px] rounded-full px-2.5 whitespace-nowrap text-[#FB7185] hover:bg-rose-500/20 cursor-pointer" @click="runBatch('delete')">删除</button>
        <button type="button" class="ml-0.5 flex h-6 w-6 shrink-0 items-center justify-center rounded-full text-white/60 hover:bg-white/10 hover:text-white cursor-pointer" title="取消选择" @click="selected = []">
          <X class="h-3.5 w-3.5" />
        </button>
      </div>
    </Transition>

    <!-- 右侧 480px 卡密详情浮层抽屉 -->
    <UiDrawer
      :open="!!detail"
      title="卡密详情"
      :subtitle="detail?.card_key"
      @close="detail = null"
    >
      <template #badge>
        <UiBadge v-if="detail" :tone="CARD_STATUS_META[detail.display_status]?.tone ?? 'zinc'">
          {{ CARD_STATUS_META[detail.display_status]?.label ?? detail.display_status }}
        </UiBadge>
      </template>

      <div v-if="detail" class="space-y-5 text-xs">
        <!-- 卡密单号复制与快捷操作条（统一 28px） -->
        <div class="flex items-center justify-between rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] px-3 py-2">
          <span class="truncate font-mono text-[13px] font-semibold text-[var(--mx-ink)]">{{ detail.card_key }}</span>
          <UiCopyBtn :text="detail.card_key" label="复制" toast="已复制卡密" variant="secondary" size="sm" />
        </div>

        <div v-if="store.canWrite" class="flex flex-wrap items-center gap-1.5">
          <button type="button" class="ui-btn ui-btn-secondary ui-btn-sm" @click="openAdjust('time', [detail.id], detail.id)">
            <Clock class="h-3.5 w-3.5" /> 补时/扣时
          </button>
          <button type="button" class="ui-btn ui-btn-secondary ui-btn-sm" @click="openAdjust('points', [detail.id], detail.id)">
            <Coins class="h-3.5 w-3.5" /> 增减点数
          </button>
          <button
            v-if="detail.status !== 'banned'"
            type="button"
            class="ui-btn ui-btn-secondary ui-btn-sm"
            @click="execCardAction([detail.id], detail.frozen_by ? 'unfreeze' : 'freeze', {}, detail.id)"
          >
            <Sun v-if="detail.frozen_by" class="h-3.5 w-3.5 text-[#B45309] dark:text-[#FBBF24]" />
            <Snowflake v-else class="h-3.5 w-3.5 text-[#0369A1] dark:text-[#38BDF8]" />
            {{ detail.frozen_by ? '解冻' : '冻结' }}
          </button>
          <button
            type="button"
            class="ui-btn ui-btn-secondary ui-btn-sm"
            :class="detail.status === 'banned' ? '!text-[#15803D] dark:!text-[#34D399]' : '!text-[#BE123C] dark:!text-[#FB7185]'"
            @click="detail.status === 'banned' ? execCardAction([detail.id], 'unban', {}, detail.id) : openBanModal([detail.id], detail.id)"
          >
            <ShieldCheck v-if="detail.status === 'banned'" class="h-3.5 w-3.5" />
            <Ban v-else class="h-3.5 w-3.5" />
            {{ detail.status === 'banned' ? '解封' : '封禁' }}
          </button>
          <button
            type="button"
            class="ui-btn ui-btn-danger-soft ui-btn-sm"
            @click="execCardAction([detail.id], 'delete', {}, detail.id)"
          >
            <Trash2 class="h-3.5 w-3.5" /> 删除
          </button>
        </div>

        <div
          v-if="detail.ban_reason"
          class="rounded-[8px] border border-[#BE123C]/25 bg-[#FFF1F2] px-3.5 py-2.5 text-xs text-[#BE123C] dark:border-rose-400/25 dark:bg-rose-500/10 dark:text-[#FB7185]"
        >
          封禁原因：{{ detail.ban_reason }}
          <span v-if="detail.ban_until" class="ml-1.5 font-mono">（截止 {{ fmtTime(detail.ban_until) }}）</span>
        </div>

        <!-- 等高 2×2 元数据网格 -->
        <div class="grid grid-cols-2 gap-2.5">
          <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
            <p class="text-[11px] text-[var(--mx-ink-muted)]">卡种规格</p>
            <p class="mt-1 truncate text-[13px] font-medium text-[var(--mx-ink)]">{{ detail.card_type }}</p>
          </div>
          <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
            <p class="text-[11px] text-[var(--mx-ink-muted)]">到期时间</p>
            <p class="mt-1 font-mono text-[13px] font-medium text-[var(--mx-ink)]">{{ detail.expire_at ? fmtTime(detail.expire_at) : '永久 / 未激活' }}</p>
          </div>
          <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
            <p class="text-[11px] text-[var(--mx-ink-muted)]">点数配额</p>
            <p class="mt-1 font-mono text-[13px] font-medium text-[var(--mx-ink)]">
              {{ detail.points !== null ? `${detail.points} / ${detail.points_total}` : '纯时长卡' }}
            </p>
          </div>
          <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
            <p class="text-[11px] text-[var(--mx-ink-muted)]">解绑配额</p>
            <p class="mt-1 font-mono text-[13px] font-medium text-[var(--mx-ink)]">
              {{ detail.unbind_count }}/{{ detail.max_unbinds < 0 ? '∞' : detail.max_unbinds }}
              <span class="ml-1 font-sans text-[11px] font-normal text-[#15803D] dark:text-[#34D399]">(免费余 {{ detail.free_unbinds_left }})</span>
            </p>
          </div>
        </div>

        <!-- 绑定设备 -->
        <div class="space-y-2">
          <div class="flex items-center justify-between">
            <h4 class="text-[13px] font-semibold text-[var(--mx-ink)]">已绑定设备 ({{ detail.devices.length }}/{{ detail.max_devices }})</h4>
            <button
              v-if="store.canWrite && detail.devices.length > 0"
              type="button"
              class="ui-btn ui-btn-secondary ui-btn-sm"
              @click="unbindDevice()"
            >
              <Unlink class="h-3 w-3" /> 全部解绑
            </button>
          </div>
          <div class="divide-y divide-[var(--mx-border-subtle)] overflow-hidden rounded-[8px] border border-[var(--mx-border)]">
            <div v-for="d in detail.devices" :key="d.id" class="flex items-center justify-between gap-2 px-3.5 py-2.5">
              <div class="min-w-0">
                <p class="truncate font-mono text-xs font-medium text-[var(--mx-ink)]" :title="d.hwid">{{ d.hwid }}</p>
                <p class="mt-0.5 font-mono text-[11px] text-[var(--mx-ink-muted)]">
                  {{ d.last_ip || '—' }} · 登录 {{ d.login_count }} 次 · {{ fmtTime(d.last_login_at) }}
                </p>
              </div>
              <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-danger-soft ui-btn-sm" @click="unbindDevice(d.hwid)">解绑</button>
            </div>
            <div v-if="detail.devices.length === 0" class="py-5 text-center text-xs text-[var(--mx-ink-muted)]">暂未绑定任何设备</div>
          </div>
        </div>

        <!-- 云端 KV 数据 -->
        <div class="space-y-2.5">
          <h4 class="text-[13px] font-semibold text-[var(--mx-ink)]">云端 KV 数据 ({{ detail.data.length }})</h4>
          <div class="divide-y divide-[var(--mx-border-subtle)] overflow-hidden rounded-[8px] border border-[var(--mx-border)]">
            <div v-for="row in detail.data" :key="row.key" class="flex items-center justify-between gap-2 px-3.5 py-2.5">
              <div class="min-w-0 flex-1">
                <div class="flex items-center gap-1.5">
                  <span class="font-mono text-xs font-semibold text-[var(--mx-accent)]">{{ row.key }}</span>
                  <Lock v-if="row.locked" class="h-3 w-3 text-[#B45309] dark:text-[#FBBF24]" title="已锁定，客户端不可覆写" />
                </div>
                <p class="mt-0.5 break-all font-mono text-xs text-[var(--mx-ink-secondary)]">{{ row.value }}</p>
              </div>
              <button
                v-if="store.canWrite"
                type="button"
                class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]"
                @click="delCardKv(row.key)"
              >
                <Trash2 class="h-3.5 w-3.5" />
              </button>
            </div>
            <div v-if="detail.data.length === 0" class="py-5 text-center text-xs text-[var(--mx-ink-muted)]">暂无云端 KV 数据</div>
          </div>

          <div v-if="store.canWrite" class="space-y-2.5 rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
            <div class="grid grid-cols-2 gap-2">
              <input v-model="kvForm.key" class="ui-input font-mono" placeholder="键名 key" />
              <input v-model="kvForm.value" class="ui-input" placeholder="键值 value" />
            </div>
            <div class="flex items-center justify-between gap-2">
              <UiSwitch v-model="kvForm.locked" label="锁定键（禁止客户端覆写）" />
              <button type="button" class="ui-btn ui-btn-primary ui-btn-sm" @click="saveCardKv">保存键值</button>
            </div>
          </div>
        </div>
      </div>
    </UiDrawer>

    <!-- 生成卡密弹窗（540px） -->
    <UiModal :open="genOpen" title="批量生成卡密" subtitle="单次最多生成 500 张，自动归属当前应用" size="md" @close="genOpen = false">
      <div v-if="generatedKeys.length === 0" class="space-y-4">
        <div>
          <label class="ui-label">选择卡种</label>
          <select v-model.number="genForm.card_type_id" class="ui-input">
            <option v-for="ct in cardTypes" :key="ct.id" :value="ct.id">
              {{ ct.name }}（{{ fmtDuration(ct.duration_seconds) }}{{ ct.points > 0 ? ` · ${ct.points}点` : '' }}）
            </option>
          </select>
        </div>
        <div class="grid gap-3.5 sm:grid-cols-2">
          <div>
            <label class="ui-label">生成数量（1~500）</label>
            <input v-model.number="genForm.count" type="number" min="1" max="500" class="ui-input font-mono" />
          </div>
          <div>
            <label class="ui-label">自定义前缀（可选）</label>
            <input v-model="genForm.prefix" class="ui-input font-mono uppercase" placeholder="留空按卡种前缀" />
          </div>
        </div>
        <div>
          <label class="ui-label">批次备注</label>
          <input v-model="genForm.note" class="ui-input" placeholder="如：官网渠道发放" />
        </div>
      </div>
      <div v-else class="space-y-3">
        <div class="flex items-center justify-between">
          <UiBadge tone="emerald">已成功生成 {{ generatedKeys.length }} 张卡密</UiBadge>
          <UiCopyBtn :text="generatedKeys.join('\n')" label="复制全部" toast="已复制全部卡密" variant="secondary" size="sm" />
        </div>
        <textarea readonly rows="10" class="ui-input font-mono text-xs" :value="generatedKeys.join('\n')" />
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="genOpen = false">关闭</button>
        <button v-if="generatedKeys.length === 0" type="button" class="ui-btn ui-btn-primary" @click="doGenerate">立即生成</button>
      </template>
    </UiModal>

    <!-- 导入卡密弹窗（540px） -->
    <UiModal :open="impOpen" title="批量导入卡密" subtitle="每行一条卡密，重复或空行自动跳过" size="md" @close="impOpen = false">
      <div class="space-y-4">
        <div>
          <label class="ui-label">归属卡种</label>
          <select v-model.number="impForm.card_type_id" class="ui-input">
            <option v-for="ct in cardTypes" :key="ct.id" :value="ct.id">{{ ct.name }}</option>
          </select>
        </div>
        <div>
          <label class="ui-label">卡密列表</label>
          <textarea v-model="impForm.text" rows="8" class="ui-input font-mono text-xs" placeholder="每行粘贴一个卡密…" />
        </div>
        <div>
          <label class="ui-label">备注</label>
          <input v-model="impForm.note" class="ui-input" placeholder="可选" />
        </div>
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="impOpen = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="doImport">导入卡密</button>
      </template>
    </UiModal>

    <!-- 补时/加点弹窗（420px） -->
    <UiModal
      :open="!!adjustOpen"
      :title="adjustOpen === 'time' ? (adjustTargetIds.length > 1 ? '批量补时/扣时' : '补时/扣时') : (adjustTargetIds.length > 1 ? '批量增减点数' : '增减点数')"
      size="sm"
      @close="adjustOpen = null"
    >
      <div>
        <label class="ui-label">
          {{ adjustOpen === 'time' ? '变更小时数（正数补时，负数扣时）' : '变更点数（正数加点，负数扣点）' }}
        </label>
        <input v-model.number="adjustVal" type="number" class="ui-input font-mono" />
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="adjustOpen = null">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="submitAdjust">确认应用</button>
      </template>
    </UiModal>

    <!-- 封禁弹窗（420px） -->
    <UiModal
      :open="banTargetIds.length > 0"
      :title="banTargetIds.length > 1 ? `封禁 ${banTargetIds.length} 张卡密` : '封禁卡密'"
      subtitle="封禁后在线设备将在下次心跳立即下线"
      size="sm"
      @close="banTargetIds = []"
    >
      <div class="space-y-4">
        <div>
          <label class="ui-label">封禁时长（小时，填 0 为永久封禁）</label>
          <input v-model.number="banForm.hours" type="number" min="0" max="87600" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">封禁原因（可选，将返回给客户端提示）</label>
          <input v-model="banForm.reason" class="ui-input" placeholder="如：违规共享卡密" />
        </div>
        <UiSwitch v-model="banForm.freeze" label="封禁期间暂停倒计时" description="解封时自动补回封禁期间消耗的时长" />
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="banTargetIds = []">取消</button>
        <button type="button" class="ui-btn ui-btn-danger" @click="submitBan">确认封禁</button>
      </template>
    </UiModal>
  </div>
</template>

<script setup lang="ts">
import { computed, onMounted, reactive, ref, watch } from 'vue';
import { Plus, Upload, Download, Copy, Search, Eye, Trash2, Unlink, Lock } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { CARD_STATUS_META, copyText, fmtDuration, fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
import UiEmpty from '@/ui/UiEmpty.vue';
import UiPagination from '@/ui/UiPagination.vue';

const store = useAppStore();

const items = ref<any[]>([]);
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

// 批量操作
async function runBatch(action: string, extra: Record<string, unknown> = {}) {
  if (selected.value.length === 0) return;
  if (action === 'delete') {
    const ok = await confirmAction({
      title: `删除 ${selected.value.length} 张卡密`,
      message: '删除后不可恢复，在线设备也将被踢下线。',
      confirmText: '确认删除',
      danger: true,
    });
    if (!ok) return;
  }
  try {
    const res = await adminApi.post<{ affected: number }>('/cards/batch', {
      ids: selected.value,
      action,
      ...extra,
    });
    notify.success(`批量操作完成，影响 ${res.affected} 张卡密`);
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 补时/加点小弹窗
const adjustOpen = ref<'time' | 'points' | null>(null);
const adjustVal = ref(24);

async function submitAdjust() {
  if (adjustOpen.value === 'time') {
    await runBatch('add_time', { delta_seconds: Math.round(adjustVal.value * 3600) });
  } else if (adjustOpen.value === 'points') {
    await runBatch('add_points', { delta_points: Math.round(adjustVal.value) });
  }
  adjustOpen.value = null;
}

// 卡密详情弹窗（含绑定设备解绑/换绑 + 云端 KV）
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
</script>

<template>
  <div class="space-y-4">
    <!-- 页头 -->
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">卡密管理</h1>
        <p class="text-xs text-zinc-500">支持时长卡、永久卡、点卡与多设备绑定</p>
      </div>
      <div class="flex flex-wrap items-center gap-2">
        <button class="ui-btn ui-btn-secondary text-xs" @click="exportCards('txt')">
          <Download class="h-3.5 w-3.5" /> 导出 TXT
        </button>
        <button class="ui-btn ui-btn-secondary text-xs" @click="exportCards('csv')">
          <Download class="h-3.5 w-3.5" /> 导出 CSV
        </button>
        <button v-if="store.canWrite" class="ui-btn ui-btn-secondary text-xs" @click="openImport">
          <Upload class="h-3.5 w-3.5" /> 导入
        </button>
        <button v-if="store.canWrite" class="ui-btn ui-btn-primary text-xs" @click="openGenerate">
          <Plus class="h-3.5 w-3.5" /> 生成卡密
        </button>
      </div>
    </div>

    <!-- 筛选与搜索条 -->
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div class="flex flex-wrap items-center gap-1 rounded-lg border border-zinc-200 bg-white p-1 text-xs dark:border-zinc-800 dark:bg-zinc-900">
        <button
          v-for="tab in [
            { v: '', label: '全部' },
            { v: 'unused', label: '未使用' },
            { v: 'active', label: '使用中' },
            { v: 'expired', label: '已到期' },
            { v: 'frozen', label: '已冻结' },
            { v: 'banned', label: '已封禁' },
          ]"
          :key="tab.v"
          class="rounded-md px-2.5 py-1 font-medium transition cursor-pointer"
          :class="
            filterStatus === tab.v
              ? 'bg-zinc-900 text-white dark:bg-zinc-100 dark:text-zinc-900'
              : 'text-zinc-500 hover:text-zinc-900 dark:hover:text-zinc-100'
          "
          @click="filterStatus = tab.v; page = 1; load()"
        >
          {{ tab.label }}
        </button>
      </div>

      <form class="flex items-center gap-2" @submit.prevent="page = 1; load()">
        <div class="relative">
          <Search class="pointer-events-none absolute top-2.5 left-2.5 h-3.5 w-3.5 text-zinc-400" />
          <input v-model="search" class="ui-input !pl-8 !py-1.5 text-xs w-64" placeholder="搜卡密 / 设备码 / 备注" />
        </div>
        <button type="submit" class="ui-btn ui-btn-secondary !py-1.5 text-xs">搜索</button>
      </form>
    </div>

    <!-- 批量操作浮条 -->
    <div
      v-if="selected.length > 0 && store.canWrite"
      class="flex flex-wrap items-center gap-2 rounded-xl border border-zinc-900/15 bg-zinc-900 px-4 py-2.5 text-xs text-white dark:border-zinc-700 dark:bg-zinc-800"
    >
      <span class="font-medium">已选 {{ selected.length }} 张</span>
      <span class="h-3.5 w-px bg-white/20" />
      <button class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="adjustVal = 24; adjustOpen = 'time'">补时</button>
      <button class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="adjustVal = 50; adjustOpen = 'points'">加点</button>
      <button class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('unbind_all')">解绑设备</button>
      <button class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('freeze')">冻结</button>
      <button class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('unfreeze')">解冻</button>
      <button class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('ban', { ban_reason: '后台批量封禁' })">封禁</button>
      <button class="rounded px-2 py-1 hover:bg-white/10 cursor-pointer" @click="runBatch('unban')">解封</button>
      <button class="ml-auto rounded px-2 py-1 text-rose-300 hover:bg-rose-500/20 cursor-pointer" @click="runBatch('delete')">删除</button>
    </div>

    <!-- 卡密表格 -->
    <div class="ui-card overflow-hidden">
      <div v-if="items.length === 0">
        <UiEmpty title="暂无卡密" description="点击右上角「生成卡密」快速创建" />
      </div>
      <div v-else class="overflow-x-auto">
        <table class="w-full text-left text-xs">
          <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
            <tr>
              <th class="w-10 px-4 py-2.5">
                <input type="checkbox" :checked="allSelected" class="accent-zinc-900 dark:accent-zinc-100" @change="toggleSelectAll" />
              </th>
              <th class="px-3 py-2.5 font-medium">卡密</th>
              <th class="px-3 py-2.5 font-medium">卡种</th>
              <th class="px-3 py-2.5 font-medium">状态</th>
              <th class="px-3 py-2.5 font-medium">剩余 / 点数</th>
              <th class="px-3 py-2.5 font-medium">设备</th>
              <th class="px-3 py-2.5 font-medium">备注 / 代理</th>
              <th class="px-3 py-2.5 font-medium text-right">操作</th>
            </tr>
          </thead>
          <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
            <tr v-for="c in items" :key="c.id" class="hover:bg-zinc-50/70 dark:hover:bg-zinc-900/50">
              <td class="px-4 py-2.5">
                <input type="checkbox" :checked="selected.includes(c.id)" class="accent-zinc-900 dark:accent-zinc-100" @change="toggleRow(c.id)" />
              </td>
              <td class="px-3 py-2.5">
                <div class="flex items-center gap-1.5">
                  <span class="font-mono font-medium text-zinc-900 dark:text-zinc-100">{{ c.card_key }}</span>
                  <button class="text-zinc-400 hover:text-zinc-700 dark:hover:text-zinc-200 cursor-pointer" @click="copyText(c.card_key, '已复制卡密')">
                    <Copy class="h-3 w-3" />
                  </button>
                </div>
                <p class="mt-0.5 font-mono text-[11px] text-zinc-400">{{ c.batch_id || fmtTime(c.created_at) }}</p>
              </td>
              <td class="px-3 py-2.5">{{ c.card_type }}</td>
              <td class="px-3 py-2.5">
                <UiBadge :tone="CARD_STATUS_META[c.display_status]?.tone ?? 'zinc'">
                  {{ CARD_STATUS_META[c.display_status]?.label ?? c.display_status }}
                </UiBadge>
              </td>
              <td class="px-3 py-2.5 font-mono">
                <div v-if="c.status === 'unused'">{{ fmtDuration(c.duration_seconds) }}</div>
                <div v-else>{{ fmtDuration(c.remaining_seconds) }}</div>
                <div v-if="c.points !== null" class="text-[11px] text-violet-600 dark:text-violet-400">{{ c.points }}/{{ c.points_total }} 点</div>
              </td>
              <td class="px-3 py-2.5 font-mono">{{ c.bound_devices }}/{{ c.max_devices }}</td>
              <td class="px-3 py-2.5 max-w-[180px] truncate text-zinc-500">
                <span v-if="c.owner_name" class="mr-1 rounded bg-zinc-100 px-1 py-0.5 text-[10px] dark:bg-zinc-800">{{ c.owner_name }}</span>
                {{ c.note || '—' }}
              </td>
              <td class="px-3 py-2.5 text-right">
                <button class="ui-btn ui-btn-ghost !px-2 !py-1 text-xs" @click="openDetail(c.id)">
                  <Eye class="h-3.5 w-3.5" /> 详情
                </button>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="page" :page-size="pageSize" :total="total" @change="(p) => { page = p; load(); }" />
    </div>

    <!-- 生成卡密弹窗 -->
    <UiModal :open="genOpen" title="批量生成卡密" size="md" @close="genOpen = false">
      <div v-if="generatedKeys.length === 0" class="space-y-4">
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">选择卡种</label>
          <select v-model.number="genForm.card_type_id" class="ui-input">
            <option v-for="ct in cardTypes" :key="ct.id" :value="ct.id">
              {{ ct.name }}（{{ fmtDuration(ct.duration_seconds) }}{{ ct.points > 0 ? ` · ${ct.points}点` : '' }}）
            </option>
          </select>
        </div>
        <div class="grid gap-3 sm:grid-cols-2">
          <div>
            <label class="mb-1 block text-xs font-medium text-zinc-500">生成数量（1~500）</label>
            <input v-model.number="genForm.count" type="number" min="1" max="500" class="ui-input font-mono" />
          </div>
          <div>
            <label class="mb-1 block text-xs font-medium text-zinc-500">自定义前缀（可选）</label>
            <input v-model="genForm.prefix" class="ui-input font-mono uppercase" placeholder="留空按卡种前缀" />
          </div>
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">备注</label>
          <input v-model="genForm.note" class="ui-input" placeholder="如：活动发放" />
        </div>
      </div>
      <div v-else class="space-y-3">
        <div class="flex items-center justify-between text-xs">
          <span class="font-medium text-emerald-600 dark:text-emerald-400">已生成 {{ generatedKeys.length }} 张卡密</span>
          <button class="ui-btn ui-btn-secondary !px-2.5 !py-1 text-xs" @click="copyText(generatedKeys.join('\n'), '已复制全部卡密')">
            <Copy class="h-3.5 w-3.5" /> 复制全部
          </button>
        </div>
        <textarea readonly rows="10" class="ui-input font-mono text-xs" :value="generatedKeys.join('\n')" />
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="genOpen = false">关闭</button>
        <button v-if="generatedKeys.length === 0" class="ui-btn ui-btn-primary" @click="doGenerate">立即生成</button>
      </template>
    </UiModal>

    <!-- 导入卡密弹窗 -->
    <UiModal :open="impOpen" title="批量导入卡密" size="md" @close="impOpen = false">
      <div class="space-y-3">
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">归属卡种</label>
          <select v-model.number="impForm.card_type_id" class="ui-input">
            <option v-for="ct in cardTypes" :key="ct.id" :value="ct.id">{{ ct.name }}</option>
          </select>
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">卡密列表（每行一个，自动去重）</label>
          <textarea v-model="impForm.text" rows="8" class="ui-input font-mono text-xs" placeholder="每行粘贴一个卡密..." />
        </div>
        <div>
          <label class="mb-1 block text-xs font-medium text-zinc-500">备注</label>
          <input v-model="impForm.note" class="ui-input text-xs" />
        </div>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="impOpen = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="doImport">导入</button>
      </template>
    </UiModal>

    <!-- 补时/加点弹窗 -->
    <UiModal :open="!!adjustOpen" :title="adjustOpen === 'time' ? '批量补时/扣时' : '批量增减点数'" size="sm" @close="adjustOpen = null">
      <div>
        <label class="mb-1 block text-xs text-zinc-500">
          {{ adjustOpen === 'time' ? '变更小时数（正数加时，负数扣时）' : '变更点数（正数增加，负数扣减）' }}
        </label>
        <input v-model.number="adjustVal" type="number" class="ui-input font-mono" />
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="adjustOpen = null">取消</button>
        <button class="ui-btn ui-btn-primary" @click="submitAdjust">应用</button>
      </template>
    </UiModal>

    <!-- 卡密详情弹窗 -->
    <UiModal :open="!!detail" :title="`卡密详情 · ${detail?.card_key}`" size="lg" @close="detail = null">
      <div v-if="detail" class="space-y-5 text-xs">
        <div class="grid grid-cols-2 gap-3 rounded-xl bg-zinc-50 p-3.5 sm:grid-cols-4 dark:bg-zinc-900/70">
          <div><p class="text-zinc-400">卡种</p><p class="mt-0.5 font-medium">{{ detail.card_type }}</p></div>
          <div><p class="text-zinc-400">状态</p><p class="mt-0.5"><UiBadge :tone="CARD_STATUS_META[detail.display_status]?.tone">{{ CARD_STATUS_META[detail.display_status]?.label }}</UiBadge></p></div>
          <div><p class="text-zinc-400">到期时间</p><p class="mt-0.5 font-mono">{{ fmtTime(detail.expire_at) }}</p></div>
          <div><p class="text-zinc-400">解绑情况</p><p class="mt-0.5 font-mono">{{ detail.unbind_count }}/{{ detail.max_unbinds < 0 ? '∞' : detail.max_unbinds }} (免费余{{ detail.free_unbinds_left }})</p></div>
        </div>

        <!-- 绑定设备 -->
        <div>
          <div class="mb-2 flex items-center justify-between">
            <h4 class="text-sm font-semibold">绑定设备（{{ detail.devices.length }}/{{ detail.max_devices }}）</h4>
            <button v-if="store.canWrite && detail.devices.length > 0" class="ui-btn ui-btn-secondary !px-2 !py-1 text-xs" @click="unbindDevice()">
              <Unlink class="h-3 w-3" /> 全部解绑
            </button>
          </div>
          <div class="divide-y divide-zinc-100 rounded-xl border border-zinc-200 dark:divide-zinc-800 dark:border-zinc-800">
            <div v-for="d in detail.devices" :key="d.id" class="flex items-center justify-between px-3.5 py-2">
              <div>
                <p class="font-mono font-medium">{{ d.hwid }}</p>
                <p class="text-[11px] text-zinc-400">IP: {{ d.last_ip || '—' }} · 登录 {{ d.login_count }} 次 · {{ fmtTime(d.last_login_at) }}</p>
              </div>
              <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-xs text-rose-600" @click="unbindDevice(d.hwid)">解绑</button>
            </div>
            <div v-if="detail.devices.length === 0" class="py-5 text-center text-zinc-400">暂未绑定任何设备</div>
          </div>
        </div>

        <!-- 卡密云端 KV -->
        <div>
          <h4 class="mb-2 text-sm font-semibold">卡密云端 KV 数据</h4>
          <div v-if="store.canWrite" class="mb-3 flex flex-wrap items-center gap-2">
            <input v-model="kvForm.key" class="ui-input w-36 font-mono text-xs" placeholder="key" />
            <input v-model="kvForm.value" class="ui-input flex-1 text-xs" placeholder="value" />
            <label class="flex items-center gap-1 text-xs text-zinc-500">
              <input v-model="kvForm.locked" type="checkbox" class="accent-zinc-900 dark:accent-zinc-100" /> 锁定
            </label>
            <button class="ui-btn ui-btn-primary !py-1.5 text-xs" @click="saveCardKv">保存</button>
          </div>
          <div class="divide-y divide-zinc-100 rounded-xl border border-zinc-200 dark:divide-zinc-800 dark:border-zinc-800">
            <div v-for="row in detail.data" :key="row.key" class="flex items-center justify-between gap-2 px-3.5 py-2">
              <div class="min-w-0">
                <span class="font-mono font-semibold">{{ row.key }}</span>
                <Lock v-if="row.locked" class="ml-1 inline h-3 w-3 text-amber-500" />
                <span class="ml-2 break-all text-zinc-500">{{ row.value }}</span>
              </div>
              <button v-if="store.canWrite" class="text-zinc-400 hover:text-rose-500 cursor-pointer" @click="delCardKv(row.key)">
                <Trash2 class="h-3.5 w-3.5" />
              </button>
            </div>
            <div v-if="detail.data.length === 0" class="py-5 text-center text-zinc-400">暂无云端 KV 数据</div>
          </div>
        </div>
      </div>
    </UiModal>
  </div>
</template>

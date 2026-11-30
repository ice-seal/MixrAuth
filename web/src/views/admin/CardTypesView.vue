<script setup lang="ts">
import { onMounted, reactive, ref, watch } from 'vue';
import { Plus, Pencil, Trash2 } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtDuration, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
import UiEmpty from '@/ui/UiEmpty.vue';

const store = useAppStore();
const list = ref<any[]>([]);
const modalOpen = ref(false);
const editingId = ref<number | null>(null);

const form = reactive({
  name: '',
  is_permanent: false,
  duration_hours: 720,
  points: 0,
  price_yuan: 10,
  max_devices: 1,
  prefix: '',
  free_unbinds: 0,
  free_unbind_period_days: 30,
  agent_allowed: true,
  enabled: true,
  sort: 10,
});

async function load() {
  if (!store.activeAppId) return;
  list.value = await adminApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/card-types`);
}

watch(() => store.activeAppId, load);
onMounted(load);

function openCreate() {
  editingId.value = null;
  Object.assign(form, {
    name: '',
    is_permanent: false,
    duration_hours: 720,
    points: 0,
    price_yuan: 10,
    max_devices: 1,
    prefix: '',
    free_unbinds: 0,
    free_unbind_period_days: 30,
    agent_allowed: true,
    enabled: true,
    sort: 10,
  });
  modalOpen.value = true;
}

function openEdit(ct: any) {
  editingId.value = ct.id;
  Object.assign(form, {
    name: ct.name,
    is_permanent: ct.duration_seconds === null,
    duration_hours: ct.duration_seconds ? Math.round((ct.duration_seconds / 3600) * 100) / 100 : 720,
    points: ct.points,
    price_yuan: ct.price / 100,
    max_devices: ct.max_devices,
    prefix: ct.prefix,
    free_unbinds: ct.free_unbinds,
    free_unbind_period_days: ct.free_unbind_period_days,
    agent_allowed: Boolean(ct.agent_allowed),
    enabled: Boolean(ct.enabled),
    sort: ct.sort,
  });
  modalOpen.value = true;
}

async function save() {
  if (!form.name.trim()) return notify.error('请输入卡种名称');
  const payload = {
    name: form.name.trim(),
    duration_seconds: form.is_permanent ? null : Math.max(60, Math.round(form.duration_hours * 3600)),
    points: Math.max(0, Math.floor(form.points)),
    price: Math.max(0, Math.round(form.price_yuan * 100)),
    max_devices: Math.max(1, Math.floor(form.max_devices)),
    prefix: form.prefix.trim().toUpperCase(),
    free_unbinds: Math.max(0, Math.floor(form.free_unbinds)),
    free_unbind_period_days: Math.max(0, Math.floor(form.free_unbind_period_days)),
    agent_allowed: form.agent_allowed,
    enabled: form.enabled,
    sort: Math.floor(form.sort),
  };
  try {
    if (editingId.value) {
      await adminApi.put(`/card-types/${editingId.value}`, payload);
      notify.success('卡种已更新');
    } else {
      await adminApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/card-types`, payload);
      notify.success('卡种已创建');
    }
    modalOpen.value = false;
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function remove(ct: any) {
  if (!(await confirmAction({ title: `删除卡种「${ct.name}」`, message: '不会删除已生成的历史卡密。', danger: true }))) return;
  await adminApi.del(`/card-types/${ct.id}`);
  notify.success('卡种已删除');
  await load();
}
</script>

<template>
  <div class="space-y-4">
    <div class="flex items-center justify-between">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">卡种规则</h1>
        <p class="text-xs text-zinc-500">定义卡密时长、点卡点数、设备上限、周期免费解绑与代理拿货基准价</p>
      </div>
      <button v-if="store.canWrite" class="ui-btn ui-btn-primary text-xs" @click="openCreate">
        <Plus class="h-4 w-4" /> 新建卡种
      </button>
    </div>

    <div class="ui-card overflow-hidden">
      <UiEmpty v-if="list.length === 0" title="暂无卡种" />
      <div v-else class="overflow-x-auto">
        <table class="w-full text-left text-xs">
          <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
            <tr>
              <th class="px-4 py-2.5 font-medium">名称</th>
              <th class="px-3 py-2.5 font-medium">时长 / 点数</th>
              <th class="px-3 py-2.5 font-medium">代理基准价</th>
              <th class="px-3 py-2.5 font-medium">设备上限</th>
              <th class="px-3 py-2.5 font-medium">周期免费解绑</th>
              <th class="px-3 py-2.5 font-medium">前缀</th>
              <th class="px-3 py-2.5 font-medium">状态</th>
              <th class="px-4 py-2.5 text-right font-medium">操作</th>
            </tr>
          </thead>
          <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
            <tr v-for="ct in list" :key="ct.id" class="hover:bg-zinc-50/70 dark:hover:bg-zinc-900/50">
              <td class="px-4 py-3 font-medium">{{ ct.name }}</td>
              <td class="px-3 py-3 font-mono">
                {{ fmtDuration(ct.duration_seconds) }}
                <span v-if="ct.points > 0" class="ml-1 text-violet-600 dark:text-violet-400">+ {{ ct.points }}点</span>
              </td>
              <td class="px-3 py-3 font-mono">{{ fmtYuan(ct.price) }}</td>
              <td class="px-3 py-3 font-mono">{{ ct.max_devices }} 台</td>
              <td class="px-3 py-3 font-mono">
                {{ ct.free_unbinds > 0 ? `${ct.free_unbinds}次 / ${ct.free_unbind_period_days}天` : '无' }}
              </td>
              <td class="px-3 py-3 font-mono text-zinc-500">{{ ct.prefix || '—' }}</td>
              <td class="px-3 py-3">
                <UiBadge :tone="ct.enabled ? 'emerald' : 'zinc'">{{ ct.enabled ? '启用' : '停用' }}</UiBadge>
                <UiBadge v-if="ct.agent_allowed" tone="blue" class="ml-1">代理可制</UiBadge>
              </td>
              <td class="px-4 py-3 text-right">
                <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-xs" @click="openEdit(ct)">
                  <Pencil class="h-3.5 w-3.5" />
                </button>
                <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-xs text-rose-500" @click="remove(ct)">
                  <Trash2 class="h-3.5 w-3.5" />
                </button>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </div>

    <UiModal :open="modalOpen" :title="editingId ? '编辑卡种' : '新建卡种'" size="md" @close="modalOpen = false">
      <div class="grid gap-3.5 sm:grid-cols-2">
        <div class="sm:col-span-2">
          <label class="mb-1 block text-xs text-zinc-500">卡种名称</label>
          <input v-model="form.name" class="ui-input" placeholder="如：月卡 / 100点卡" />
        </div>
        <div class="sm:col-span-2">
          <label class="flex cursor-pointer items-center gap-2 text-xs font-medium">
            <input v-model="form.is_permanent" type="checkbox" class="h-4 w-4 accent-zinc-900 dark:accent-zinc-100" />
            永久卡 / 纯点卡（不按时间到期）
          </label>
        </div>
        <div v-if="!form.is_permanent">
          <label class="mb-1 block text-xs text-zinc-500">有效时长（小时，720=30天）</label>
          <input v-model.number="form.duration_hours" type="number" min="0.1" step="1" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">附带点数（0 表示非点卡）</label>
          <input v-model.number="form.points" type="number" min="0" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">代理拿货基准价（元）</label>
          <input v-model.number="form.price_yuan" type="number" min="0" step="0.01" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">最大同时绑定设备数</label>
          <input v-model.number="form.max_devices" type="number" min="1" max="100" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">周期免费解绑次数</label>
          <input v-model.number="form.free_unbinds" type="number" min="0" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">免费解绑周期（天）</label>
          <input v-model.number="form.free_unbind_period_days" type="number" min="0" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">卡密前缀（可选）</label>
          <input v-model="form.prefix" class="ui-input font-mono uppercase" placeholder="如 VIP" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">排序值（小靠前）</label>
          <input v-model.number="form.sort" type="number" class="ui-input font-mono" />
        </div>
        <div class="flex items-center gap-6 sm:col-span-2 pt-1">
          <label class="flex cursor-pointer items-center gap-2 text-xs">
            <input v-model="form.enabled" type="checkbox" class="h-4 w-4 accent-zinc-900 dark:accent-zinc-100" /> 启用此卡种
          </label>
          <label class="flex cursor-pointer items-center gap-2 text-xs">
            <input v-model="form.agent_allowed" type="checkbox" class="h-4 w-4 accent-zinc-900 dark:accent-zinc-100" /> 允许代理商制卡
          </label>
        </div>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="modalOpen = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="save">保存</button>
      </template>
    </UiModal>
  </div>
</template>

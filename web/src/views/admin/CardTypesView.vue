<script setup lang="ts">
import { onMounted, reactive, ref, watch } from 'vue';
import { Plus, Pencil, Trash2 } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtDuration, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
import UiSwitch from '@/ui/UiSwitch.vue';
import UiEmpty from '@/ui/UiEmpty.vue';

const store = useAppStore();
const list = ref<any[]>([]);
const loading = ref(false);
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
  loading.value = true;
  try {
    list.value = await adminApi.get(`/apps/${encodeURIComponent(store.activeAppId)}/card-types`);
  } finally {
    loading.value = false;
  }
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
  <div class="space-y-5">
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">卡种规则</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">定义卡密时长、点卡点数、设备上限、周期免费解绑与代理拿货基准价</p>
      </div>
      <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-primary" @click="openCreate">
        <Plus class="h-3.5 w-3.5" /> 新建卡种
      </button>
    </div>

    <div class="ui-card overflow-hidden">
      <div v-if="loading && list.length === 0" class="divide-y divide-[var(--mx-border-subtle)] p-4">
        <div v-for="i in 4" :key="i" class="flex h-[46px] items-center gap-4">
          <div class="ui-skeleton h-4 w-32" />
          <div class="ui-skeleton h-4 w-24" />
          <div class="ui-skeleton h-4 w-20" />
          <div class="ui-skeleton ml-auto h-6 w-24" />
        </div>
      </div>

      <UiEmpty v-else-if="list.length === 0" title="暂无卡种" description="为当前应用创建时长卡、永久卡或点卡模板">
        <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-primary" @click="openCreate">
          <Plus class="h-3.5 w-3.5" /> 新建卡种
        </button>
      </UiEmpty>

      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>名称</th>
              <th>时长 / 点数</th>
              <th>代理基准价</th>
              <th>设备上限</th>
              <th>周期免费解绑</th>
              <th>前缀</th>
              <th>状态</th>
              <th class="ui-sticky-col text-right">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="ct in list" :key="ct.id">
              <td class="whitespace-nowrap font-medium text-[var(--mx-ink)]">{{ ct.name }}</td>
              <td class="whitespace-nowrap font-mono text-xs">
                <span>{{ fmtDuration(ct.duration_seconds) }}</span>
                <span v-if="ct.points > 0" class="ml-1.5 text-[var(--mx-accent)]">+ {{ ct.points }}点</span>
              </td>
              <td class="whitespace-nowrap font-mono text-xs">{{ fmtYuan(ct.price) }}</td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ ct.max_devices }} 台</td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">
                {{ ct.free_unbinds > 0 ? `${ct.free_unbinds}次 / ${ct.free_unbind_period_days}天` : '无' }}
              </td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-muted)]">{{ ct.prefix || '—' }}</td>
              <td class="whitespace-nowrap">
                <div class="inline-flex items-center gap-1.5">
                  <UiBadge :tone="ct.enabled ? 'emerald' : 'zinc'">{{ ct.enabled ? '启用' : '停用' }}</UiBadge>
                  <UiBadge v-if="ct.agent_allowed" tone="cobalt">代理可制</UiBadge>
                </div>
              </td>
              <td class="ui-sticky-col whitespace-nowrap text-right">
                <div v-if="store.canWrite" class="inline-flex items-center justify-end gap-1">
                  <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm" @click="openEdit(ct)">
                    <Pencil class="h-3.5 w-3.5" /> 编辑
                  </button>
                  <button
                    type="button"
                    class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]"
                    title="删除卡种"
                    @click="remove(ct)"
                  >
                    <Trash2 class="h-3.5 w-3.5" />
                  </button>
                </div>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </div>

    <UiModal :open="modalOpen" :title="editingId ? '编辑卡种' : '新建卡种'" size="md" @close="modalOpen = false">
      <div class="grid gap-4 sm:grid-cols-2">
        <div class="sm:col-span-2">
          <label class="ui-label">卡种名称</label>
          <input v-model="form.name" class="ui-input" placeholder="如：月卡 / 100点卡" />
        </div>
        <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3 sm:col-span-2">
          <UiSwitch v-model="form.is_permanent" label="永久卡 / 纯点卡" description="不按时长到期，适合永久授权或纯按次点卡" />
        </div>
        <div v-if="!form.is_permanent">
          <label class="ui-label">有效时长（小时，720=30天）</label>
          <input v-model.number="form.duration_hours" type="number" min="0.1" step="1" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">附带点数（0 表示非点卡）</label>
          <input v-model.number="form.points" type="number" min="0" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">代理拿货基准价（元）</label>
          <input v-model.number="form.price_yuan" type="number" min="0" step="0.01" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">最大同时绑定设备数</label>
          <input v-model.number="form.max_devices" type="number" min="1" max="100" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">周期免费解绑次数</label>
          <input v-model.number="form.free_unbinds" type="number" min="0" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">免费解绑周期（天）</label>
          <input v-model.number="form.free_unbind_period_days" type="number" min="0" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">卡密前缀（可选）</label>
          <input v-model="form.prefix" class="ui-input font-mono uppercase" placeholder="如 VIP" />
        </div>
        <div>
          <label class="ui-label">排序值（小靠前）</label>
          <input v-model.number="form.sort" type="number" class="ui-input font-mono" />
        </div>
        <div class="flex flex-wrap items-center gap-6 pt-1 sm:col-span-2">
          <UiSwitch v-model="form.enabled" label="启用此卡种" />
          <UiSwitch v-model="form.agent_allowed" label="允许代理商制卡" />
        </div>
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="modalOpen = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="save">保存规则</button>
      </template>
    </UiModal>
  </div>
</template>

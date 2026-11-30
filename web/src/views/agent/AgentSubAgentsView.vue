<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import { Plus, Send } from 'lucide-vue-next';
import { agentApi } from '@/lib/http';
import { fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
import UiEmpty from '@/ui/UiEmpty.vue';

const store = useAppStore();
const subs = ref<any[]>([]);
const myCardTypes = ref<any[]>([]);

const createOpen = ref(false);
const form = reactive({
  username: '',
  password: '',
  nickname: '',
  balance_yuan: 0,
  permMap: {} as Record<number, { enabled: boolean; price_yuan: number; min_yuan: number }>,
});

const transferTarget = ref<any | null>(null);
const transferYuan = ref(50);

async function load() {
  const [s, cts] = await Promise.all([
    agentApi.get<{ items: any[] }>('/sub-agents?pageSize=100'),
    agentApi.get<any[]>('/card-types'),
  ]);
  subs.value = s.items;
  myCardTypes.value = cts;
}
onMounted(load);

function openCreate() {
  const pm: Record<number, { enabled: boolean; price_yuan: number; min_yuan: number }> = {};
  for (const ct of myCardTypes.value) {
    const min = ct.effective_price / 100;
    pm[ct.card_type_id] = { enabled: false, price_yuan: min, min_yuan: min };
  }
  Object.assign(form, { username: '', password: '', nickname: '', balance_yuan: 0, permMap: pm });
  createOpen.value = true;
}

async function createSub() {
  const perms = Object.entries(form.permMap)
    .filter(([, v]) => v.enabled)
    .map(([id, v]) => ({ card_type_id: Number(id), price: Math.round(v.price_yuan * 100) }));
  try {
    await agentApi.post('/sub-agents', {
      username: form.username.trim(),
      password: form.password,
      nickname: form.nickname,
      balance: Math.max(0, Math.round(form.balance_yuan * 100)),
      perms,
    });
    notify.success('下级代理创建成功');
    createOpen.value = false;
    await Promise.all([load(), store.loadAgentSession()]);
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function doTransfer() {
  if (!transferTarget.value) return;
  try {
    const res = await agentApi.post<{ balance: number }>(`/sub-agents/${transferTarget.value.id}/transfer`, {
      amount: Math.round(transferYuan.value * 100),
    });
    if (store.agent) store.agent.balance = res.balance;
    notify.success('余额划转成功');
    transferTarget.value = null;
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}
</script>

<template>
  <div class="space-y-4">
    <div class="flex items-center justify-between">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">下级代理</h1>
        <p class="text-xs text-zinc-500">下级拿货价自动防倒挂（不得低于您的拿货价），余额支持 1:1 划转</p>
      </div>
      <button class="ui-btn ui-btn-primary text-xs" @click="openCreate"><Plus class="h-3.5 w-3.5" /> 开设下级代理</button>
    </div>

    <div class="ui-card overflow-hidden">
      <UiEmpty v-if="subs.length === 0" title="还没有直属下级代理" />
      <table v-else class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="px-4 py-2.5 font-medium">代理账号</th>
            <th class="px-3 py-2.5 font-medium">当前余额</th>
            <th class="px-3 py-2.5 font-medium">卡密数</th>
            <th class="px-3 py-2.5 font-medium">状态</th>
            <th class="px-4 py-2.5 text-right font-medium">操作</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="s in subs" :key="s.id">
            <td class="px-4 py-3 font-medium">{{ s.username }} <span class="text-zinc-400">{{ s.nickname }}</span></td>
            <td class="px-3 py-3 font-mono font-semibold text-emerald-600">{{ fmtYuan(s.balance) }}</td>
            <td class="px-3 py-3 font-mono">{{ s.card_count }}</td>
            <td class="px-3 py-3"><UiBadge :tone="s.status === 'enabled' ? 'emerald' : 'rose'">{{ s.status === 'enabled' ? '正常' : '冻结' }}</UiBadge></td>
            <td class="px-4 py-3 text-right">
              <button class="ui-btn ui-btn-secondary !px-2.5 !py-1 text-xs" @click="transferTarget = s; transferYuan = 50">
                <Send class="h-3 w-3" /> 划转余额
              </button>
            </td>
          </tr>
        </tbody>
      </table>
    </div>

    <UiModal :open="createOpen" title="开设下级代理" size="lg" @close="createOpen = false">
      <div class="space-y-4">
        <div class="grid gap-3 sm:grid-cols-2">
          <div><label class="mb-1 block text-xs text-zinc-500">用户名</label><input v-model="form.username" class="ui-input font-mono" /></div>
          <div><label class="mb-1 block text-xs text-zinc-500">密码（至少 6 位）</label><input v-model="form.password" type="password" class="ui-input" /></div>
          <div><label class="mb-1 block text-xs text-zinc-500">昵称</label><input v-model="form.nickname" class="ui-input" /></div>
          <div><label class="mb-1 block text-xs text-zinc-500">初始划转余额（元，从您的余额扣除）</label><input v-model.number="form.balance_yuan" type="number" min="0" step="0.01" class="ui-input font-mono" /></div>
        </div>
        <div>
          <p class="mb-2 text-xs font-semibold">分配卡种与下级拿货价（不得低于您的拿货价）</p>
          <div class="space-y-1.5 rounded-lg border border-zinc-200 p-2.5 text-xs dark:border-zinc-800">
            <div v-for="ct in myCardTypes" :key="ct.card_type_id" class="flex items-center justify-between gap-2">
              <label class="flex cursor-pointer items-center gap-2">
                <input v-model="form.permMap[ct.card_type_id]!.enabled" type="checkbox" class="accent-zinc-900 dark:accent-zinc-100" />
                <span>[{{ ct.app_name }}] {{ ct.name }}</span>
                <span class="text-zinc-400">(我的底价 {{ fmtYuan(ct.effective_price) }})</span>
              </label>
              <input
                v-if="form.permMap[ct.card_type_id]?.enabled"
                v-model.number="form.permMap[ct.card_type_id]!.price_yuan"
                type="number"
                :min="form.permMap[ct.card_type_id]!.min_yuan"
                step="0.01"
                class="ui-input !w-28 !py-1 font-mono text-xs"
              />
            </div>
          </div>
        </div>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="createOpen = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="createSub">创建下级</button>
      </template>
    </UiModal>

    <UiModal :open="!!transferTarget" :title="`划转余额给 ${transferTarget?.username}`" size="sm" @close="transferTarget = null">
      <div>
        <label class="mb-1 block text-xs text-zinc-500">划转金额（元，1:1 从您的余额划扣）</label>
        <input v-model.number="transferYuan" type="number" min="0.01" step="0.01" class="ui-input font-mono" />
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="transferTarget = null">取消</button>
        <button class="ui-btn ui-btn-primary" @click="doTransfer">确认划转</button>
      </template>
    </UiModal>
  </div>
</template>

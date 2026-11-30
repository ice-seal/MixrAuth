<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import { Plus, Wallet, Pencil, Trash2 } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { AGENT_CAP_LABELS, fmtTime, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';
import UiEmpty from '@/ui/UiEmpty.vue';
import UiPagination from '@/ui/UiPagination.vue';

const store = useAppStore();
const tab = ref<'agents' | 'ledger' | 'notices'>('agents');

const agents = ref<any[]>([]);
const agentTotal = ref(0);
const agentPage = ref(1);
const allCardTypes = ref<Array<{ id: number; app_id: string; name: string; price: number }>>([]);

const ledger = ref<any[]>([]);
const ledgerTotal = ref(0);
const ledgerPage = ref(1);

const notices = ref<any[]>([]);

async function loadAllCardTypes() {
  const res: any[] = [];
  for (const a of store.apps) {
    const cts = await adminApi.get<any[]>(`/apps/${encodeURIComponent(a.app_id)}/card-types`);
    for (const ct of cts) if (ct.agent_allowed && ct.enabled) res.push(ct);
  }
  allCardTypes.value = res;
}

async function loadAgents() {
  const r = await adminApi.get<{ total: number; items: any[] }>(`/agents?page=${agentPage.value}&pageSize=20`);
  agents.value = r.items;
  agentTotal.value = r.total;
}

async function loadLedger() {
  const r = await adminApi.get<{ total: number; items: any[] }>(`/agent-balance-logs?page=${ledgerPage.value}&pageSize=20`);
  ledger.value = r.items;
  ledgerTotal.value = r.total;
}

async function loadNotices() {
  notices.value = await adminApi.get('/agent-notices');
}

onMounted(async () => {
  await Promise.all([loadAllCardTypes(), loadAgents(), loadLedger(), loadNotices()]);
});

// 创建/编辑代理
const modalOpen = ref(false);
const editingId = ref<number | null>(null);
const agForm = reactive({
  username: '',
  password: '',
  nickname: '',
  balance_yuan: 0,
  max_sub_agents: 3,
  status: 'enabled' as 'enabled' | 'frozen',
  note: '',
  caps: ['unbind', 'sub_agent'] as string[],
  permMap: {} as Record<number, { enabled: boolean; price_yuan: number }>,
});

function openCreate() {
  editingId.value = null;
  const pm: Record<number, { enabled: boolean; price_yuan: number }> = {};
  for (const ct of allCardTypes.value) pm[ct.id] = { enabled: false, price_yuan: ct.price / 100 };
  Object.assign(agForm, {
    username: '',
    password: '',
    nickname: '',
    balance_yuan: 0,
    max_sub_agents: 3,
    status: 'enabled',
    note: '',
    caps: ['unbind', 'sub_agent'],
    permMap: pm,
  });
  modalOpen.value = true;
}

function openEdit(ag: any) {
  editingId.value = ag.id;
  const existing = new Map<number, number>(ag.perms.map((p: any) => [p.card_type_id, p.effective_price]));
  const pm: Record<number, { enabled: boolean; price_yuan: number }> = {};
  for (const ct of allCardTypes.value) {
    const p = existing.get(ct.id);
    pm[ct.id] = { enabled: p !== undefined, price_yuan: (p !== undefined ? p : ct.price) / 100 };
  }
  Object.assign(agForm, {
    username: ag.username,
    password: '',
    nickname: ag.nickname,
    balance_yuan: 0,
    max_sub_agents: ag.max_sub_agents,
    status: ag.status,
    note: ag.note,
    caps: [...ag.caps],
    permMap: pm,
  });
  modalOpen.value = true;
}

async function saveAgent() {
  const perms = Object.entries(agForm.permMap)
    .filter(([, v]) => v.enabled)
    .map(([id, v]) => ({ card_type_id: Number(id), price: Math.max(0, Math.round(v.price_yuan * 100)) }));
  try {
    if (editingId.value) {
      await adminApi.put(`/agents/${editingId.value}`, {
        nickname: agForm.nickname,
        ...(agForm.password ? { password: agForm.password } : {}),
        status: agForm.status,
        max_sub_agents: agForm.max_sub_agents,
        note: agForm.note,
        caps: agForm.caps,
        perms,
      });
      notify.success('代理信息已更新');
    } else {
      await adminApi.post('/agents', {
        username: agForm.username.trim(),
        password: agForm.password,
        nickname: agForm.nickname,
        balance: Math.max(0, Math.round(agForm.balance_yuan * 100)),
        max_sub_agents: agForm.max_sub_agents,
        note: agForm.note,
        caps: agForm.caps,
        perms,
      });
      notify.success('代理创建成功');
    }
    modalOpen.value = false;
    await Promise.all([loadAgents(), loadLedger()]);
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function removeAgent(ag: any) {
  if (!(await confirmAction({ title: `删除代理「${ag.username}」`, message: '删除后该代理无法登录，已生成的卡密保持不受影响。', danger: true }))) return;
  try {
    await adminApi.del(`/agents/${ag.id}`);
    notify.success('代理已删除');
    await loadAgents();
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 充值/扣款弹窗
const balAgent = ref<any | null>(null);
const balYuan = ref(100);
const balNote = ref('');

async function submitBalance() {
  if (!balAgent.value) return;
  try {
    await adminApi.post(`/agents/${balAgent.value.id}/balance`, {
      delta: Math.round(balYuan.value * 100),
      note: balNote.value.trim(),
    });
    notify.success('余额已变动');
    balAgent.value = null;
    balNote.value = '';
    await Promise.all([loadAgents(), loadLedger()]);
  } catch (e: any) {
    notify.error(e.message);
  }
}

// 代理公告
const noticeModal = ref(false);
const noticeForm = reactive({ title: '', content: '', type: 'info' as 'info' | 'warning' | 'popup', enabled: true });

async function saveNotice() {
  try {
    await adminApi.post('/agent-notices', noticeForm);
    notify.success('代理公告已发布');
    noticeModal.value = false;
    Object.assign(noticeForm, { title: '', content: '', type: 'info', enabled: true });
    await loadNotices();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delNotice(id: number) {
  await adminApi.del(`/agent-notices/${id}`);
  await loadNotices();
}
</script>

<template>
  <div class="space-y-4">
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">代理分销</h1>
        <p class="text-xs text-zinc-500">支持多级代理树、防价格倒挂校验、1:1 余额划转与代理独立后台</p>
      </div>
      <div class="flex items-center gap-2">
        <div class="flex items-center gap-1 rounded-lg border border-zinc-200 bg-white p-1 text-xs dark:border-zinc-800 dark:bg-zinc-900">
          <button
            v-for="t in [
              { id: 'agents', label: `代理列表 (${agentTotal})` },
              { id: 'ledger', label: '余额流水' },
              { id: 'notices', label: `代理公告 (${notices.length})` },
            ]"
            :key="t.id"
            class="rounded-md px-3 py-1 font-medium cursor-pointer"
            :class="tab === t.id ? 'bg-zinc-900 text-white dark:bg-zinc-100 dark:text-zinc-900' : 'text-zinc-500'"
            @click="tab = t.id as any"
          >
            {{ t.label }}
          </button>
        </div>
        <button v-if="store.canWrite && tab === 'agents'" class="ui-btn ui-btn-primary text-xs" @click="openCreate">
          <Plus class="h-3.5 w-3.5" /> 新增代理
        </button>
        <button v-if="store.canWrite && tab === 'notices'" class="ui-btn ui-btn-primary text-xs" @click="noticeModal = true">
          <Plus class="h-3.5 w-3.5" /> 发布公告
        </button>
      </div>
    </div>

    <!-- 代理列表 -->
    <div v-if="tab === 'agents'" class="ui-card overflow-hidden">
      <UiEmpty v-if="agents.length === 0" title="暂无代理商" description="创建代理后，代理可从 /agent/login 独立登录制卡" />
      <div v-else class="overflow-x-auto">
        <table class="w-full text-left text-xs">
          <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
            <tr>
              <th class="px-4 py-2.5 font-medium">代理账号</th>
              <th class="px-3 py-2.5 font-medium">层级 / 上级</th>
              <th class="px-3 py-2.5 font-medium">余额</th>
              <th class="px-3 py-2.5 font-medium">授权卡种 / 制卡</th>
              <th class="px-3 py-2.5 font-medium">状态</th>
              <th class="px-4 py-2.5 text-right font-medium">操作</th>
            </tr>
          </thead>
          <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
            <tr v-for="ag in agents" :key="ag.id">
              <td class="px-4 py-2.5">
                <p class="font-medium">{{ ag.username }} <span v-if="ag.nickname" class="text-zinc-400">({{ ag.nickname }})</span></p>
                <p class="text-[11px] text-zinc-400">{{ ag.note || fmtTime(ag.created_at) }}</p>
              </td>
              <td class="px-3 py-2.5 font-mono">L{{ ag.level }} <span class="text-zinc-400">{{ ag.parent_username ? `← ${ag.parent_username}` : '(直属)' }}</span></td>
              <td class="px-3 py-2.5 font-mono font-semibold text-emerald-600 dark:text-emerald-400">{{ fmtYuan(ag.balance) }}</td>
              <td class="px-3 py-2.5 font-mono">{{ ag.perms.length }} 种 · {{ ag.card_count }} 张</td>
              <td class="px-3 py-2.5"><UiBadge :tone="ag.status === 'enabled' ? 'emerald' : 'rose'">{{ ag.status === 'enabled' ? '正常' : '冻结' }}</UiBadge></td>
              <td class="px-4 py-2.5 text-right">
                <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-xs" @click="balAgent = ag; balYuan = 100">
                  <Wallet class="h-3.5 w-3.5" /> 充扣
                </button>
                <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1" @click="openEdit(ag)"><Pencil class="h-3.5 w-3.5" /></button>
                <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-rose-500" @click="removeAgent(ag)"><Trash2 class="h-3.5 w-3.5" /></button>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="agentPage" :page-size="20" :total="agentTotal" @change="(p) => { agentPage = p; loadAgents(); }" />
    </div>

    <!-- 余额流水 -->
    <div v-else-if="tab === 'ledger'" class="ui-card overflow-hidden">
      <UiEmpty v-if="ledger.length === 0" title="暂无余额流水" />
      <table v-else class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="px-4 py-2.5 font-medium">时间</th>
            <th class="px-3 py-2.5 font-medium">代理</th>
            <th class="px-3 py-2.5 font-medium">变动金额</th>
            <th class="px-3 py-2.5 font-medium">变动后余额</th>
            <th class="px-3 py-2.5 font-medium">原因 / 备注</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="l in ledger" :key="l.id">
            <td class="px-4 py-2.5 font-mono text-zinc-400">{{ fmtTime(l.created_at) }}</td>
            <td class="px-3 py-2.5 font-medium">{{ l.username }}</td>
            <td class="px-3 py-2.5 font-mono font-semibold" :class="l.delta >= 0 ? 'text-emerald-600' : 'text-rose-600'">
              {{ l.delta >= 0 ? '+' : '' }}{{ fmtYuan(l.delta) }}
            </td>
            <td class="px-3 py-2.5 font-mono">{{ fmtYuan(l.balance_after) }}</td>
            <td class="px-3 py-2.5 text-zinc-500">{{ l.note || l.reason }}</td>
          </tr>
        </tbody>
      </table>
      <UiPagination :page="ledgerPage" :page-size="20" :total="ledgerTotal" @change="(p) => { ledgerPage = p; loadLedger(); }" />
    </div>

    <!-- 代理公告 -->
    <div v-else class="ui-card divide-y divide-zinc-100 overflow-hidden dark:divide-zinc-800/70">
      <UiEmpty v-if="notices.length === 0" title="暂无代理公告" />
      <div v-for="n in notices" :key="n.id" class="flex items-start justify-between px-5 py-3.5 text-xs">
        <div>
          <p class="text-sm font-semibold">{{ n.title }}</p>
          <p class="mt-1 whitespace-pre-line text-zinc-500">{{ n.content }}</p>
        </div>
        <button v-if="store.canWrite" class="text-rose-500 cursor-pointer" @click="delNotice(n.id)"><Trash2 class="h-3.5 w-3.5" /></button>
      </div>
    </div>

    <!-- 创建/编辑代理弹窗 -->
    <UiModal :open="modalOpen" :title="editingId ? `编辑代理 · ${agForm.username}` : '新增一级代理'" size="lg" @close="modalOpen = false">
      <div class="space-y-4">
        <div class="grid gap-3 sm:grid-cols-2">
          <div>
            <label class="mb-1 block text-xs text-zinc-500">代理用户名</label>
            <input v-model="agForm.username" class="ui-input font-mono" :disabled="!!editingId" />
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">{{ editingId ? '重置密码（留空不改）' : '登录密码' }}</label>
            <input v-model="agForm.password" type="password" class="ui-input" />
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">昵称</label>
            <input v-model="agForm.nickname" class="ui-input" />
          </div>
          <div v-if="!editingId">
            <label class="mb-1 block text-xs text-zinc-500">初始余额（元）</label>
            <input v-model.number="agForm.balance_yuan" type="number" min="0" step="0.01" class="ui-input font-mono" />
          </div>
          <div v-else>
            <label class="mb-1 block text-xs text-zinc-500">状态</label>
            <select v-model="agForm.status" class="ui-input">
              <option value="enabled">正常</option>
              <option value="frozen">冻结</option>
            </select>
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">最多发展下级代理数</label>
            <input v-model.number="agForm.max_sub_agents" type="number" min="0" class="ui-input font-mono" />
          </div>
          <div>
            <label class="mb-1 block text-xs text-zinc-500">备注</label>
            <input v-model="agForm.note" class="ui-input" />
          </div>
        </div>

        <div>
          <p class="mb-2 text-xs font-semibold text-zinc-600 dark:text-zinc-300">代理能力权限</p>
          <div class="flex flex-wrap gap-3 text-xs">
            <label v-for="(label, key) in AGENT_CAP_LABELS" :key="key" class="flex cursor-pointer items-center gap-1.5">
              <input v-model="agForm.caps" type="checkbox" :value="key" class="accent-zinc-900 dark:accent-zinc-100" />
              {{ label }}
            </label>
          </div>
        </div>

        <div>
          <p class="mb-2 text-xs font-semibold text-zinc-600 dark:text-zinc-300">授权卡种与拿货价（元）</p>
          <div class="max-h-48 space-y-1.5 overflow-y-auto rounded-lg border border-zinc-200 p-2.5 text-xs dark:border-zinc-800">
            <div v-for="ct in allCardTypes" :key="ct.id" class="flex items-center justify-between gap-3">
              <label class="flex cursor-pointer items-center gap-2">
                <input v-model="agForm.permMap[ct.id]!.enabled" type="checkbox" class="accent-zinc-900 dark:accent-zinc-100" />
                <span class="font-mono text-zinc-400">[{{ ct.app_id }}]</span>
                <span>{{ ct.name }}</span>
              </label>
              <input
                v-if="agForm.permMap[ct.id]?.enabled"
                v-model.number="agForm.permMap[ct.id]!.price_yuan"
                type="number"
                min="0"
                step="0.01"
                class="ui-input !w-28 !py-1 font-mono text-xs"
              />
            </div>
          </div>
        </div>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="modalOpen = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="saveAgent">保存</button>
      </template>
    </UiModal>

    <!-- 余额充扣弹窗 -->
    <UiModal :open="!!balAgent" :title="`代理余额调整 · ${balAgent?.username}`" size="sm" @close="balAgent = null">
      <div class="space-y-3">
        <div>
          <label class="mb-1 block text-xs text-zinc-500">变动金额（元，正数充值 / 负数扣款）</label>
          <input v-model.number="balYuan" type="number" step="0.01" class="ui-input font-mono" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">备注</label>
          <input v-model="balNote" class="ui-input text-xs" placeholder="如：微信转账充值" />
        </div>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="balAgent = null">取消</button>
        <button class="ui-btn ui-btn-primary" @click="submitBalance">确认调整</button>
      </template>
    </UiModal>

    <!-- 发布代理公告弹窗 -->
    <UiModal :open="noticeModal" title="发布代理公告" size="md" @close="noticeModal = false">
      <div class="space-y-3">
        <input v-model="noticeForm.title" class="ui-input" placeholder="公告标题" />
        <textarea v-model="noticeForm.content" rows="4" class="ui-input text-xs" placeholder="公告正文" />
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="noticeModal = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="saveNotice">发布</button>
      </template>
    </UiModal>
  </div>
</template>

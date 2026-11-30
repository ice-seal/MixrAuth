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
  notify.success('公告已删除');
  await loadNotices();
}
</script>

<template>
  <div class="space-y-5">
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">代理分销</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">多级代理树、防价格倒挂校验、1:1 余额划转与代理独立工作台</p>
      </div>
      <div class="flex items-center gap-2">
        <button v-if="store.canWrite && tab === 'agents'" type="button" class="ui-btn ui-btn-primary" @click="openCreate">
          <Plus class="h-3.5 w-3.5" /> 新增代理
        </button>
        <button v-if="store.canWrite && tab === 'notices'" type="button" class="ui-btn ui-btn-primary" @click="noticeModal = true">
          <Plus class="h-3.5 w-3.5" /> 发布公告
        </button>
      </div>
    </div>

    <div class="ui-tabs">
      <button
        v-for="t in [
          { id: 'agents', label: '代理列表', count: agentTotal },
          { id: 'ledger', label: '余额流水', count: ledgerTotal },
          { id: 'notices', label: '代理公告', count: notices.length },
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

    <!-- 1. 代理列表 -->
    <section v-if="tab === 'agents'" class="ui-card overflow-hidden">
      <UiEmpty v-if="agents.length === 0" title="暂无代理商" description="创建代理后，代理可从 /agent/login 独立登录制卡" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>代理账号</th>
              <th>层级 / 上级</th>
              <th>可用余额</th>
              <th>授权卡种 / 制卡</th>
              <th>状态</th>
              <th class="ui-sticky-col text-right">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="ag in agents" :key="ag.id">
              <td class="whitespace-nowrap">
                <p class="font-medium text-[var(--mx-ink)]">
                  {{ ag.username }}
                  <span v-if="ag.nickname" class="ml-1 text-xs font-normal text-[var(--mx-ink-muted)]">({{ ag.nickname }})</span>
                </p>
                <p class="mt-0.5 text-[11px] text-[var(--mx-ink-muted)]">{{ ag.note || fmtTime(ag.created_at) }}</p>
              </td>
              <td class="whitespace-nowrap font-mono text-xs">
                <span>L{{ ag.level }}</span>
                <span class="ml-1.5 text-[var(--mx-ink-muted)]">{{ ag.parent_username ? `← ${ag.parent_username}` : '(直属)' }}</span>
              </td>
              <td class="whitespace-nowrap font-mono text-xs font-semibold text-[#15803D] dark:text-[#34D399]">
                {{ fmtYuan(ag.balance) }}
              </td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">
                {{ ag.perms.length }} 种 · {{ ag.card_count }} 张
              </td>
              <td class="whitespace-nowrap">
                <UiBadge :tone="ag.status === 'enabled' ? 'emerald' : 'rose'">{{ ag.status === 'enabled' ? '正常' : '冻结' }}</UiBadge>
              </td>
              <td class="ui-sticky-col whitespace-nowrap text-right">
                <div v-if="store.canWrite" class="inline-flex items-center gap-1">
                  <button type="button" class="ui-btn ui-btn-secondary ui-btn-sm" @click="balAgent = ag; balYuan = 100">
                    <Wallet class="h-3.5 w-3.5" /> 充扣
                  </button>
                  <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm" @click="openEdit(ag)">
                    <Pencil class="h-3.5 w-3.5" /> 编辑
                  </button>
                  <button type="button" class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]" @click="removeAgent(ag)">
                    <Trash2 class="h-3.5 w-3.5" />
                  </button>
                </div>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="agentPage" :page-size="20" :total="agentTotal" @change="(p) => { agentPage = p; loadAgents(); }" />
    </section>

    <!-- 2. 余额流水 -->
    <section v-else-if="tab === 'ledger'" class="ui-card overflow-hidden">
      <UiEmpty v-if="ledger.length === 0" title="暂无余额流水" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>时间</th>
              <th>代理</th>
              <th>变动金额</th>
              <th>变动后余额</th>
              <th>原因 / 备注</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="l in ledger" :key="l.id">
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-muted)]">{{ fmtTime(l.created_at) }}</td>
              <td class="whitespace-nowrap text-xs font-medium">{{ l.username }}</td>
              <td
                class="whitespace-nowrap font-mono text-xs font-semibold"
                :class="l.delta >= 0 ? 'text-[#15803D] dark:text-[#34D399]' : 'text-[#BE123C] dark:text-[#FB7185]'"
              >
                {{ l.delta >= 0 ? '+' : '' }}{{ fmtYuan(l.delta) }}
              </td>
              <td class="whitespace-nowrap font-mono text-xs">{{ fmtYuan(l.balance_after) }}</td>
              <td class="max-w-md truncate text-xs text-[var(--mx-ink-secondary)]">{{ l.note || l.reason }}</td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="ledgerPage" :page-size="20" :total="ledgerTotal" @change="(p) => { ledgerPage = p; loadLedger(); }" />
    </section>

    <!-- 3. 代理公告 -->
    <section v-else class="ui-card divide-y divide-[var(--mx-border-subtle)] overflow-hidden">
      <UiEmpty v-if="notices.length === 0" title="暂无代理公告" />
      <div v-for="n in notices" :key="n.id" class="flex items-start justify-between gap-4 px-5 py-4">
        <div class="min-w-0 flex-1">
          <p class="text-[14px] font-semibold text-[var(--mx-ink)]">{{ n.title }}</p>
          <p class="mt-1 whitespace-pre-line text-xs leading-relaxed text-[var(--mx-ink-secondary)]">{{ n.content }}</p>
          <p v-if="n.created_at" class="mt-1.5 font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ fmtTime(n.created_at) }}</p>
        </div>
        <button
          v-if="store.canWrite"
          type="button"
          class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]"
          @click="delNotice(n.id)"
        >
          <Trash2 class="h-3.5 w-3.5" />
        </button>
      </div>
    </section>

    <!-- 创建/编辑代理弹窗（720px） -->
    <UiModal :open="modalOpen" :title="editingId ? `编辑代理 · ${agForm.username}` : '新增一级代理'" size="lg" @close="modalOpen = false">
      <div class="space-y-4">
        <div class="grid gap-3.5 sm:grid-cols-2">
          <div>
            <label class="ui-label">代理用户名</label>
            <input v-model="agForm.username" class="ui-input font-mono" :disabled="!!editingId" />
          </div>
          <div>
            <label class="ui-label">{{ editingId ? '重置密码（留空不改）' : '登录密码' }}</label>
            <input v-model="agForm.password" type="password" class="ui-input" />
          </div>
          <div>
            <label class="ui-label">昵称</label>
            <input v-model="agForm.nickname" class="ui-input" />
          </div>
          <div v-if="!editingId">
            <label class="ui-label">初始余额（元）</label>
            <input v-model.number="agForm.balance_yuan" type="number" min="0" step="0.01" class="ui-input font-mono" />
          </div>
          <div v-else>
            <label class="ui-label">账号状态</label>
            <select v-model="agForm.status" class="ui-input">
              <option value="enabled">正常</option>
              <option value="frozen">冻结</option>
            </select>
          </div>
          <div>
            <label class="ui-label">最多发展下级代理数</label>
            <input v-model.number="agForm.max_sub_agents" type="number" min="0" class="ui-input font-mono" />
          </div>
          <div>
            <label class="ui-label">备注</label>
            <input v-model="agForm.note" class="ui-input" />
          </div>
        </div>

        <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3.5">
          <p class="mb-2.5 text-xs font-semibold text-[var(--mx-ink)]">代理能力权限</p>
          <div class="grid grid-cols-2 gap-2.5 text-xs sm:grid-cols-3">
            <label v-for="(label, key) in AGENT_CAP_LABELS" :key="key" class="flex cursor-pointer items-center gap-2 text-[var(--mx-ink-secondary)]">
              <input v-model="agForm.caps" type="checkbox" :value="key" class="ui-checkbox" />
              <span>{{ label }}</span>
            </label>
          </div>
        </div>

        <div>
          <p class="ui-label">授权卡种与拿货价（元）</p>
          <div class="max-h-52 divide-y divide-[var(--mx-border-subtle)] overflow-y-auto rounded-[8px] border border-[var(--mx-border)]">
            <div v-for="ct in allCardTypes" :key="ct.id" class="flex items-center justify-between gap-3 px-3 py-2 text-xs">
              <label class="flex cursor-pointer items-center gap-2">
                <input v-model="agForm.permMap[ct.id]!.enabled" type="checkbox" class="ui-checkbox" />
                <span class="rounded bg-[var(--mx-rail)] px-1.5 py-0.5 font-mono text-[11px] text-[var(--mx-ink-muted)]">{{ ct.app_id }}</span>
                <span class="font-medium text-[var(--mx-ink)]">{{ ct.name }}</span>
              </label>
              <input
                v-if="agForm.permMap[ct.id]?.enabled"
                v-model.number="agForm.permMap[ct.id]!.price_yuan"
                type="number"
                min="0"
                step="0.01"
                class="ui-input !h-[28px] !w-28 font-mono text-xs"
              />
            </div>
            <div v-if="allCardTypes.length === 0" class="py-5 text-center text-xs text-[var(--mx-ink-muted)]">暂无允许代理制卡的卡种</div>
          </div>
        </div>
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="modalOpen = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="saveAgent">保存代理</button>
      </template>
    </UiModal>

    <!-- 余额充扣弹窗（420px） -->
    <UiModal :open="!!balAgent" :title="`代理余额调整 · ${balAgent?.username}`" size="sm" @close="balAgent = null">
      <div class="space-y-4">
        <div>
          <label class="ui-label">变动金额（元，正数充值 / 负数扣款）</label>
          <input v-model.number="balYuan" type="number" step="0.01" class="ui-input font-mono" />
        </div>
        <div>
          <label class="ui-label">备注说明</label>
          <input v-model="balNote" class="ui-input" placeholder="如：线下转账充值" />
        </div>
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="balAgent = null">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="submitBalance">确认调整</button>
      </template>
    </UiModal>

    <!-- 发布代理公告弹窗（540px） -->
    <UiModal :open="noticeModal" title="发布代理公告" size="md" @close="noticeModal = false">
      <div class="space-y-4">
        <div>
          <label class="ui-label">公告标题</label>
          <input v-model="noticeForm.title" class="ui-input" placeholder="简明标题" />
        </div>
        <div>
          <label class="ui-label">公告正文</label>
          <textarea v-model="noticeForm.content" rows="4" class="ui-input" placeholder="向全部代理工作台展示的公告内容…" />
        </div>
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="noticeModal = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="saveNotice">发布公告</button>
      </template>
    </UiModal>
  </div>
</template>

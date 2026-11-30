<script setup lang="ts">
import { onMounted, reactive, ref, watch } from 'vue';
import { Plus, Trash2, Download, RotateCcw } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiEmpty from '@/ui/UiEmpty.vue';
import UiPagination from '@/ui/UiPagination.vue';

const store = useAppStore();
const tab = ref<'risk' | 'trials' | 'blacklist' | 'logs'>('risk');

// 程序指纹 + 风控事件
const hashes = ref<any[]>([]);
const hashForm = reactive({ sha256: '', version: '', note: '' });
const risks = ref<any[]>([]);
const riskTotal = ref(0);

// 试用
const trials = ref<any[]>([]);
const trialTotal = ref(0);
const trialPage = ref(1);

// 黑白名单
const bl = ref<any[]>([]);
const blTotal = ref(0);
const blPage = ref(1);
const blForm = reactive({ list: 'black' as 'black' | 'white', type: 'ip' as 'ip' | 'hwid', value: '', note: '', global: true });

// 审计日志
const logs = ref<any[]>([]);
const logTotal = ref(0);
const logPage = ref(1);
const logQuery = ref('');

async function loadRisk() {
  if (!store.activeAppId) return;
  const [h, r] = await Promise.all([
    adminApi.get<any[]>(`/apps/${encodeURIComponent(store.activeAppId)}/hashes`),
    adminApi.get<{ total: number; items: any[] }>(`/risk-events?app_id=${encodeURIComponent(store.activeAppId)}&pageSize=30`),
  ]);
  hashes.value = h;
  risks.value = r.items;
  riskTotal.value = r.total;
}

async function addHash() {
  try {
    await adminApi.post(`/apps/${encodeURIComponent(store.activeAppId)}/hashes`, hashForm);
    notify.success('SHA-256 指纹已登记');
    Object.assign(hashForm, { sha256: '', version: '', note: '' });
    await loadRisk();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delHash(id: number) {
  await adminApi.del(`/hashes/${id}`);
  await loadRisk();
}

async function loadTrials() {
  if (!store.activeAppId) return;
  const r = await adminApi.get<{ total: number; items: any[] }>(
    `/apps/${encodeURIComponent(store.activeAppId)}/trials?page=${trialPage.value}&pageSize=20`,
  );
  trials.value = r.items;
  trialTotal.value = r.total;
}

async function resetTrial(id: number) {
  await adminApi.del(`/trials/${id}`);
  notify.success('已重置该设备试用资格');
  await loadTrials();
}

async function loadBl() {
  const r = await adminApi.get<{ total: number; items: any[] }>(`/blacklist?page=${blPage.value}&pageSize=20`);
  bl.value = r.items;
  blTotal.value = r.total;
}

async function addBl() {
  try {
    await adminApi.post('/blacklist', {
      app_id: blForm.global ? null : store.activeAppId,
      list: blForm.list,
      type: blForm.type,
      value: blForm.value.trim(),
      note: blForm.note.trim(),
    });
    notify.success('名单规则已添加');
    blForm.value = '';
    blForm.note = '';
    await loadBl();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function delBl(id: number) {
  await adminApi.del(`/blacklist/${id}`);
  await loadBl();
}

async function loadLogs() {
  const qs = new URLSearchParams({ page: String(logPage.value), pageSize: '25' });
  if (store.activeAppId) qs.set('app_id', store.activeAppId);
  if (logQuery.value.trim()) qs.set('q', logQuery.value.trim());
  const r = await adminApi.get<{ total: number; items: any[] }>(`/logs?${qs}`);
  logs.value = r.items;
  logTotal.value = r.total;
}

async function exportLogs() {
  const qs = store.activeAppId ? `?app_id=${encodeURIComponent(store.activeAppId)}` : '';
  await adminApi.download('GET', `/logs/export${qs}`, 'logs.csv');
}

async function loadAll() {
  await Promise.all([loadRisk(), loadTrials(), loadBl(), loadLogs()]);
}

watch(() => store.activeAppId, loadAll);
onMounted(loadAll);
</script>

<template>
  <div class="space-y-4">
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-lg font-semibold tracking-tight">安全风控</h1>
        <p class="text-xs text-zinc-500">程序 SHA-256 指纹校验、防篡改上报、免费试用、黑白名单与操作审计</p>
      </div>
      <div class="flex items-center gap-1 rounded-lg border border-zinc-200 bg-white p-1 text-xs dark:border-zinc-800 dark:bg-zinc-900">
        <button
          v-for="t in [
            { id: 'risk', label: `指纹与风控 (${riskTotal})` },
            { id: 'trials', label: `免费试用 (${trialTotal})` },
            { id: 'blacklist', label: `黑白名单 (${blTotal})` },
            { id: 'logs', label: '审计日志' },
          ]"
          :key="t.id"
          class="rounded-md px-3 py-1.5 font-medium transition cursor-pointer"
          :class="tab === t.id ? 'bg-zinc-900 text-white dark:bg-zinc-100 dark:text-zinc-900' : 'text-zinc-500 hover:text-zinc-900 dark:hover:text-zinc-100'"
          @click="tab = t.id as any"
        >
          {{ t.label }}
        </button>
      </div>
    </div>

    <!-- 1. 程序指纹与风控 -->
    <div v-if="tab === 'risk'" class="space-y-4">
      <div class="ui-card p-4 space-y-3">
        <h2 class="text-sm font-semibold">允许运行的客户端 SHA-256 白名单</h2>
        <div v-if="store.canWrite" class="flex flex-wrap gap-2">
          <input v-model="hashForm.sha256" class="ui-input flex-1 min-w-[260px] font-mono text-xs" placeholder="64 位 SHA-256 哈希" />
          <input v-model="hashForm.version" class="ui-input w-28 font-mono text-xs" placeholder="版本号" />
          <input v-model="hashForm.note" class="ui-input w-44 text-xs" placeholder="备注" />
          <button class="ui-btn ui-btn-primary text-xs" @click="addHash"><Plus class="h-3.5 w-3.5" /> 登记指纹</button>
        </div>
        <div class="divide-y divide-zinc-100 rounded-lg border border-zinc-100 dark:divide-zinc-800 dark:border-zinc-800">
          <div v-for="h in hashes" :key="h.id" class="flex items-center justify-between gap-2 px-3 py-2 text-xs">
            <div class="min-w-0">
              <span class="break-all font-mono">{{ h.sha256 }}</span>
              <span v-if="h.version" class="ml-2 text-zinc-400">v{{ h.version }}</span>
              <span v-if="h.note" class="ml-2 text-zinc-500">{{ h.note }}</span>
            </div>
            <button v-if="store.canWrite" class="text-rose-500 cursor-pointer" @click="delHash(h.id)"><Trash2 class="h-3.5 w-3.5" /></button>
          </div>
          <div v-if="hashes.length === 0" class="py-4 text-center text-xs text-zinc-400">暂未登记程序指纹（在「应用管理 → 设置」开启校验模式后生效）</div>
        </div>
      </div>

      <div class="ui-card overflow-hidden">
        <div class="border-b border-zinc-100 px-4 py-3 text-sm font-semibold dark:border-zinc-800/80">最近风险事件</div>
        <UiEmpty v-if="risks.length === 0" title="暂无风控异常记录" />
        <table v-else class="w-full text-left text-xs">
          <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
            <tr>
              <th class="px-4 py-2 font-medium">类型</th>
              <th class="px-3 py-2 font-medium">卡密</th>
              <th class="px-3 py-2 font-medium">IP</th>
              <th class="px-3 py-2 font-medium">详情</th>
              <th class="px-4 py-2 text-right font-medium">时间</th>
            </tr>
          </thead>
          <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
            <tr v-for="r in risks" :key="r.id">
              <td class="px-4 py-2.5"><UiBadge tone="rose">{{ r.action }}</UiBadge></td>
              <td class="px-3 py-2.5 font-mono">{{ r.card_key || '—' }}</td>
              <td class="px-3 py-2.5 font-mono">{{ r.ip || '—' }}</td>
              <td class="px-3 py-2.5 max-w-md truncate font-mono text-zinc-500">{{ r.detail }}</td>
              <td class="px-4 py-2.5 text-right font-mono text-zinc-400">{{ fmtTime(r.created_at) }}</td>
            </tr>
          </tbody>
        </table>
      </div>
    </div>

    <!-- 2. 免费试用 -->
    <div v-else-if="tab === 'trials'" class="ui-card overflow-hidden">
      <UiEmpty v-if="trials.length === 0" title="暂无试用记录" />
      <table v-else class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="px-4 py-2.5 font-medium">设备码 (HWID)</th>
            <th class="px-3 py-2.5 font-medium">到期时间</th>
            <th class="px-3 py-2.5 font-medium">最近 IP</th>
            <th class="px-3 py-2.5 font-medium">登录次数</th>
            <th class="px-4 py-2.5 text-right font-medium">操作</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="t in trials" :key="t.id">
            <td class="px-4 py-2.5 font-mono">{{ t.hwid }}</td>
            <td class="px-3 py-2.5 font-mono">{{ fmtTime(t.expire_at) }}</td>
            <td class="px-3 py-2.5 font-mono">{{ t.last_ip || '—' }}</td>
            <td class="px-3 py-2.5 font-mono">{{ t.login_count }}</td>
            <td class="px-4 py-2.5 text-right">
              <button v-if="store.canWrite" class="ui-btn ui-btn-ghost !px-2 !py-1 text-xs" @click="resetTrial(t.id)">
                <RotateCcw class="h-3.5 w-3.5" /> 重置
              </button>
            </td>
          </tr>
        </tbody>
      </table>
      <UiPagination :page="trialPage" :page-size="20" :total="trialTotal" @change="(p) => { trialPage = p; loadTrials(); }" />
    </div>

    <!-- 3. 黑白名单 -->
    <div v-else-if="tab === 'blacklist'" class="space-y-4">
      <div v-if="store.canWrite" class="ui-card flex flex-wrap items-center gap-2 p-4">
        <select v-model="blForm.list" class="ui-input w-28 text-xs">
          <option value="black">黑名单</option>
          <option value="white">白名单</option>
        </select>
        <select v-model="blForm.type" class="ui-input w-28 text-xs">
          <option value="ip">IP 地址</option>
          <option value="hwid">设备码</option>
        </select>
        <input v-model="blForm.value" class="ui-input flex-1 min-w-[200px] font-mono text-xs" placeholder="输入 IP 或 HWID" />
        <input v-model="blForm.note" class="ui-input w-44 text-xs" placeholder="备注" />
        <label class="flex items-center gap-1.5 text-xs text-zinc-500">
          <input v-model="blForm.global" type="checkbox" class="accent-zinc-900 dark:accent-zinc-100" /> 全局生效
        </label>
        <button class="ui-btn ui-btn-primary text-xs" @click="addBl"><Plus class="h-3.5 w-3.5" /> 添加</button>
      </div>
      <div class="ui-card overflow-hidden">
        <UiEmpty v-if="bl.length === 0" title="暂无黑白名单规则" />
        <table v-else class="w-full text-left text-xs">
          <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
            <tr>
              <th class="px-4 py-2.5 font-medium">类型</th>
              <th class="px-3 py-2.5 font-medium">目标值</th>
              <th class="px-3 py-2.5 font-medium">作用域</th>
              <th class="px-3 py-2.5 font-medium">备注</th>
              <th class="px-4 py-2.5 text-right font-medium">操作</th>
            </tr>
          </thead>
          <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
            <tr v-for="item in bl" :key="item.id">
              <td class="px-4 py-2.5">
                <UiBadge :tone="item.list === 'white' ? 'emerald' : 'rose'">{{ item.list === 'white' ? '白名单' : '黑名单' }} · {{ item.type }}</UiBadge>
              </td>
              <td class="px-3 py-2.5 font-mono font-medium">{{ item.value }}</td>
              <td class="px-3 py-2.5 font-mono text-zinc-500">{{ item.app_id || '全局' }}</td>
              <td class="px-3 py-2.5 text-zinc-500">{{ item.note || '—' }}</td>
              <td class="px-4 py-2.5 text-right">
                <button v-if="store.canWrite" class="text-rose-500 cursor-pointer" @click="delBl(item.id)"><Trash2 class="h-3.5 w-3.5" /></button>
              </td>
            </tr>
          </tbody>
        </table>
        <UiPagination :page="blPage" :page-size="20" :total="blTotal" @change="(p) => { blPage = p; loadBl(); }" />
      </div>
    </div>

    <!-- 4. 审计日志 -->
    <div v-else class="ui-card overflow-hidden">
      <div class="flex flex-wrap items-center justify-between gap-2 border-b border-zinc-100 px-4 py-3 dark:border-zinc-800/80">
        <form class="flex items-center gap-2" @submit.prevent="logPage = 1; loadLogs()">
          <input v-model="logQuery" class="ui-input !py-1.5 text-xs w-64" placeholder="搜卡密 / IP / 操作人 / 详情" />
          <button type="submit" class="ui-btn ui-btn-secondary !py-1.5 text-xs">筛选</button>
        </form>
        <button class="ui-btn ui-btn-secondary !py-1.5 text-xs" @click="exportLogs"><Download class="h-3.5 w-3.5" /> 导出 CSV</button>
      </div>
      <table class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="px-4 py-2 font-medium">时间</th>
            <th class="px-3 py-2 font-medium">事件</th>
            <th class="px-3 py-2 font-medium">操作者 / 卡密</th>
            <th class="px-3 py-2 font-medium">IP</th>
            <th class="px-3 py-2 font-medium">详情</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="l in logs" :key="l.id">
            <td class="px-4 py-2 font-mono text-zinc-400 whitespace-nowrap">{{ fmtTime(l.created_at) }}</td>
            <td class="px-3 py-2"><UiBadge tone="zinc">{{ l.action }}</UiBadge></td>
            <td class="px-3 py-2 font-mono">{{ l.card_key || l.operator_name || l.operator_type }}</td>
            <td class="px-3 py-2 font-mono text-zinc-500">{{ l.ip || '—' }}</td>
            <td class="px-3 py-2 max-w-md truncate font-mono text-zinc-500">{{ l.detail || '—' }}</td>
          </tr>
        </tbody>
      </table>
      <UiPagination :page="logPage" :page-size="25" :total="logTotal" @change="(p) => { logPage = p; loadLogs(); }" />
    </div>
  </div>
</template>

<script setup lang="ts">
import { onMounted, reactive, ref, watch } from 'vue';
import { Plus, Trash2, Download, RotateCcw, Search, ShieldCheck } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiSwitch from '@/ui/UiSwitch.vue';
import UiCopyBtn from '@/ui/UiCopyBtn.vue';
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
  notify.success('指纹已移除');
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
  notify.success('规则已删除');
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
  <div class="space-y-5">
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">安全风控</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">程序 SHA-256 指纹白名单、反调试/篡改风控上报、免费试用、黑白名单与操作审计</p>
      </div>
      <button v-if="tab === 'logs'" type="button" class="ui-btn ui-btn-secondary" @click="exportLogs">
        <Download class="h-3.5 w-3.5" /> 导出日志 CSV
      </button>
    </div>

    <!-- 统一下划线标签页 -->
    <div class="ui-tabs">
      <button
        v-for="t in [
          { id: 'risk', label: '指纹与风控', count: riskTotal },
          { id: 'trials', label: '免费试用', count: trialTotal },
          { id: 'blacklist', label: '黑白名单', count: blTotal },
          { id: 'logs', label: '审计日志', count: logTotal },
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

    <!-- 1. 指纹与风控（7:5 等高非对称双栏） -->
    <div v-if="tab === 'risk'" class="grid items-stretch gap-4 lg:grid-cols-12">
      <!-- 左侧 7 列：近期风控事件 -->
      <section class="ui-card flex flex-col overflow-hidden lg:col-span-7">
        <div class="ui-card-header">
          <h2 class="ui-card-title">近期风控拦截事件</h2>
          <span class="font-mono text-xs text-[var(--mx-ink-muted)]">最近 30 条</span>
        </div>
        <div class="flex-1 overflow-x-auto">
          <UiEmpty v-if="risks.length === 0" title="暂无风控异常记录" description="客户端上报调试器或指纹不符事件将实时汇总于此" />
          <table v-else class="ui-table">
            <thead>
              <tr>
                <th>事件类型</th>
                <th>卡密</th>
                <th>来源 IP</th>
                <th>详情</th>
                <th class="text-right">时间</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="r in risks" :key="r.id">
                <td class="whitespace-nowrap"><UiBadge tone="rose">{{ r.action }}</UiBadge></td>
                <td class="whitespace-nowrap font-mono text-xs">{{ r.card_key || '—' }}</td>
                <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ r.ip || '—' }}</td>
                <td class="max-w-[220px] truncate font-mono text-xs text-[var(--mx-ink-secondary)]" :title="r.detail">{{ r.detail || '—' }}</td>
                <td class="whitespace-nowrap text-right font-mono text-xs text-[var(--mx-ink-muted)]">{{ fmtTime(r.created_at) }}</td>
              </tr>
            </tbody>
          </table>
        </div>
        <div class="ui-card-footer text-xs text-[var(--mx-ink-muted)]">
          <span>风控上报由服务端签名保护</span>
          <button type="button" class="font-medium text-[var(--mx-accent)] hover:underline cursor-pointer" @click="tab = 'logs'">
            查看完整审计流 →
          </button>
        </div>
      </section>

      <!-- 右侧 5 列：程序 SHA-256 指纹白名单 -->
      <section class="ui-card flex flex-col overflow-hidden lg:col-span-5">
        <div class="ui-card-header">
          <div class="flex items-center gap-2">
            <ShieldCheck class="h-4 w-4 text-[var(--mx-accent)]" />
            <h2 class="ui-card-title">程序 SHA-256 白名单</h2>
          </div>
          <UiBadge :tone="store.activeApp?.integrity_mode === 'enforce' ? 'cobalt' : store.activeApp?.integrity_mode === 'log' ? 'amber' : 'zinc'">
            {{ store.activeApp?.integrity_mode === 'enforce' ? '强制拦截' : store.activeApp?.integrity_mode === 'log' ? '仅记录' : '未开启' }}
          </UiBadge>
        </div>

        <div class="ui-card-body flex flex-1 flex-col justify-between gap-4">
          <div class="space-y-2">
            <div
              v-for="h in hashes"
              :key="h.id"
              class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3"
            >
              <div class="flex items-center justify-between gap-2">
                <div class="flex items-center gap-1.5 min-w-0">
                  <UiBadge v-if="h.version" tone="emerald">v{{ h.version }}</UiBadge>
                  <span class="truncate text-xs font-medium text-[var(--mx-ink)]">{{ h.note || '已登记二进制' }}</span>
                </div>
                <div class="flex shrink-0 items-center gap-1">
                  <UiCopyBtn :text="h.sha256" toast="已复制 SHA-256" size="xs" />
                  <button
                    v-if="store.canWrite"
                    type="button"
                    class="ui-btn ui-btn-ghost !h-6 !w-6 !p-0 !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]"
                    @click="delHash(h.id)"
                  >
                    <Trash2 class="h-3.5 w-3.5" />
                  </button>
                </div>
              </div>
              <p class="mt-1.5 truncate font-mono text-[11px] text-[var(--mx-ink-secondary)]" :title="h.sha256">{{ h.sha256 }}</p>
            </div>

            <div
              v-if="hashes.length === 0"
              class="rounded-[8px] border border-dashed border-[var(--mx-border)] py-8 text-center text-xs text-[var(--mx-ink-muted)]"
            >
              暂未登记可执行文件指纹
            </div>
          </div>

          <div v-if="store.canWrite" class="space-y-2.5 border-t border-[var(--mx-border-subtle)] pt-4">
            <input v-model="hashForm.sha256" class="ui-input font-mono text-xs" placeholder="粘贴 64 位 EXE SHA-256 指纹…" />
            <div class="flex items-center gap-2">
              <input v-model="hashForm.version" class="ui-input w-24 font-mono" placeholder="版本" />
              <input v-model="hashForm.note" class="ui-input flex-1" placeholder="备注（如正式发布版）" />
              <button type="button" class="ui-btn ui-btn-primary" @click="addHash">
                <Plus class="h-3.5 w-3.5" /> 登记
              </button>
            </div>
          </div>
        </div>

        <div class="ui-card-footer text-xs text-[var(--mx-ink-muted)]">
          <span>当前已登记 <strong class="font-mono text-[var(--mx-ink)]">{{ hashes.length }}</strong> 条指纹</span>
          <RouterLink to="/apps" class="font-medium text-[var(--mx-accent)] hover:underline">切换校验模式 →</RouterLink>
        </div>
      </section>
    </div>

    <!-- 2. 免费试用 -->
    <section v-else-if="tab === 'trials'" class="ui-card overflow-hidden">
      <div class="ui-card-header">
        <h2 class="ui-card-title">免费试用设备记录</h2>
        <span class="font-mono text-xs text-[var(--mx-ink-muted)]">共 {{ trialTotal }} 台</span>
      </div>
      <UiEmpty v-if="trials.length === 0" title="暂无免费试用记录" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>设备码 (HWID)</th>
              <th>到期时间</th>
              <th>最近 IP</th>
              <th>登录次数</th>
              <th class="ui-sticky-col text-right">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="t in trials" :key="t.id">
              <td class="whitespace-nowrap font-mono text-xs">{{ t.hwid }}</td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ fmtTime(t.expire_at) }}</td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ t.last_ip || '—' }}</td>
              <td class="whitespace-nowrap font-mono text-xs">{{ t.login_count }}</td>
              <td class="ui-sticky-col whitespace-nowrap text-right">
                <button v-if="store.canWrite" type="button" class="ui-btn ui-btn-secondary ui-btn-sm" @click="resetTrial(t.id)">
                  <RotateCcw class="h-3.5 w-3.5" /> 重置资格
                </button>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="trialPage" :page-size="20" :total="trialTotal" @change="(p) => { trialPage = p; loadTrials(); }" />
    </section>

    <!-- 3. 黑白名单 -->
    <div v-else-if="tab === 'blacklist'" class="space-y-4">
      <div v-if="store.canWrite" class="ui-card p-4">
        <div class="flex flex-wrap items-center gap-2">
          <select v-model="blForm.list" class="ui-input !w-28">
            <option value="black">黑名单</option>
            <option value="white">白名单</option>
          </select>
          <select v-model="blForm.type" class="ui-input !w-28">
            <option value="ip">IP 地址</option>
            <option value="hwid">设备码</option>
          </select>
          <input v-model="blForm.value" class="ui-input min-w-[200px] flex-1 font-mono" placeholder="输入目标 IP 或设备码 HWID" />
          <input v-model="blForm.note" class="ui-input !w-44" placeholder="备注（可选）" />
          <div class="px-1">
            <UiSwitch v-model="blForm.global" label="全局生效" />
          </div>
          <button type="button" class="ui-btn ui-btn-primary" @click="addBl">
            <Plus class="h-3.5 w-3.5" /> 添加规则
          </button>
        </div>
      </div>

      <section class="ui-card overflow-hidden">
        <UiEmpty v-if="bl.length === 0" title="暂无黑白名单规则" />
        <div v-else class="overflow-x-auto">
          <table class="ui-table">
            <thead>
              <tr>
                <th>名单类型</th>
                <th>目标值</th>
                <th>作用域</th>
                <th>备注</th>
                <th class="ui-sticky-col text-right">操作</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="item in bl" :key="item.id">
                <td class="whitespace-nowrap">
                  <UiBadge :tone="item.list === 'white' ? 'emerald' : 'rose'">
                    {{ item.list === 'white' ? '白名单' : '黑名单' }} · {{ item.type.toUpperCase() }}
                  </UiBadge>
                </td>
                <td class="whitespace-nowrap font-mono text-xs font-medium">{{ item.value }}</td>
                <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ item.app_id || '全局' }}</td>
                <td class="max-w-[220px] truncate text-xs text-[var(--mx-ink-secondary)]">{{ item.note || '—' }}</td>
                <td class="ui-sticky-col whitespace-nowrap text-right">
                  <button
                    v-if="store.canWrite"
                    type="button"
                    class="ui-btn ui-btn-ghost ui-btn-sm ui-btn-icon !text-[var(--mx-ink-muted)] hover:!text-[#BE123C]"
                    @click="delBl(item.id)"
                  >
                    <Trash2 class="h-3.5 w-3.5" />
                  </button>
                </td>
              </tr>
            </tbody>
          </table>
        </div>
        <UiPagination :page="blPage" :page-size="20" :total="blTotal" @change="(p) => { blPage = p; loadBl(); }" />
      </section>
    </div>

    <!-- 4. 审计日志 -->
    <section v-else class="ui-card overflow-hidden">
      <div class="ui-card-header flex-wrap">
        <form class="flex items-center gap-2" @submit.prevent="logPage = 1; loadLogs()">
          <div class="relative w-64">
            <Search class="pointer-events-none absolute top-1/2 left-3 h-3.5 w-3.5 -translate-y-1/2 text-[var(--mx-ink-muted)]" />
            <input v-model="logQuery" class="ui-input !pl-8.5" placeholder="搜卡密 / IP / 操作人 / 详情" />
          </div>
          <button type="submit" class="ui-btn ui-btn-secondary">筛选</button>
        </form>
        <span class="font-mono text-xs text-[var(--mx-ink-muted)]">共 {{ logTotal }} 条记录</span>
      </div>

      <UiEmpty v-if="logs.length === 0" title="暂无审计日志" />
      <div v-else class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>时间</th>
              <th>事件</th>
              <th>操作者 / 卡密</th>
              <th>来源 IP</th>
              <th>详情</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="l in logs" :key="l.id">
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-muted)]">{{ fmtTime(l.created_at) }}</td>
              <td class="whitespace-nowrap"><UiBadge tone="zinc">{{ l.action }}</UiBadge></td>
              <td class="whitespace-nowrap font-mono text-xs">{{ l.card_key || l.operator_name || l.operator_type }}</td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ l.ip || '—' }}</td>
              <td class="max-w-md truncate font-mono text-xs text-[var(--mx-ink-secondary)]" :title="l.detail || ''">{{ l.detail || '—' }}</td>
            </tr>
          </tbody>
        </table>
      </div>
      <UiPagination :page="logPage" :page-size="25" :total="logTotal" @change="(p) => { logPage = p; loadLogs(); }" />
    </section>
  </div>
</template>

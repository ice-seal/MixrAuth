<script setup lang="ts">
import { computed, h, onMounted, ref, watch } from 'vue';
import {
  NCard,
  NGrid,
  NGridItem,
  NButton,
  NIcon,
  NInput,
  NDataTable,
  NTag,
  NPagination,
  NPopconfirm,
  type DataTableColumns,
} from 'naive-ui';
import { RefreshCw, Search, Radio, KeyRound, Sparkles, Clock } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import CopyBtn from '@/components/CopyBtn.vue';

const store = useAppStore();
const items = ref<any[]>([]);
const loading = ref(false);
const total = ref(0);
const page = ref(1);
const search = ref('');

async function load() {
  loading.value = true;
  try {
    const qs = new URLSearchParams({ page: String(page.value), pageSize: '20' });
    if (store.activeAppId) qs.set('app_id', store.activeAppId);
    if (search.value.trim()) qs.set('q', search.value.trim());
    const res = await adminApi.get<{ total: number; items: any[] }>(`/sessions?${qs}`);
    total.value = res.total;
    items.value = res.items;
  } finally {
    loading.value = false;
  }
}

watch(
  () => store.activeAppId,
  () => {
    page.value = 1;
    load();
  },
);
onMounted(load);

const pageCardCount = computed(() => items.value.filter((s) => !s.is_trial).length);
const pageTrialCount = computed(() => items.value.filter((s) => s.is_trial).length);

async function kick(tokenHash: string) {
  await adminApi.post(`/sessions/${encodeURIComponent(tokenHash)}/kick`);
  notify.success('已标记踢下线，客户端下次心跳立即生效');
  await load();
}

async function kickAll() {
  if (!store.activeAppId) return;
  if (
    !(await confirmAction({
      title: '全部踢下线',
      message: `将下线应用 ${store.activeAppId} 当前全部在线会话。`,
      confirmText: '全部下线',
      danger: true,
    }))
  ) {
    return;
  }
  const res = await adminApi.post<{ kicked: number }>(`/apps/${encodeURIComponent(store.activeAppId)}/sessions/kick-all`);
  notify.success(`已踢下线 ${res.kicked} 个会话`);
  await load();
}

const columns = computed<DataTableColumns<any>>(() => [
  {
    title: '卡密 / 试用',
    key: 'card_key',
    width: 240,
    render: (s) =>
      s.is_trial
        ? h(NTag, { size: 'small', bordered: false, type: 'info' }, () => '免费试用')
        : h('div', { style: 'display:flex;align-items:center;gap:4px;' }, [
            h('span', { class: 'mono', style: 'font-size:12.5px;font-weight:500;' }, s.card_key),
            h(CopyBtn, { text: s.card_key, label: '已复制卡密', tooltip: '复制卡密' }),
          ]),
  },
  {
    title: '设备码 (HWID)',
    key: 'hwid',
    minWidth: 220,
    ellipsis: { tooltip: true },
    render: (s) =>
      h('div', { style: 'display:flex;align-items:center;gap:4px;' }, [
        h('span', { class: 'mono text-secondary truncate', style: 'font-size:12.5px;max-width:220px;' }, s.hwid),
        h(CopyBtn, { text: s.hwid, label: '已复制设备码', tooltip: '复制 HWID' }),
      ]),
  },
  {
    title: '客户端版本',
    key: 'version',
    width: 110,
    render: (s) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, s.version || '—'),
  },
  {
    title: '来源 IP',
    key: 'ip',
    width: 140,
    render: (s) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, s.ip || '—'),
  },
  {
    title: '最近心跳',
    key: 'last_seen_at',
    width: 158,
    render: (s) =>
      h('span', { class: 'mono text-secondary', style: 'display:inline-flex;align-items:center;gap:6px;font-size:12px;' }, [
        h('span', { style: 'width:6px;height:6px;border-radius:50%;background:var(--yq-success);' }),
        fmtTime(s.last_seen_at),
      ]),
  },
  {
    title: '操作',
    key: 'actions',
    width: 96,
    fixed: 'right',
    align: 'right',
    render: (s) =>
      store.canWrite
        ? h(
            NPopconfirm,
            { onPositiveClick: () => kick(s.token_hash) },
            {
              trigger: () => h(NButton, { text: true, size: 'small', type: 'error' }, () => '踢下线'),
              default: () => '确认强制下线该在线设备？',
            },
          )
        : h('span', { class: 'muted' }, '只读'),
  },
]);
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">在线会话</h1>
        <p class="page-head-sub">SQLite 持久化会话 · 服务端重启不断线，心跳实时同步</p>
      </div>
      <div class="toolbar-group">
        <NInput
          v-model:value="search"
          clearable
          placeholder="搜索卡密 / 设备码 / IP"
          style="width: 230px;"
          @keyup.enter="page = 1; load()"
          @clear="page = 1; load()"
        >
          <template #prefix>
            <NIcon :size="14" class="muted"><Search /></NIcon>
          </template>
        </NInput>
        <NButton secondary :loading="loading" @click="load">
          <template #icon><NIcon :size="14"><RefreshCw /></NIcon></template>
          刷新
        </NButton>
        <NButton v-if="store.canWrite && store.activeAppId && total > 0" type="error" secondary @click="kickAll">
          全部下线
        </NButton>
      </div>
    </div>

    <!-- 严格 6+6+6+6 112px 遥测指标卡 -->
    <NGrid cols="1 s:2 l:4" responsive="screen" :x-gap="14" :y-gap="14" style="flex-shrink: 0;">
      <NGridItem>
        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>当前在线会话</span>
            <NIcon :size="16" class="text-primary"><Radio /></NIcon>
          </div>
          <div class="kpi-value">{{ total }}</div>
          <div class="kpi-sub">当前应用活跃设备总数</div>
        </NCard>
      </NGridItem>

      <NGridItem>
        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>正式卡密会话</span>
            <NIcon :size="16" class="muted"><KeyRound /></NIcon>
          </div>
          <div class="kpi-value">{{ pageCardCount }}</div>
          <div class="kpi-sub">当前页已授权正式卡</div>
        </NCard>
      </NGridItem>

      <NGridItem>
        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>免费试用会话</span>
            <NIcon :size="16" class="muted"><Sparkles /></NIcon>
          </div>
          <div class="kpi-value">{{ pageTrialCount }}</div>
          <div class="kpi-sub">当前页免费试用设备</div>
        </NCard>
      </NGridItem>

      <NGridItem>
        <NCard bordered class="kpi-card">
          <div class="kpi-top">
            <span>应用心跳周期</span>
            <NIcon :size="16" class="muted"><Clock /></NIcon>
          </div>
          <div class="kpi-value">{{ store.activeApp?.heartbeat_interval ?? 30 }}s</div>
          <div class="kpi-sub">客户端支持热切换心跳间隔</div>
        </NCard>
      </NGridItem>
    </NGrid>

    <!-- 一屏锁定表格卡片 -->
    <NCard bordered class="table-card-fill">
      <NDataTable
        :columns="columns"
        :data="items"
        :loading="loading"
        :row-key="(r: any) => r.token_hash"
        :bordered="false"
        :scroll-x="920"
        flex-height
        remote
      />
      <div class="table-card-footer">
        <span class="muted" style="font-size: 12.5px;">共 {{ total }} 个在线会话</span>
        <NPagination
          :page="page"
          :page-size="20"
          :item-count="total"
          size="small"
          @update:page="(p: number) => { page = p; load(); }"
        />
      </div>
    </NCard>
  </div>
</template>

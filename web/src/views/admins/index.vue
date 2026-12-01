<script setup lang="ts">
import { computed, h, onMounted, reactive, ref } from 'vue';
import {
  NCard,
  NButton,
  NIcon,
  NDataTable,
  NTag,
  NModal,
  NForm,
  NFormItem,
  NInput,
  NSelect,
  type DataTableColumns,
} from 'naive-ui';
import { Plus } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { fmtTime } from '@/lib/format';
import { useAuthStore } from '@/store';
import { confirmAction, notify } from '@/ui/toast';
import type { NaiveTagType } from '@/theme/yingqing';

const authStore = useAuthStore();
const list = ref<any[]>([]);
const modalOpen = ref(false);
const editingId = ref<number | null>(null);
const saving = ref(false);
const form = reactive({ username: '', password: '', role: 'admin' as 'super_admin' | 'admin' | 'viewer' });

async function load() {
  try {
    list.value = await consoleApi.get('/admins');
  } catch (e: any) {
    notify.error(e.message || '加载管理员列表失败');
  }
}
onMounted(load);

function roleMeta(role: string): { label: string; type: NaiveTagType } {
  if (role === 'super_admin') return { label: '超级管理员', type: 'info' };
  if (role === 'admin') return { label: '常规管理员', type: 'success' };
  return { label: '只读观察者', type: 'default' };
}

function openCreate() {
  editingId.value = null;
  Object.assign(form, { username: '', password: '', role: 'admin' as const });
  modalOpen.value = true;
}

function openEdit(a: any) {
  editingId.value = a.id;
  Object.assign(form, { username: a.username, password: '', role: a.role });
  modalOpen.value = true;
}

async function save() {
  if (editingId.value) {
    if (form.password && form.password.length < 8) return notify.error('重置密码至少需要 8 位');
    saving.value = true;
    try {
      const payload: Record<string, unknown> = {};
      if (editingId.value !== authStore.userInfo?.id) payload.role = form.role;
      if (form.password) payload.password = form.password;
      if (Object.keys(payload).length === 0) {
        modalOpen.value = false;
        saving.value = false;
        return;
      }
      await consoleApi.put(`/admins/${editingId.value}`, payload);
      notify.success(form.password ? '管理员信息已更新，原登录会话将失效' : '管理员角色已更新');
      modalOpen.value = false;
      await load();
    } catch (e: any) {
      notify.error(e.message);
    } finally {
      saving.value = false;
    }
    return;
  }

  if (!form.username.trim() || form.password.length < 8) return notify.error('请填写用户名及至少 8 位密码');
  saving.value = true;
  try {
    await consoleApi.post('/admins', form);
    notify.success('管理员已创建');
    modalOpen.value = false;
    Object.assign(form, { username: '', password: '', role: 'admin' as const });
    await load();
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

async function remove(a: any) {
  if (!(await confirmAction({ title: `删除管理员「${a.username}」`, message: '删除后该账号立即失效。', danger: true }))) return;
  try {
    await consoleApi.del(`/admins/${a.id}`);
    notify.success('已删除');
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

const columns = computed<DataTableColumns<any>>(() => [
  {
    title: '管理员账号',
    key: 'username',
    minWidth: 200,
    render: (a) =>
      h('span', { style: 'font-weight:500;' }, [
        a.username,
        a.id === authStore.userInfo?.id ? h(NTag, { size: 'small', bordered: false, style: 'margin-left:8px;' }, () => '当前') : null,
      ]),
  },
  {
    title: '权限角色',
    key: 'role',
    minWidth: 150,
    render: (a) => {
      const m = roleMeta(a.role);
      return h(NTag, { size: 'small', bordered: false, type: m.type }, () => m.label);
    },
  },
  {
    title: '最后登录',
    key: 'last_login_at',
    minWidth: 180,
    render: (a) => h('span', { class: 'mono text-secondary', style: 'font-size:12.5px;' }, fmtTime(a.last_login_at)),
  },
  {
    title: '创建时间',
    key: 'created_at',
    minWidth: 180,
    render: (a) => h('span', { class: 'mono muted', style: 'font-size:12.5px;' }, fmtTime(a.created_at)),
  },
  {
    title: '操作',
    key: 'actions',
    width: 128,
    align: 'right',
    fixed: 'right',
    render: (a) =>
      a.id !== authStore.userInfo?.id
        ? h('div', { style: 'display:inline-flex;gap:12px;white-space:nowrap;' }, [
            h(NButton, { text: true, size: 'small', type: 'primary', onClick: () => openEdit(a) }, () => '编辑'),
            h(NButton, { text: true, size: 'small', type: 'error', onClick: () => remove(a) }, () => '删除'),
          ])
        : h('span', { class: 'muted', style: 'font-size:12px;' }, '当前账号'),
  },
]);

const roleOptions = [
  { label: '常规管理员 (admin)', value: 'admin' },
  { label: '只读观察者 (viewer)', value: 'viewer' },
  { label: '超级管理员 (super_admin)', value: 'super_admin' },
];
</script>

<template>
  <div class="page-frame">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">管理员账号</h1>
        <p class="page-head-sub">支持超级管理员（含云函数与密钥重置）、常规管理员与只读观察者三级权限</p>
      </div>
      <NButton type="primary" @click="openCreate">
        <template #icon><NIcon :size="15"><Plus /></NIcon></template>
        新增管理员
      </NButton>
    </div>

    <NCard bordered class="table-card-fill">
      <NDataTable :columns="columns" :data="list" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="820" flex-height />
    </NCard>

    <NModal v-model:show="modalOpen" preset="card" :title="editingId ? `编辑管理员 · ${form.username}` : '新增管理员'" style="width: 420px;">
      <NForm label-placement="top">
        <NFormItem label="用户名">
          <NInput v-model:value="form.username" :disabled="Boolean(editingId)" placeholder="如 ops_admin" class="mono" />
        </NFormItem>
        <NFormItem :label="editingId ? '重置密码（留空则不修改，至少 8 位）' : '密码（至少 8 位）'">
          <NInput v-model:value="form.password" type="password" show-password-on="click" :placeholder="editingId ? '留空不修改密码' : '请输入登录密码'" />
        </NFormItem>
        <NFormItem label="权限角色" :show-feedback="false">
          <NSelect v-model:value="form.role" :options="roleOptions" :disabled="editingId === authStore.userInfo?.id" />
        </NFormItem>
      </NForm>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <NButton secondary @click="modalOpen = false">取消</NButton>
          <NButton type="primary" :loading="saving" @click="save">{{ editingId ? '保存修改' : '创建账号' }}</NButton>
        </div>
      </template>
    </NModal>
  </div>
</template>

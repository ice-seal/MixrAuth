<script setup lang="ts">
import type { DataTableColumns, FormInst, FormRules } from 'naive-ui'
import { NButton, NTag } from 'naive-ui'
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
const formRef = ref<FormInst | null>(null);
const form = reactive({ username: '', password: '', role: 'admin' as 'super_admin' | 'admin' | 'viewer' });
const formRules = computed<FormRules>(() => ({
  username: editingId.value
    ? []
    : [{ required: true, message: '请输入管理员用户名', trigger: ['blur', 'input'] }],
  password: editingId.value
    ? [
        {
          validator: (_rule, val: string) => (!val || val.length >= 8 ? true : new Error('重置密码至少需要 8 位')),
          trigger: ['blur', 'input'],
        },
      ]
    : [
        { required: true, message: '请输入登录密码', trigger: ['blur', 'input'] },
        { min: 8, message: '密码至少需要 8 位', trigger: ['blur', 'input'] },
      ],
}));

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
  nextTick(() => formRef.value?.restoreValidation());
}

function openEdit(a: any) {
  editingId.value = a.id;
  Object.assign(form, { username: a.username, password: '', role: a.role });
  modalOpen.value = true;
  nextTick(() => formRef.value?.restoreValidation());
}

async function save() {
  try {
    await formRef.value?.validate();
  } catch {
    return;
  }

  if (editingId.value) {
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

  saving.value = true;
  try {
    await consoleApi.post('/admins', { ...form, username: form.username.trim() });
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
      <n-button type="primary" @click="openCreate">
        <template #icon><n-icon :size="15"><Plus /></n-icon></template>
        新增管理员
      </n-button>
    </div>

    <n-card bordered class="table-card-fill">
      <n-data-table :columns="columns" :data="list" :row-key="(r: any) => r.id" :bordered="false" :scroll-x="820" flex-height />
    </n-card>

    <n-modal v-model:show="modalOpen" preset="card" :title="editingId ? `编辑管理员 · ${form.username}` : '新增管理员'" style="width: 420px;">
      <n-form ref="formRef" :model="form" :rules="formRules" label-placement="top">
        <n-form-item label="用户名" path="username">
          <n-input v-model:value="form.username" :disabled="Boolean(editingId)" placeholder="如 ops_admin" class="mono" />
        </n-form-item>
        <n-form-item :label="editingId ? '重置密码（留空则不修改，至少 8 位）' : '密码（至少 8 位）'" path="password">
          <n-input v-model:value="form.password" type="password" show-password-on="click" :placeholder="editingId ? '留空不修改密码' : '请输入登录密码'" />
        </n-form-item>
        <n-form-item label="权限角色" :show-feedback="false">
          <n-select v-model:value="form.role" :options="roleOptions" :disabled="editingId === authStore.userInfo?.id" />
        </n-form-item>
      </n-form>
      <template #footer>
        <div class="flex-row" style="justify-content: flex-end;">
          <n-button secondary @click="modalOpen = false">取消</n-button>
          <n-button type="primary" :loading="saving" @click="save">{{ editingId ? '保存修改' : '创建账号' }}</n-button>
        </div>
      </template>
    </n-modal>
  </div>
</template>

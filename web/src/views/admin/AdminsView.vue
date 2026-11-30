<script setup lang="ts">
import { onMounted, reactive, ref } from 'vue';
import { Plus, Trash2 } from 'lucide-vue-next';
import { adminApi } from '@/lib/http';
import { fmtTime } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { confirmAction, notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';
import UiModal from '@/ui/UiModal.vue';

const store = useAppStore();
const list = ref<any[]>([]);
const modalOpen = ref(false);
const form = reactive({ username: '', password: '', role: 'admin' as 'super_admin' | 'admin' | 'viewer' });

async function load() {
  list.value = await adminApi.get('/admins');
}
onMounted(load);

async function create() {
  try {
    await adminApi.post('/admins', form);
    notify.success('管理员已创建');
    modalOpen.value = false;
    Object.assign(form, { username: '', password: '', role: 'admin' });
    await load();
  } catch (e: any) {
    notify.error(e.message);
  }
}

async function remove(a: any) {
  if (!(await confirmAction({ title: `删除管理员「${a.username}」`, message: '删除后该账号立即失效。', danger: true }))) return;
  try {
    await adminApi.del(`/admins/${a.id}`);
    notify.success('已删除');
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
        <h1 class="text-lg font-semibold tracking-tight">管理员账号</h1>
        <p class="text-xs text-zinc-500">支持 super_admin（全部含云函数与密钥轮换）、admin（日常运营）、viewer（只读）三级权限</p>
      </div>
      <button class="ui-btn ui-btn-primary text-xs" @click="modalOpen = true"><Plus class="h-3.5 w-3.5" /> 新增管理员</button>
    </div>

    <div class="ui-card overflow-hidden">
      <table class="w-full text-left text-xs">
        <thead class="border-b border-zinc-100 bg-zinc-50/80 text-zinc-500 dark:border-zinc-800/80 dark:bg-zinc-900/80">
          <tr>
            <th class="px-4 py-2.5 font-medium">账号</th>
            <th class="px-3 py-2.5 font-medium">角色</th>
            <th class="px-3 py-2.5 font-medium">最后登录</th>
            <th class="px-3 py-2.5 font-medium">创建时间</th>
            <th class="px-4 py-2.5 text-right font-medium">操作</th>
          </tr>
        </thead>
        <tbody class="divide-y divide-zinc-100 dark:divide-zinc-800/70">
          <tr v-for="a in list" :key="a.id">
            <td class="px-4 py-3 font-medium">{{ a.username }}</td>
            <td class="px-3 py-3">
              <UiBadge :tone="a.role === 'super_admin' ? 'violet' : a.role === 'admin' ? 'blue' : 'zinc'">{{ a.role }}</UiBadge>
            </td>
            <td class="px-3 py-3 font-mono text-zinc-500">{{ fmtTime(a.last_login_at) }}</td>
            <td class="px-3 py-3 font-mono text-zinc-400">{{ fmtTime(a.created_at) }}</td>
            <td class="px-4 py-3 text-right">
              <button v-if="a.id !== store.admin?.id" class="text-rose-500 cursor-pointer" @click="remove(a)">
                <Trash2 class="h-3.5 w-3.5" />
              </button>
            </td>
          </tr>
        </tbody>
      </table>
    </div>

    <UiModal :open="modalOpen" title="新增管理员" size="sm" @close="modalOpen = false">
      <div class="space-y-3">
        <div>
          <label class="mb-1 block text-xs text-zinc-500">用户名</label>
          <input v-model="form.username" class="ui-input" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">密码（至少 8 位）</label>
          <input v-model="form.password" type="password" class="ui-input" />
        </div>
        <div>
          <label class="mb-1 block text-xs text-zinc-500">角色</label>
          <select v-model="form.role" class="ui-input">
            <option value="admin">admin（常规管理员）</option>
            <option value="viewer">viewer（只读观察者）</option>
            <option value="super_admin">super_admin（超级管理员）</option>
          </select>
        </div>
      </div>
      <template #footer>
        <button class="ui-btn ui-btn-secondary" @click="modalOpen = false">取消</button>
        <button class="ui-btn ui-btn-primary" @click="create">创建</button>
      </template>
    </UiModal>
  </div>
</template>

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

function roleMeta(role: string): { label: string; tone: 'cobalt' | 'blue' | 'zinc' } {
  if (role === 'super_admin') return { label: '超级管理员', tone: 'cobalt' };
  if (role === 'admin') return { label: '常规管理员', tone: 'blue' };
  return { label: '只读观察者', tone: 'zinc' };
}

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
  <div class="space-y-5">
    <div class="flex min-h-[40px] flex-wrap items-center justify-between gap-3">
      <div>
        <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">管理员账号</h1>
        <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">支持超级管理员（含云函数与密钥轮换）、常规管理员与只读观察者三级权限</p>
      </div>
      <button type="button" class="ui-btn ui-btn-primary" @click="modalOpen = true">
        <Plus class="h-3.5 w-3.5" /> 新增管理员
      </button>
    </div>

    <section class="ui-card overflow-hidden">
      <div class="overflow-x-auto">
        <table class="ui-table">
          <thead>
            <tr>
              <th>账号</th>
              <th>权限角色</th>
              <th>最后登录</th>
              <th>创建时间</th>
              <th class="ui-sticky-col text-right">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="a in list" :key="a.id">
              <td class="whitespace-nowrap font-medium text-[var(--mx-ink)]">
                {{ a.username }}
                <span v-if="a.id === store.admin?.id" class="ml-1.5 text-[11px] font-normal text-[var(--mx-ink-muted)]">(当前)</span>
              </td>
              <td class="whitespace-nowrap">
                <UiBadge :tone="roleMeta(a.role).tone">{{ roleMeta(a.role).label }}</UiBadge>
              </td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-secondary)]">{{ fmtTime(a.last_login_at) }}</td>
              <td class="whitespace-nowrap font-mono text-xs text-[var(--mx-ink-muted)]">{{ fmtTime(a.created_at) }}</td>
              <td class="ui-sticky-col whitespace-nowrap text-right">
                <button
                  v-if="a.id !== store.admin?.id"
                  type="button"
                  class="ui-btn ui-btn-danger-soft ui-btn-sm ui-btn-icon"
                  title="删除管理员"
                  @click="remove(a)"
                >
                  <Trash2 class="h-3.5 w-3.5" />
                </button>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </section>

    <UiModal :open="modalOpen" title="新增管理员" size="sm" @close="modalOpen = false">
      <div class="space-y-4">
        <div>
          <label class="ui-label">用户名</label>
          <input v-model="form.username" class="ui-input" placeholder="如 ops_admin" />
        </div>
        <div>
          <label class="ui-label">密码（至少 8 位）</label>
          <input v-model="form.password" type="password" class="ui-input" />
        </div>
        <div>
          <label class="ui-label">权限角色</label>
          <select v-model="form.role" class="ui-input">
            <option value="admin">常规管理员 (admin)</option>
            <option value="viewer">只读观察者 (viewer)</option>
            <option value="super_admin">超级管理员 (super_admin)</option>
          </select>
        </div>
      </div>
      <template #footer>
        <button type="button" class="ui-btn ui-btn-secondary" @click="modalOpen = false">取消</button>
        <button type="button" class="ui-btn ui-btn-primary" @click="create">创建账号</button>
      </template>
    </UiModal>
  </div>
</template>

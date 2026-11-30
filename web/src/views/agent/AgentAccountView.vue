<script setup lang="ts">
import { reactive } from 'vue';
import { agentApi } from '@/lib/http';
import { AGENT_CAP_LABELS } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';
import UiBadge from '@/ui/UiBadge.vue';

const store = useAppStore();
const pwd = reactive({ old_password: '', new_password: '', confirm: '' });

async function changePassword() {
  if (pwd.new_password.length < 8) return notify.error('新密码至少 8 位');
  if (pwd.new_password !== pwd.confirm) return notify.error('两次输入的新密码不一致');
  try {
    await agentApi.post('/password', { old_password: pwd.old_password, new_password: pwd.new_password });
    notify.success('密码修改成功');
    Object.assign(pwd, { old_password: '', new_password: '', confirm: '' });
  } catch (e: any) {
    notify.error(e.message);
  }
}
</script>

<template>
  <div class="max-w-xl space-y-5">
    <div>
      <h1 class="text-lg font-semibold tracking-tight">账号安全</h1>
      <p class="text-xs text-zinc-500">查看当前代理权限并修改登录密码</p>
    </div>

    <div class="ui-card space-y-3 p-5 text-xs">
      <div class="flex justify-between"><span class="text-zinc-500">代理用户名</span><span class="font-mono font-semibold">{{ store.agent?.username }}</span></div>
      <div class="flex justify-between"><span class="text-zinc-500">代理级别</span><span class="font-mono">L{{ store.agent?.level }}</span></div>
      <div>
        <p class="mb-2 text-zinc-500">已开通权限</p>
        <div class="flex flex-wrap gap-1.5">
          <UiBadge v-for="c in store.agent?.caps ?? []" :key="c" tone="blue">{{ AGENT_CAP_LABELS[c] || c }}</UiBadge>
          <span v-if="!store.agent?.caps?.length" class="text-zinc-400">仅基础制卡与查卡</span>
        </div>
      </div>
    </div>

    <form class="ui-card space-y-3 p-5" @submit.prevent="changePassword">
      <h2 class="text-sm font-semibold">修改登录密码</h2>
      <input v-model="pwd.old_password" type="password" class="ui-input text-xs" placeholder="原密码" />
      <input v-model="pwd.new_password" type="password" class="ui-input text-xs" placeholder="新密码（至少 8 位）" />
      <input v-model="pwd.confirm" type="password" class="ui-input text-xs" placeholder="确认新密码" />
      <div class="flex justify-end">
        <button type="submit" class="ui-btn ui-btn-primary text-xs">更新密码</button>
      </div>
    </form>
  </div>
</template>

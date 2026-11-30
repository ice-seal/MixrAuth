<script setup lang="ts">
import { reactive } from 'vue';
import { KeyRound } from 'lucide-vue-next';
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
  <div class="max-w-2xl space-y-5">
    <div class="min-h-[40px]">
      <h1 class="text-[18px] font-semibold tracking-[-0.02em] text-[var(--mx-ink)]">账号安全</h1>
      <p class="mt-0.5 text-xs text-[var(--mx-ink-secondary)]">查看当前代理身份权限并管理登录密码</p>
    </div>

    <section class="ui-card">
      <div class="ui-card-header">
        <h2 class="ui-card-title">代理身份信息</h2>
        <UiBadge tone="cobalt">L{{ store.agent?.level }} 级代理</UiBadge>
      </div>
      <div class="ui-card-body space-y-4 text-xs">
        <div class="grid grid-cols-2 gap-3">
          <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
            <p class="text-[11px] text-[var(--mx-ink-muted)]">代理用户名</p>
            <p class="mt-1 font-mono text-[13px] font-semibold text-[var(--mx-ink)]">{{ store.agent?.username }}</p>
          </div>
          <div class="rounded-[8px] border border-[var(--mx-border-subtle)] bg-[var(--mx-surface-subtle)] p-3">
            <p class="text-[11px] text-[var(--mx-ink-muted)]">昵称</p>
            <p class="mt-1 text-[13px] font-medium text-[var(--mx-ink)]">{{ store.agent?.nickname || '未设置' }}</p>
          </div>
        </div>
        <div>
          <p class="ui-label">已开通操作权限</p>
          <div class="flex flex-wrap gap-1.5">
            <UiBadge v-for="c in store.agent?.caps ?? []" :key="c" tone="blue">{{ AGENT_CAP_LABELS[c] || c }}</UiBadge>
            <span v-if="!store.agent?.caps?.length" class="text-xs text-[var(--mx-ink-muted)]">仅基础制卡与查卡</span>
          </div>
        </div>
      </div>
    </section>

    <form class="ui-card" @submit.prevent="changePassword">
      <div class="ui-card-header">
        <div class="flex items-center gap-2">
          <KeyRound class="h-4 w-4 text-[var(--mx-accent)]" />
          <h2 class="ui-card-title">修改登录密码</h2>
        </div>
      </div>
      <div class="ui-card-body space-y-3.5">
        <div>
          <label class="ui-label">原密码</label>
          <input v-model="pwd.old_password" type="password" class="ui-input" placeholder="输入原密码" />
        </div>
        <div class="grid gap-3.5 sm:grid-cols-2">
          <div>
            <label class="ui-label">新密码（至少 8 位）</label>
            <input v-model="pwd.new_password" type="password" class="ui-input" />
          </div>
          <div>
            <label class="ui-label">确认新密码</label>
            <input v-model="pwd.confirm" type="password" class="ui-input" />
          </div>
        </div>
      </div>
      <div class="ui-card-footer justify-end">
        <button type="submit" class="ui-btn ui-btn-primary">更新密码</button>
      </div>
    </form>
  </div>
</template>

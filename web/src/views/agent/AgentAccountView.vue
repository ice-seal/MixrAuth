<script setup lang="ts">
import { reactive, ref } from 'vue';
import {
  NCard,
  NGrid,
  NGridItem,
  NDescriptions,
  NDescriptionsItem,
  NTag,
  NForm,
  NFormItem,
  NInput,
  NButton,
  NScrollbar,
} from 'naive-ui';
import { agentApi } from '@/lib/http';
import { AGENT_CAP_LABELS, fmtYuan } from '@/lib/format';
import { useAppStore } from '@/stores/app';
import { notify } from '@/ui/toast';

const store = useAppStore();
const busy = ref(false);
const pwd = reactive({ old_password: '', new_password: '', confirm: '' });

async function changePassword() {
  if (pwd.new_password.length < 8) return notify.error('新密码至少 8 位');
  if (pwd.new_password !== pwd.confirm) return notify.error('两次输入的新密码不一致');
  busy.value = true;
  try {
    await agentApi.post('/password', { old_password: pwd.old_password, new_password: pwd.new_password });
    notify.success('密码修改成功');
    Object.assign(pwd, { old_password: '', new_password: '', confirm: '' });
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    busy.value = false;
  }
}
</script>

<template>
  <NScrollbar style="height: 100%;" content-style="min-height: 100%; display: flex; flex-direction: column; gap: 14px;">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">账号安全</h1>
        <p class="page-head-sub">查看当前代理身份权限并管理登录密码</p>
      </div>
    </div>

    <NGrid cols="1 l:2" responsive="screen" :x-gap="14" :y-gap="14">
      <NGridItem>
        <NCard title="代理身份信息" bordered class="eq-card">
          <template #header-extra>
            <NTag size="small" :bordered="false" type="info">L{{ store.agent?.level }} 级代理</NTag>
          </template>

          <NDescriptions bordered label-placement="top" :column="2" size="small" style="margin-bottom: 16px;">
            <NDescriptionsItem label="代理用户名">
              <span class="mono">{{ store.agent?.username }}</span>
            </NDescriptionsItem>
            <NDescriptionsItem label="昵称">{{ store.agent?.nickname || '未设置' }}</NDescriptionsItem>
            <NDescriptionsItem label="当前可用余额">
              <span class="mono text-success" style="font-weight: 600;">{{ fmtYuan(store.agent?.balance) }}</span>
            </NDescriptionsItem>
            <NDescriptionsItem label="下级代理上限">
              <span class="mono">{{ store.agent?.max_sub_agents ?? 0 }} 人</span>
            </NDescriptionsItem>
          </NDescriptions>

          <div>
            <div class="muted" style="font-size: 12.5px; margin-bottom: 8px;">已开通操作权限</div>
            <div class="flex-row" style="flex-wrap: wrap;">
              <NTag v-for="c in store.agent?.caps ?? []" :key="c" size="small" :bordered="false" type="info">
                {{ AGENT_CAP_LABELS[c] || c }}
              </NTag>
              <span v-if="!store.agent?.caps?.length" class="muted" style="font-size: 12.5px;">仅基础制卡与查卡</span>
            </div>
          </div>
        </NCard>
      </NGridItem>

      <NGridItem>
        <NCard title="修改登录密码" bordered class="eq-card">
          <NForm label-placement="top">
            <NFormItem label="原密码">
              <NInput v-model:value="pwd.old_password" type="password" show-password-on="click" placeholder="输入原密码" />
            </NFormItem>
            <NFormItem label="新密码（至少 8 位）">
              <NInput v-model:value="pwd.new_password" type="password" show-password-on="click" placeholder="输入新密码" />
            </NFormItem>
            <NFormItem label="确认新密码" :show-feedback="false">
              <NInput v-model:value="pwd.confirm" type="password" show-password-on="click" placeholder="再次输入新密码" />
            </NFormItem>
          </NForm>

          <template #footer>
            <div style="display: flex; justify-content: flex-end;">
              <NButton type="primary" :loading="busy" @click="changePassword">更新密码</NButton>
            </div>
          </template>
        </NCard>
      </NGridItem>
    </NGrid>
  </NScrollbar>
</template>

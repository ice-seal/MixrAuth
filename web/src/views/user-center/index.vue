<script setup lang="ts">
import type { FormInst, FormRules } from 'naive-ui'
import { KeyRound } from 'lucide-vue-next'
import { AGENT_CAP_LABELS, fmtTime, fmtYuan } from '@/lib/format'
import { consoleApi } from '@/service'
import { useAuthStore } from '@/store'
import { notify } from '@/ui/toast'

const authStore = useAuthStore()
const formRef = ref<FormInst | null>(null)
const form = reactive({ old_password: '', new_password: '', confirm: '' })
const formRules: FormRules = {
  old_password: [{ required: true, message: '请输入当前密码', trigger: ['blur', 'input'] }],
  new_password: [
    { required: true, message: '请输入新密码', trigger: ['blur', 'input'] },
    { min: 8, message: '新密码至少需要 8 位', trigger: ['blur', 'input'] },
  ],
  confirm: [
    { required: true, message: '请再次输入新密码', trigger: ['blur', 'input'] },
    {
      validator: (_rule, val: string) => (val === form.new_password ? true : new Error('两次输入的新密码不一致')),
      trigger: ['blur', 'input'],
    },
  ],
}
const busy = ref(false)

async function changePass() {
  try {
    await formRef.value?.validate()
  }
  catch {
    return
  }

  busy.value = true
  try {
    await consoleApi.post('/auth/password', {
      old_password: form.old_password,
      new_password: form.new_password,
    })
    notify.success('密码修改成功，请使用新密码重新登录')
    await authStore.logout()
  }
  catch (e: any) {
    notify.error(e.message)
  }
  finally {
    busy.value = false
  }
}
</script>

<template>
  <div class="page-flex">
    <div class="page-head">
      <div>
        <h1 class="page-head-title">账号与安全</h1>
        <p class="page-head-sub">查看当前登录身份、已分配权限与修改登录密码</p>
      </div>
    </div>

    <div class="grid-2-col" style="max-width: 1120px; align-items: stretch;">
      <n-card title="账号档案" bordered class="eq-card">
        <n-descriptions :column="1" label-placement="left" bordered size="small">
          <n-descriptions-item label="登录账号">
            <span class="mono">{{ authStore.userInfo?.username }}</span>
          </n-descriptions-item>
          <n-descriptions-item v-if="authStore.userInfo?.nickname && authStore.userInfo.nickname !== authStore.userInfo.username" label="显示昵称">
            {{ authStore.userInfo.nickname }}
          </n-descriptions-item>
          <n-descriptions-item label="身份角色">
            <n-tag size="small" :bordered="false" type="primary">{{ authStore.roleLabel }}</n-tag>
          </n-descriptions-item>
          <n-descriptions-item label="数据范围">
            {{ authStore.userInfo?.scope.type === 'all' ? '全站数据（含管理员直属与全部代理）' : '本人及名下代理子树' }}
          </n-descriptions-item>
          <n-descriptions-item v-if="authStore.isAgent && authStore.userInfo?.agent_profile" label="账户余额">
            <span class="mono text-primary" style="font-weight: 600;">{{ fmtYuan(authStore.userInfo.agent_profile.balance) }}</span>
          </n-descriptions-item>
          <n-descriptions-item v-if="authStore.isAgent && authStore.userInfo?.agent_profile" label="账号有效期">
            <span class="mono">{{ authStore.userInfo.agent_profile.expire_at ? fmtTime(authStore.userInfo.agent_profile.expire_at) : '长期有效' }}</span>
          </n-descriptions-item>
          <n-descriptions-item label="最近登录">
            <span class="mono">{{ fmtTime(authStore.userInfo?.last_login_at) }}</span>
          </n-descriptions-item>
          <n-descriptions-item v-if="authStore.isAgent" label="已开通能力">
            <div style="display: flex; flex-wrap: wrap; gap: 6px;">
              <n-tag
                v-for="cap in authStore.userInfo?.agent_profile?.caps ?? []"
                :key="cap"
                size="small"
                :bordered="false"
                type="info"
              >
                {{ AGENT_CAP_LABELS[cap] || cap }}
              </n-tag>
              <span v-if="(authStore.userInfo?.agent_profile?.caps?.length ?? 0) === 0" class="muted">仅基础制卡与查卡</span>
            </div>
          </n-descriptions-item>
        </n-descriptions>
        <template #footer>
          <span class="muted" style="font-size: 12px;">角色权限与数据范围由平台管理员统一分配</span>
        </template>
      </n-card>

      <n-card title="修改登录密码" bordered class="eq-card">
        <n-form ref="formRef" :model="form" :rules="formRules" label-placement="top" @submit.prevent="changePass">
          <n-form-item label="当前密码" path="old_password">
            <n-input v-model:value="form.old_password" type="password" show-password-on="click" placeholder="输入当前登录密码" />
          </n-form-item>
          <n-form-item label="新密码（至少 8 位）" path="new_password">
            <n-input v-model:value="form.new_password" type="password" show-password-on="click" placeholder="设置新的登录密码" />
          </n-form-item>
          <n-form-item label="确认新密码" path="confirm">
            <n-input v-model:value="form.confirm" type="password" show-password-on="click" placeholder="再次输入新密码" @keyup.enter="changePass" />
          </n-form-item>
        </n-form>
        <template #footer>
          <div class="flex-between">
            <span class="muted" style="font-size: 12px;">保存后将自动退出当前会话</span>
            <n-button type="primary" size="small" :loading="busy" @click="changePass">
              <template #icon>
                <n-icon :size="14"><KeyRound /></n-icon>
              </template>
              确认修改并重新登录
            </n-button>
          </div>
        </template>
      </n-card>
    </div>
  </div>
</template>

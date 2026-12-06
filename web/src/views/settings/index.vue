<script setup lang="ts">
import { ArrowRight, Download, Save, ShieldCheck } from 'lucide-vue-next';
import { consoleApi } from '@/service';
import { useAppStore, useAuthStore } from '@/store';
import { notify } from '@/ui/toast';

const router = useRouter();
const store = useAppStore();
const authStore = useAuthStore();
const canWriteSettings = computed(() => authStore.hasPerm('settings:write'));
const saving = ref(false);
const backingUp = ref(false);
const serverVersion = ref(authStore.userInfo?.version || '');

const form = reactive({
  brand_name: 'MixrAuth',
  site_url: '',
  login_captcha: 'auto' as 'off' | 'auto' | 'always',
  log_retention_days: 30,
  log_retention_op_days: 365,
});

onMounted(async () => {
  try {
    const s = await consoleApi.get<typeof form & { version?: string }>('/settings');
    Object.assign(form, {
      brand_name: s.brand_name,
      site_url: s.site_url,
      login_captcha: s.login_captcha,
      log_retention_days: s.log_retention_days,
      log_retention_op_days: s.log_retention_op_days,
    });
    if (s.version) serverVersion.value = s.version;
    store.setBrandName(s.brand_name);
    store.setSiteUrl(s.site_url);
  } catch (e: any) {
    notify.error(e.message || '加载系统设置失败');
  }
});

async function saveSettings() {
  if (!form.brand_name.trim()) {
    notify.error('品牌名称不能为空');
    return;
  }
  if (form.site_url.trim() && !/^https?:\/\/.+/i.test(form.site_url.trim())) {
    notify.error('站点域名需以 http:// 或 https:// 开头');
    return;
  }
  saving.value = true;
  try {
    const payload = {
      brand_name: form.brand_name.trim(),
      site_url: form.site_url.trim(),
      login_captcha: form.login_captcha,
      log_retention_days: Math.max(0, Math.floor(form.log_retention_days ?? 0)),
      log_retention_op_days: Math.max(0, Math.floor(form.log_retention_op_days ?? 0)),
    };
    const next = await consoleApi.put<typeof form & { version?: string }>('/settings', payload);
    Object.assign(form, {
      brand_name: next.brand_name,
      site_url: next.site_url,
      login_captcha: next.login_captcha,
      log_retention_days: next.log_retention_days,
      log_retention_op_days: next.log_retention_op_days,
    });
    if (next.version) serverVersion.value = next.version;
    store.setSiteUrl(next.site_url);
    store.setBrandName(next.brand_name);
    notify.success('设置已保存并实时生效（无需重启服务）');
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    saving.value = false;
  }
}

async function downloadBackup() {
  backingUp.value = true;
  try {
    await consoleApi.download('POST', '/backup/download', 'mixrauth-backup.db');
    notify.success('数据库热备快照已开始下载');
  } catch (e: any) {
    notify.error(e.message);
  } finally {
    backingUp.value = false;
  }
}
</script>

<template>
  <n-scrollbar style="height: 100%;" content-style="min-height: 100%; display: flex; flex-direction: column; gap: 18px; padding-bottom: 12px;">
    <div class="page-head">
      <div>
        <div class="flex-row" style="gap: 8px;">
          <h1 class="page-head-title">系统设置</h1>
          <n-tag v-if="serverVersion" size="small" :bordered="false" type="info" class="mono">v{{ serverVersion }}</n-tag>
        </div>
        <p class="page-head-sub">全局品牌、站点地址、验证码策略与日志留存配置，直写 SQLite 即时生效</p>
      </div>
      <div class="toolbar-group">
        <n-button v-if="canWriteSettings" type="primary" :loading="saving" @click="saveSettings">
          <template #icon><n-icon :size="14"><Save /></n-icon></template>
          保存更改
        </n-button>
      </div>
    </div>

    <n-alert v-if="!canWriteSettings" type="info" :bordered="false" :show-icon="false">
      当前账号为只读查看权限，仅具备系统设置写权限的超级管理员可修改平台配置或导出数据库备份。
    </n-alert>

    <!-- SwiftUI Inset Grouped Form（macOS System Settings 分组风格） -->
    <div class="sf-settings-stack">
      <!-- 分组 1：品牌与访问 -->
      <div>
        <div class="sf-section-label">品牌与站点访问</div>
        <div class="sf-grouped-list">
          <div class="sf-grouped-row">
            <div class="sf-row-meta">
              <div class="sf-row-title">品牌名称</div>
              <div class="sf-row-desc">显示在侧边栏标题、登录页与页脚版权</div>
            </div>
            <n-input
              v-model:value="form.brand_name"
              :maxlength="40"
              placeholder="如 MixrAuth"
              :disabled="!canWriteSettings"
              class="sf-row-input"
            />
          </div>

          <div class="sf-grouped-row">
            <div class="sf-row-meta">
              <div class="sf-row-title">站点访问域名</div>
              <div class="sf-row-desc">用于生成 C++17 SDK 接入片段与客户端回调地址</div>
            </div>
            <n-input
              v-model:value="form.site_url"
              placeholder="如 https://auth.mixrnet.com"
              :disabled="!canWriteSettings"
              class="sf-row-input sf-row-input-wide mono"
            />
          </div>

          <div class="sf-grouped-row sf-row-wrap">
            <div class="sf-row-meta">
              <div class="sf-row-title">登录图形验证码</div>
              <div class="sf-row-desc">推荐「自动」模式：同一来源连续输错 3 次后触发</div>
            </div>
            <n-radio-group v-model:value="form.login_captcha" size="small" :disabled="!canWriteSettings">
              <n-radio-button value="auto">自动</n-radio-button>
              <n-radio-button value="always">始终开启</n-radio-button>
              <n-radio-button value="off">关闭</n-radio-button>
            </n-radio-group>
          </div>
        </div>
      </div>

      <!-- 分组 2：日志留存周期 -->
      <div>
        <div class="sf-section-label">日志留存策略（填 0 表示永久留存）</div>
        <div class="sf-grouped-list">
          <div class="sf-grouped-row">
            <div class="sf-row-meta">
              <div class="sf-row-title">业务日志留存天数</div>
              <div class="sf-row-desc">客户端登录、心跳、解绑与业务事件自动清理周期</div>
            </div>
            <n-input-number
              v-model:value="form.log_retention_days"
              :min="0"
              :max="3650"
              :disabled="!canWriteSettings"
              style="width: 140px;"
            >
              <template #suffix>天</template>
            </n-input-number>
          </div>

          <div class="sf-grouped-row">
            <div class="sf-row-meta">
              <div class="sf-row-title">操作审计日志留存天数</div>
              <div class="sf-row-desc">管理员与代理商制卡、封禁、资金划转等审计记录保留时长</div>
            </div>
            <n-input-number
              v-model:value="form.log_retention_op_days"
              :min="0"
              :max="3650"
              :disabled="!canWriteSettings"
              style="width: 140px;"
            >
              <template #suffix>天</template>
            </n-input-number>
          </div>
        </div>
      </div>

      <!-- 分组 3：数据备份与账号安全 -->
      <div>
        <div class="sf-section-label">数据备份与安全</div>
        <div class="sf-grouped-list">
          <div v-if="canWriteSettings" class="sf-grouped-row sf-row-wrap">
            <div class="sf-row-meta">
              <div class="sf-row-title flex-row" style="gap: 8px;">
                <span>SQLite 单库一致性热备快照</span>
                <n-tag size="tiny" :bordered="false" class="mono">WAL</n-tag>
              </div>
              <div class="sf-row-desc">
                在线导出包含应用、独立 P-256 密钥、卡密与代理账本的完整 .db 快照，不中断客户端验签（静态资源位于 <code class="mono">data/blobs/</code>）。
              </div>
            </div>
            <n-button size="small" secondary type="primary" :loading="backingUp" @click="downloadBackup">
              <template #icon><n-icon :size="14"><Download /></n-icon></template>
              下载 .db 快照
            </n-button>
          </div>

          <div class="sf-grouped-row sf-row-wrap">
            <div class="sf-row-meta flex-row" style="gap: 12px;">
              <span class="kpi-icon-badge is-primary" style="width: 34px; height: 34px; border-radius: 10px;">
                <n-icon :size="17"><ShieldCheck /></n-icon>
              </span>
              <div class="sf-row-meta">
                <div class="sf-row-title flex-row" style="gap: 8px;">
                  <span>个人账号与密码安全</span>
                  <n-tag size="tiny" :bordered="false" type="primary">{{ authStore.roleLabel }}</n-tag>
                </div>
                <div class="sf-row-desc">
                  当前登录 <strong class="mono">{{ authStore.userInfo?.username }}</strong> · 资料查看、登录密码修改已统一收口至「账号与安全」
                </div>
              </div>
            </div>
            <n-button size="small" secondary @click="router.push('/user-center')">
              前往账号与安全
              <template #icon><n-icon :size="14"><ArrowRight /></n-icon></template>
            </n-button>
          </div>
        </div>
      </div>
    </div>
  </n-scrollbar>
</template>

<style scoped>
.sf-settings-stack {
  width: 100%;
  max-width: 840px;
  display: flex;
  flex-direction: column;
  gap: 20px;
}

.sf-row-input {
  width: 240px;
  flex-shrink: 0;
}

.sf-row-input-wide {
  width: 300px;
}

.sf-row-wrap {
  flex-wrap: wrap;
}

@media (max-width: 640px) {
  .sf-grouped-row {
    flex-direction: column;
    align-items: flex-start;
    gap: 10px;
  }
  .sf-row-input,
  .sf-row-input-wide {
    width: 100%;
  }
}
</style>

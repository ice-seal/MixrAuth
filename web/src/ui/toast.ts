import { computed, ref } from 'vue';
import { createDiscreteApi, darkTheme, lightTheme, zhCN, dateZhCN, type ConfigProviderProps } from 'naive-ui';
import { YINGQING_DARK, YINGQING_LIGHT } from '@/theme/yingqing';

const isDarkRef = ref(localStorage.getItem('mixrauth_theme') === 'dark');

export function syncDiscreteTheme(isDark: boolean) {
  isDarkRef.value = isDark;
}

const configProviderPropsRef = computed<ConfigProviderProps>(() => ({
  theme: isDarkRef.value ? darkTheme : lightTheme,
  themeOverrides: isDarkRef.value ? YINGQING_DARK : YINGQING_LIGHT,
  locale: zhCN,
  dateLocale: dateZhCN,
}));

export const { message, dialog, loadingBar } = createDiscreteApi(
  ['message', 'dialog', 'loadingBar'],
  { configProviderProps: configProviderPropsRef },
);

export const notify = {
  success: (msg: string) => message.success(msg, { duration: 2600 }),
  error: (msg: string) => message.error(msg, { duration: 4200 }),
  info: (msg: string) => message.info(msg, { duration: 2800 }),
  warning: (msg: string) => message.warning(msg, { duration: 3500 }),
};

export function confirmAction(opts: {
  title: string;
  message: string;
  confirmText?: string;
  danger?: boolean;
}): Promise<boolean> {
  return new Promise((resolve) => {
    let settled = false;
    const done = (ok: boolean) => {
      if (settled) return;
      settled = true;
      resolve(ok);
    };
    const fn = opts.danger ? dialog.error : dialog.warning;
    fn({
      title: opts.title,
      content: opts.message,
      positiveText: opts.confirmText ?? '确认',
      negativeText: '取消',
      style: { width: '420px' },
      onPositiveClick: () => done(true),
      onNegativeClick: () => done(false),
      onClose: () => done(false),
      onMaskClick: () => done(false),
      onEsc: () => done(false),
    });
  });
}

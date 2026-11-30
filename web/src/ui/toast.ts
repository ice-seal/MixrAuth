import { reactive } from 'vue';

export interface ToastItem {
  id: number;
  tone: 'success' | 'error' | 'info';
  message: string;
}

export interface ConfirmState {
  open: boolean;
  title: string;
  message: string;
  confirmText: string;
  danger: boolean;
  resolve: ((ok: boolean) => void) | null;
}

let nextId = 1;
export const toastState = reactive<{ items: ToastItem[] }>({ items: [] });

export const confirmState = reactive<ConfirmState>({
  open: false,
  title: '',
  message: '',
  confirmText: '确认',
  danger: false,
  resolve: null,
});

function push(tone: ToastItem['tone'], message: string, duration = 3200) {
  const id = nextId++;
  toastState.items.push({ id, tone, message });
  setTimeout(() => {
    const idx = toastState.items.findIndex((i) => i.id === id);
    if (idx >= 0) toastState.items.splice(idx, 1);
  }, duration);
}

export const notify = {
  success: (msg: string) => push('success', msg),
  error: (msg: string) => push('error', msg, 4500),
  info: (msg: string) => push('info', msg),
};

export function confirmAction(opts: { title: string; message: string; confirmText?: string; danger?: boolean }): Promise<boolean> {
  return new Promise((resolve) => {
    confirmState.title = opts.title;
    confirmState.message = opts.message;
    confirmState.confirmText = opts.confirmText ?? '确认';
    confirmState.danger = Boolean(opts.danger);
    confirmState.resolve = resolve;
    confirmState.open = true;
  });
}

export function resolveConfirm(result: boolean): void {
  const fn = confirmState.resolve;
  confirmState.open = false;
  confirmState.resolve = null;
  fn?.(result);
}

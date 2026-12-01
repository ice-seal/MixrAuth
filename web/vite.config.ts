import { resolve } from 'node:path'
import { defineConfig, loadEnv } from 'vite'
import { createVitePlugins } from './build/plugins'

export default defineConfig(({ mode }) => {
  const env = loadEnv(mode, __dirname, '') as ImportMetaEnv

  return {
    base: env.VITE_BASE_URL || '/',
    plugins: createVitePlugins(),
    resolve: {
      alias: {
        '@': resolve(__dirname, 'src'),
      },
    },
    server: {
      host: '0.0.0.0',
      proxy: {
        '/console/api': { target: 'http://127.0.0.1:8080', changeOrigin: true },
        '/install/api': { target: 'http://127.0.0.1:8080', changeOrigin: true },
        '/api': { target: 'http://127.0.0.1:8080', changeOrigin: true },
        '/health': { target: 'http://127.0.0.1:8080', changeOrigin: true },
      },
    },
    build: {
      target: 'esnext',
      reportCompressedSize: false,
      rollupOptions: {
        output: {
          manualChunks: {
            'vue-vendor': ['vue', 'vue-router', 'pinia'],
            'naive-ui': ['naive-ui', 'pro-naive-ui'],
            echarts: ['echarts'],
          },
        },
      },
    },
    optimizeDeps: {
      include: ['echarts'],
    },
  }
})

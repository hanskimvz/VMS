import { fileURLToPath, URL } from 'node:url'

import { defineConfig } from 'vite'
import vue from '@vitejs/plugin-vue'
import vueDevTools from 'vite-plugin-vue-devtools'

// https://vite.dev/config/
export default defineConfig({
  plugins: [
    vue(),
    vueDevTools(),
  ],
  resolve: {
    alias: {
      '@': fileURLToPath(new URL('./src', import.meta.url)),
    },
  },
  server: {
    port: 5173,
    proxy: {
      // 개발 서버에서 엔진 API(REST + WebSocket)를 같은 출처로 쓴다.
      // 배포 시에는 엔진이 정적 파일과 /api 를 함께 내려주므로 프록시가 필요 없다.
      '/api': {
        target: process.env.VMS_ENGINE_URL ?? 'http://127.0.0.1:8600',
        changeOrigin: true,
        ws: true,
      },
    },
  },
})

import { defineConfig } from 'vite'
import react from '@vitejs/plugin-react'

export default defineConfig({
  plugins: [react()],
  // check-web-bundle reports raw and gzip sizes. Size alone does not gate releases.
  build: { manifest: true, chunkSizeWarningLimit: Infinity },
  server: {
    port: 5173,
    proxy: {
      '/api': 'http://127.0.0.1:9090',
      '/ws': { target: 'ws://127.0.0.1:9090', ws: true },
    },
  },
})

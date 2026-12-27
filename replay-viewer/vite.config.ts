import { defineConfig, loadEnv } from 'vite';
import react from '@vitejs/plugin-react';

export default defineConfig(({ mode }) => {
  const envFile = loadEnv(mode, '.', 'VITE_');
  const procEnv = (globalThis as { process?: { env?: Record<string, string | undefined> } }).process?.env;
  const basePath = procEnv?.VITE_BASE_PATH || envFile.VITE_BASE_PATH || './';

  return {
    // Relative base works out of the box on both Vercel root ("/") and GitHub Pages subpaths ("/<repo>/").
    // Override via VITE_BASE_PATH (e.g. "/my-repo/") if an explicit absolute base path is preferred.
    base: basePath,
    plugins: [react()],
    server: {
      port: 5173,
      open: false,
    },
  };
});

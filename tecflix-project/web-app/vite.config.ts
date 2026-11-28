import react from "@vitejs/plugin-react";
import { defineConfig } from "vitest/config";

export default defineConfig({
  plugins: [react()],
  server: { port: 5173, host: true },
  test: {
    environment: "jsdom",
    setupFiles: ["./src/pruebas/configuracion.ts"],
    css: false,
    coverage: {
      provider: "v8",
      include: ["src/**/*.{ts,tsx}"],
      exclude: ["src/pruebas/**", "src/main.tsx", "src/vite-env.d.ts"],
      reporter: ["text-summary", "text", "lcov"],
      // SPEC 12.1: cobertura mínima de 90 %.
      thresholds: { lines: 90, statements: 90, functions: 90, branches: 80 },
    },
  },
});

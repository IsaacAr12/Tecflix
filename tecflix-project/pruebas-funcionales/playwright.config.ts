// Pruebas funcionales de Tecflix (SPEC 25) contra despliegue/dos-nodos-local.compose.yml.
//   docker compose -f ../despliegue/dos-nodos-local.compose.yml up -d --build --wait
//   npm ci && npx playwright install --with-deps chrome && npm test
import { defineConfig, devices } from "@playwright/test";

const enCi = !!process.env.CI;

export default defineConfig({
  testDir: "./pruebas",
  globalSetup: "./pruebas/preparacion-global.ts",
  // Cada prueba crea sus propios usuarios (nombres aleatorios), así que pueden correr en paralelo.
  fullyParallel: true,
  workers: enCi ? 3 : undefined,
  retries: enCi ? 1 : 0,
  // La transcodificación de los videos de prueba (5 s, 360p) tarda unos segundos por video.
  timeout: 180_000,
  expect: { timeout: 15_000 },
  reporter: enCi ? [["list"], ["html", { open: "never" }]] : [["list"], ["html", { open: "on-failure" }]],
  use: {
    baseURL: process.env.URL_WEB ?? "http://localhost:5173",
    trace: "retain-on-failure",
    screenshot: "only-on-failure",
    video: "retain-on-failure",
  },
  projects: [
    {
      // Google Chrome (no el Chromium de Playwright): Chromium no trae los códecs H.264/AAC que
      // necesita el reproductor. En el CI: npx playwright install --with-deps chrome
      name: "chromium",
      use: { ...devices["Desktop Chrome"], channel: "chrome" },
      testIgnore: /failover\.spec\.ts/,
    },
    {
      // Detiene contenedores: corre al final, sola, para no afectar a las demás.
      name: "failover",
      use: { ...devices["Desktop Chrome"], channel: "chrome" },
      testMatch: /failover\.spec\.ts/,
      dependencies: ["chromium"],
      fullyParallel: false,
    },
  ],
});

// Pruebas funcionales de Tecflix (SPEC 25). Corren contra el sistema levantado con
// despliegue/dos-nodos-local.compose.yml (dos "máquinas" en una):
//   docker compose -f ../despliegue/dos-nodos-local.compose.yml up -d --build
//   npm ci && npx playwright install --with-deps chromium
//   npm test                      # sin las de failover
//   npm run test:failover         # también failover.spec.ts (detiene contenedores)
import { defineConfig, devices } from "@playwright/test";

const failover = process.env.TECFLIX_PRUEBAS_FAILOVER === "1";

export default defineConfig({
  testDir: "./pruebas",
  globalSetup: "./global-setup.ts",
  // Subir y transcodificar lleva varios segundos por video.
  timeout: 180_000,
  expect: { timeout: 30_000 },
  fullyParallel: true,
  workers: process.env.CI ? 2 : undefined,
  retries: process.env.CI ? 1 : 0,
  forbidOnly: !!process.env.CI,
  reporter: [["list"], ["html", { open: "never" }]],
  use: {
    baseURL: process.env.TECFLIX_URL_WEB ?? "http://localhost:5173",
    trace: "retain-on-failure",
    screenshot: "only-on-failure",
    video: process.env.CI ? "retain-on-failure" : "off",
    // Para usar un Chrome ya instalado en lugar del que descarga Playwright.
    ...(process.env.TECFLIX_CHROME ? { launchOptions: { executablePath: process.env.TECFLIX_CHROME } } : {}),
  },
  projects: [
    { name: "chromium", use: { ...devices["Desktop Chrome"] }, testIgnore: /failover\.spec\.ts/ },
    // Detiene contenedores: corre solo, después de las demás, para no afectarlas.
    ...(failover
      ? [{ name: "failover", use: { ...devices["Desktop Chrome"] }, testMatch: /failover\.spec\.ts/, dependencies: ["chromium"], fullyParallel: false }]
      : []),
  ],
});

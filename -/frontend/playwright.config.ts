import { defineConfig, devices } from "@playwright/test";

// Pruebas funcionales (Playwright) contra la aplicacion real en un navegador.
// El backend se simula con MSW (VITE_USE_MOCKS=true): asi la prueba es rapida y corre en el pipeline sin levantar Docker.
const port = 5173;

export default defineConfig({
  testDir: "./e2e",
  timeout: 30_000,
  expect: { timeout: 7_000 },
  fullyParallel: true,
  forbidOnly: Boolean(process.env.CI),
  retries: process.env.CI ? 1 : 0,
  reporter: process.env.CI ? [["github"], ["html", { open: "never" }]] : "list",
  use: { baseURL: `http://localhost:${port}`, trace: "retain-on-failure" },
  projects: [{ name: "chromium", use: { ...devices["Desktop Chrome"] } }],
  webServer: {
    command: `npm run dev -- --port ${port} --strictPort`,
    url: `http://localhost:${port}`,
    reuseExistingServer: !process.env.CI,
    env: { VITE_USE_MOCKS: "true" },
    timeout: 60_000,
  },
});

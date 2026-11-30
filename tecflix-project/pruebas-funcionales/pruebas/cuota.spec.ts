// SPEC 25.2: la cuota en el cliente y en el API. dos-nodos-local.compose.yml usa una cuota de
// 20 MB (25.1) para probarlo sin archivos enormes.
import { expect, test } from "@playwright/test";
import { VIDEOS, registrarPorApi, sesionDirecta, usadoBytes } from "./apoyo";

test("un archivo más grande que la cuota se rechaza antes de enviarlo", async ({ page, request }) => {
  const usuario = await registrarPorApi(request);
  await sesionDirecta(page, usuario);
  let subidas = 0;
  page.on("request", (r) => {
    if (r.method() === "POST" && new URL(r.url()).pathname === "/videos") subidas++;
  });
  await page.getByRole("link", { name: "Subir video" }).click();
  await expect(page.getByText(/Espacio disponible/)).toBeVisible();
  await page.getByLabel("Título").fill("Demasiado grande");
  await page.getByLabel(/^Archivo/).setInputFiles(VIDEOS.grande);
  await page.getByRole("button", { name: "Subir" }).click();
  await expect(page.getByRole("alert")).toHaveText("El archivo es más grande que el espacio que le queda en su cuota");
  expect(subidas).toBe(0);
});

test("dos subidas que juntas superan la cuota: el API rechaza una", async ({ browser, request }) => {
  const usuario = await registrarPorApi(request);
  // Dos pestañas que leyeron la cuota ANTES de subir: el aviso del cliente no las detiene y
  // decide la reserva atómica del API (SPEC 6.9).
  const contexto = await browser.newContext();
  const paginas = [await contexto.newPage(), await contexto.newPage()];
  for (const [i, pagina] of paginas.entries()) {
    await sesionDirecta(pagina, usuario);
    await pagina.getByRole("link", { name: "Subir video" }).click();
    await expect(pagina.getByText(/Espacio disponible/)).toBeVisible();
    await pagina.getByLabel("Título").fill(`Mitad ${i + 1}`);
    await pagina.getByLabel(/^Archivo/).setInputFiles(VIDEOS.mediano);
  }
  await Promise.all(paginas.map((p) => p.getByRole("button", { name: "Subir" }).click()));

  // Una vuelve al listado y la otra muestra el mensaje del API.
  await expect
    .poll(async () => {
      const enListado = await Promise.all(paginas.map((p) => p.getByRole("heading", { name: "Videos" }).isVisible()));
      const conError = await Promise.all(paginas.map((p) => p.getByRole("alert").isVisible()));
      return `${enListado.filter(Boolean).length}-${conError.filter(Boolean).length}`;
    }, { timeout: 120_000 })
    .toBe("1-1");
  const rechazada = (await paginas[0].getByRole("alert").isVisible()) ? paginas[0] : paginas[1];
  await expect(rechazada.getByRole("alert")).toHaveText(/cuota|espacio disponible/i);
  const usado = await usadoBytes(request, usuario);
  expect(usado).toBeGreaterThan(0);
  expect(usado).toBeLessThanOrEqual(20 * 1024 * 1024);
  await contexto.close();
});

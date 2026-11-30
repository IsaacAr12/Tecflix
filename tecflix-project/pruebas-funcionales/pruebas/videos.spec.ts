// Ciclo de vida de un video (SPEC 25.2): subir -> procesando -> listo, reproducir, editar y
// eliminar; la cuota baja al subir y se libera al eliminar.
import { expect, test } from "@playwright/test";
import { VIDEO_CORTO, crearUsuario, cuotaUsada, entrarComo, tamano, tarjeta } from "./ayudas";

test("subir, reproducir, editar y eliminar un video", async ({ page, request }) => {
  const usuario = await crearUsuario(request);
  await entrarComo(page, usuario, "/subir");
  const titulo = `Clase de árboles B ${Date.now()}`;

  await page.getByLabel("Título").fill(titulo);
  await page.getByLabel("Tema").fill("Estructuras de datos");
  await page.getByLabel("Etiquetas (separadas por coma)").fill("btree, disco");
  await page.getByLabel("Visibilidad").selectOption("publico");
  await page.getByLabel(/^Archivo/).setInputFiles(VIDEO_CORTO);
  await page.getByRole("button", { name: "Subir" }).click();

  // Vuelve a la lista: primero "Procesando" y, sin recargar (la lista consulta cada 3 s), "Listo".
  await expect(page).toHaveURL(/\/$/);
  const fila = tarjeta(page, titulo);
  await expect(fila).toBeVisible();
  await expect(fila.getByText(/Procesando|Listo/)).toBeVisible();
  await expect(fila.getByText("Listo")).toBeVisible({ timeout: 150_000 });
  expect(await cuotaUsada(request, usuario)).toBe(tamano(VIDEO_CORTO));

  // Reproducir: el <video> avanza.
  await fila.getByRole("link", { name: titulo }).click();
  await expect(page.getByRole("heading", { name: titulo })).toBeVisible();
  const video = page.locator("video");
  await expect(video).toBeVisible();
  await video.evaluate((elemento: HTMLVideoElement) => {
    elemento.muted = true;
    return elemento.play().catch(() => undefined);  // si todavía carga, Shaka lo reproduce al estar listo
  });
  await expect.poll(() => video.evaluate((elemento: HTMLVideoElement) => elemento.currentTime), { timeout: 30_000 })
    .toBeGreaterThan(1);

  // Editar título y etiquetas.
  const nuevoTitulo = `${titulo} (editado)`;
  await page.getByRole("button", { name: "Editar" }).click();
  await page.getByLabel("Título").fill(nuevoTitulo);
  await page.getByLabel("Etiquetas (separadas por coma)").fill("btree, indices");
  await page.getByRole("button", { name: "Guardar" }).click();
  await expect(page.getByRole("heading", { name: nuevoTitulo })).toBeVisible();
  await expect(page.getByText("Etiquetas: btree, indices")).toBeVisible();

  // Eliminar con confirmación: la cuota vuelve a 0.
  await page.getByRole("button", { name: "Eliminar", exact: true }).click();
  await page.getByRole("button", { name: "No", exact: true }).click();
  await expect(page.getByRole("heading", { name: nuevoTitulo })).toBeVisible();
  await page.getByRole("button", { name: "Eliminar", exact: true }).click();
  await page.getByRole("button", { name: "Sí, eliminar" }).click();
  await expect(page).toHaveURL(/\/$/);
  await expect(tarjeta(page, nuevoTitulo)).toHaveCount(0);
  await expect.poll(() => cuotaUsada(request, usuario)).toBe(0);
});

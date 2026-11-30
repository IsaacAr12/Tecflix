// SPEC 25.2: subir, ver el procesamiento, reproducir, editar, eliminar y la cuota.
import { expect, test } from "@playwright/test";
import { esperarListo, nombreNuevo, registrarPorApi, sesionDirecta, subirPorLaWeb, tarjeta, usadoBytes } from "./apoyo";

test("ciclo completo de un video", async ({ page, request }) => {
  const usuario = await registrarPorApi(request);
  await sesionDirecta(page, usuario);
  expect(await usadoBytes(request, usuario)).toBe(0);

  // Subir: aparece "Procesando" y luego pasa a "Listo".
  const titulo = `Clase ${nombreNuevo()}`;
  await subirPorLaWeb(page, { titulo, tema: "Árboles B", etiquetas: "btree, disco" });
  await expect(tarjeta(page, titulo)).toBeVisible();
  await esperarListo(page, titulo);
  const usado = await usadoBytes(request, usuario);
  expect(usado).toBeGreaterThan(0);  // la cuota bajó al subir
  await expect(page.getByLabel("Cuota usada")).toBeVisible();

  // Reproducir: el <video> avanza.
  await tarjeta(page, titulo).getByRole("link", { name: titulo }).click();
  await expect(page.getByRole("heading", { name: titulo })).toBeVisible();
  const video = page.locator("video");
  await video.evaluate((v: HTMLVideoElement) => {
    v.muted = true;
    return v.play();
  });
  await expect.poll(() => video.evaluate((v: HTMLVideoElement) => v.currentTime), { timeout: 30_000 }).toBeGreaterThan(1);

  // Editar título y etiquetas.
  const nuevoTitulo = `${titulo} (editado)`;
  await page.getByRole("button", { name: "Editar" }).click();
  await page.getByLabel("Título").fill(nuevoTitulo);
  await page.getByLabel("Etiquetas (separadas por coma)").fill("btree, indices, disco");
  await page.getByRole("button", { name: "Guardar" }).click();
  await expect(page.getByRole("heading", { name: nuevoTitulo })).toBeVisible();
  await expect(page.getByText("Etiquetas: btree, indices, disco")).toBeVisible();

  // Eliminar con confirmación: la cuota vuelve a 0.
  await page.getByRole("button", { name: "Eliminar" }).click();
  await page.getByRole("button", { name: "No", exact: true }).click();  // cancelar no borra
  await expect(page.getByRole("heading", { name: nuevoTitulo })).toBeVisible();
  await page.getByRole("button", { name: "Eliminar" }).click();
  await page.getByRole("button", { name: "Sí, eliminar" }).click();
  await expect(page.getByRole("heading", { name: "Videos" })).toBeVisible();
  await expect(tarjeta(page, nuevoTitulo)).toHaveCount(0);
  await expect.poll(() => usadoBytes(request, usuario)).toBe(0);
});

test("eliminar desde el listado pide confirmación", async ({ page, request }) => {
  const usuario = await registrarPorApi(request);
  await sesionDirecta(page, usuario);
  const titulo = `Para borrar ${nombreNuevo()}`;
  await subirPorLaWeb(page, { titulo, visibilidad: "Privado" });
  await esperarListo(page, titulo);
  await tarjeta(page, titulo).getByRole("button", { name: `Eliminar ${titulo}` }).click();
  await tarjeta(page, titulo).getByRole("button", { name: "Sí, eliminar" }).click();
  await expect(tarjeta(page, titulo)).toHaveCount(0);
  await expect.poll(() => usadoBytes(request, usuario)).toBe(0);
});

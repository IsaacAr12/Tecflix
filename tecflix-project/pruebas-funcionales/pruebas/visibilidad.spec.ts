// SPEC 25.2: un video privado solo lo ve su autor; al hacerlo público lo ven los demás, pero
// sin "Editar" ni "Eliminar".
import { expect, test } from "@playwright/test";
import { esperarListo, nombreNuevo, registrarPorApi, sesionDirecta, subirPorLaWeb, tarjeta } from "./apoyo";

test("privado y público", async ({ browser, request }) => {
  const autor = await registrarPorApi(request);
  const otro = await registrarPorApi(request);
  const contextoAutor = await browser.newContext();
  const contextoOtro = await browser.newContext();
  const paginaAutor = await contextoAutor.newPage();
  const paginaOtro = await contextoOtro.newPage();

  await sesionDirecta(paginaAutor, autor);
  const titulo = `Visibilidad ${nombreNuevo()}`;
  await subirPorLaWeb(paginaAutor, { titulo, visibilidad: "Privado" });
  await esperarListo(paginaAutor, titulo);
  await expect(tarjeta(paginaAutor, titulo).locator(".meta").filter({ hasText: "Privado" })).toBeVisible();
  await tarjeta(paginaAutor, titulo).getByRole("link", { name: titulo }).click();
  const ruta = new URL(paginaAutor.url()).pathname;

  // El otro usuario no lo ve ni en la lista ni entrando directo.
  await sesionDirecta(paginaOtro, otro);
  await expect(tarjeta(paginaOtro, titulo)).toHaveCount(0);
  await paginaOtro.goto(ruta);
  await expect(paginaOtro.getByRole("alert")).toHaveText(/no existe/i);

  // El autor lo hace público.
  await paginaAutor.getByRole("button", { name: "Editar" }).click();
  await paginaAutor.getByLabel("Visibilidad").selectOption({ label: "Público" });
  await paginaAutor.getByRole("button", { name: "Guardar" }).click();
  await expect(paginaAutor.locator(".meta").filter({ hasText: "Público" })).toBeVisible();

  // Ahora sí lo ve, pero no puede editarlo ni eliminarlo. La caché de autorización de Streaming
  // puede tardar hasta 5 s en enterarse (SPEC 22, O1).
  await expect(async () => {
    await paginaOtro.goto(ruta);
    await expect(paginaOtro.getByRole("heading", { name: titulo })).toBeVisible({ timeout: 2_000 });
  }).toPass({ timeout: 30_000 });
  await expect(paginaOtro.getByRole("button", { name: "Editar" })).toHaveCount(0);
  await expect(paginaOtro.getByRole("button", { name: "Eliminar" })).toHaveCount(0);
  await paginaOtro.goto("/");
  await expect(tarjeta(paginaOtro, titulo)).toBeVisible();
  await expect(tarjeta(paginaOtro, titulo).getByRole("button", { name: /Eliminar/ })).toHaveCount(0);

  await contextoAutor.close();
  await contextoOtro.close();
});

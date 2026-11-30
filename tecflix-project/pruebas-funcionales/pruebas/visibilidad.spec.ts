// Visibilidad (SPEC 25.2): un video privado solo lo ve su autor; al hacerlo público lo ven los
// demás, pero sin "Editar" ni "Eliminar".
import { expect, test } from "@playwright/test";
import { API, crearUsuario, entrarComo, esperarProcesado, subirPorApi, tarjeta } from "./ayudas";

test("un video privado no lo ve otro usuario hasta que se hace público", async ({ browser, request }) => {
  const autor = await crearUsuario(request, "autor");
  const otro = await crearUsuario(request, "otro");
  const titulo = `Privado ${Date.now()}`;
  const id = await subirPorApi(request, autor, titulo, { visibilidad: "privado" });
  expect(await esperarProcesado(request, autor, id)).toBe("listo");

  const paginaOtro = await (await browser.newContext()).newPage();
  await entrarComo(paginaOtro, otro);
  await expect(paginaOtro.getByRole("heading", { name: "Videos", exact: true })).toBeVisible();
  await expect(tarjeta(paginaOtro, titulo)).toHaveCount(0);
  await paginaOtro.goto(`/videos/${id}`);
  await expect(paginaOtro.getByRole("alert")).toContainText(/no existe|acceso|permiso/i);

  // El autor lo hace público desde la interfaz.
  const paginaAutor = await (await browser.newContext()).newPage();
  await entrarComo(paginaAutor, autor, `/videos/${id}`);
  await paginaAutor.getByRole("button", { name: "Editar" }).click();
  await paginaAutor.getByLabel("Visibilidad").selectOption("publico");
  await paginaAutor.getByRole("button", { name: "Guardar" }).click();
  await expect(paginaAutor.getByText(/· Público/)).toBeVisible();

  await paginaOtro.goto(`/videos/${id}`);
  await expect(paginaOtro.getByRole("heading", { name: titulo })).toBeVisible();
  await expect(paginaOtro.getByRole("button", { name: "Editar" })).toHaveCount(0);
  await expect(paginaOtro.getByRole("button", { name: "Eliminar" })).toHaveCount(0);

  // Limpieza.
  await request.delete(`${API.streaming}/videos/${id}`, { headers: { "X-Usuario-Id": String(autor.id) } });
});

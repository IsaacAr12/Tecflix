// SPEC 25.2: orden por título, autor y fecha en los dos sentidos, y paginación. Los videos se
// crean directo en Metadata (sin archivos): esta prueba trata del listado, no de la subida.
// Son privados, así que solo los ve su autor; los públicos de otras pruebas se ignoran.
import { expect, test, type Page } from "@playwright/test";
import { crearVideoListo, nombreNuevo, registrarPorApi, sesionDirecta } from "./apoyo";

async function titulosVisibles(page: Page, prefijo: string): Promise<string[]> {
  await expect(page.getByRole("list").getByRole("heading").first()).toBeVisible();
  const titulos = await page.getByRole("list").getByRole("heading").allTextContents();
  return titulos.filter((t) => t.startsWith(prefijo));
}

test("orden y paginación", async ({ page, request }) => {
  const usuario = await registrarPorApi(request);
  const prefijo = `L${nombreNuevo("lst")} `;
  // 12 videos: con 10 por página hay al menos dos páginas.
  const letras = ["k", "b", "l", "a", "j", "c", "i", "d", "h", "e", "g", "f"];
  for (const letra of letras) await crearVideoListo(request, usuario, `${prefijo}${letra}`);
  await sesionDirecta(page, usuario);

  const ordenar = page.getByLabel("Ordenar por");
  const direccion = page.getByLabel("Dirección");

  // Fecha descendente (por defecto): el último creado primero.
  let titulos = await titulosVisibles(page, prefijo);
  expect(titulos[0]).toBe(`${prefijo}f`);

  await ordenar.selectOption("titulo");
  await direccion.selectOption("asc");
  await expect.poll(async () => (await titulosVisibles(page, prefijo))[0]).toBe(`${prefijo}a`);
  titulos = await titulosVisibles(page, prefijo);
  expect(titulos).toEqual([...titulos].sort((a, b) => a.localeCompare(b, "es")));

  await direccion.selectOption("desc");
  await expect.poll(async () => (await titulosVisibles(page, prefijo))[0]).toBe(`${prefijo}l`);

  // Fecha ascendente: el primero creado ("k") aparece antes que el último ("f").
  await ordenar.selectOption("fecha");
  await direccion.selectOption("asc");
  await expect.poll(async () => {
    const t = await titulosVisibles(page, prefijo);
    return t.indexOf(`${prefijo}k`) !== -1 && (t.indexOf(`${prefijo}f`) === -1 || t.indexOf(`${prefijo}k`) < t.indexOf(`${prefijo}f`));
  }).toBe(true);
  await page.getByRole("button", { name: "Siguiente" }).click();
  const paginacion = page.getByRole("navigation", { name: "Paginación" });
  await expect(paginacion).toContainText("Página 2 de");
  // Cambiar el orden vuelve a la página 1.
  await ordenar.selectOption("autor");
  await expect(paginacion).toContainText("Página 1 de");
  await expect(page.getByRole("button", { name: "Anterior" })).toBeDisabled();

  // Recorrer todas las páginas por título encuentra los 12 videos, cada uno una vez.
  await ordenar.selectOption("titulo");
  await direccion.selectOption("asc");
  const vistos: string[] = [];
  for (;;) {
    await expect(page.getByRole("list").getByRole("heading").first()).toBeVisible();
    vistos.push(...(await titulosVisibles(page, prefijo)));
    const siguiente = page.getByRole("button", { name: "Siguiente" });
    if (await siguiente.isDisabled()) break;
    const texto = await paginacion.textContent();
    await siguiente.click();
    await expect(paginacion).not.toHaveText(texto ?? "");
  }
  expect(vistos).toEqual([...letras].sort().map((l) => prefijo + l));
});

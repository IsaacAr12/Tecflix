// Orden y paginación del listado (SPEC 25.2). El orden lo hace el API de Metadata; la web solo
// pide la página. Se comparan solo los videos de esta prueba (otras pruebas suben los suyos).
import { expect, test } from "@playwright/test";
import { API, crearUsuario, entrarComo, subirPorApi, titulosDeTodasLasPaginas } from "./ayudas";

test("ordena por título, autor y fecha en los dos sentidos y pagina", async ({ page, request }) => {
  const usuario = await crearUsuario(request, "lista");
  const sufijo = Date.now().toString(36);
  // Subidos en este orden (fechas crecientes) con títulos fuera de orden alfabético.
  const titulos = [`Mu ${sufijo}`, `Alfa ${sufijo}`, `Zeta ${sufijo}`];
  const ids: string[] = [];
  for (const titulo of titulos) {
    ids.push(await subirPorApi(request, usuario, titulo));
    await new Promise((resolver) => setTimeout(resolver, 1100));  // fechas distintas (precisión de 1 s)
  }
  // Más videos del mismo usuario para tener más de una página (10 por página).
  for (let i = 0; i < 9; i++) ids.push(await subirPorApi(request, usuario, `Relleno ${i} ${sufijo}`));

  await entrarComo(page, usuario);
  const mios = (lista: string[]) => lista.filter((t) => titulos.includes(t));

  // Elige el orden y compara los títulos de esta prueba en todas las páginas. Se reintenta
  // mientras la lista termina de recargarse con el orden nuevo.
  const comprobar = async (campo: string, direccion: string, esperado: string[]) => {
    await expect(async () => {
      await page.getByLabel("Ordenar por").selectOption({ label: campo });
      await page.getByLabel("Dirección").selectOption({ label: direccion });
      expect(mios(await titulosDeTodasLasPaginas(page))).toEqual(esperado);
    }).toPass({ timeout: 30_000 });
  };

  await comprobar("Título", "Ascendente", [titulos[1], titulos[0], titulos[2]]);
  await comprobar("Título", "Descendente", [titulos[2], titulos[0], titulos[1]]);
  await comprobar("Fecha", "Ascendente", titulos);
  await comprobar("Fecha", "Descendente", [...titulos].reverse());
  // Todos son del mismo autor: con el desempate por _id quedan en el orden de carga.
  await comprobar("Autor", "Ascendente", titulos);
  await comprobar("Autor", "Descendente", [...titulos].reverse());

  // Paginación: "Anterior" deshabilitado en la primera, "Siguiente" en la última.
  await page.getByLabel("Ordenar por").selectOption({ label: "Fecha" });
  await expect(page.getByText(/^Página 1 de \d+$/)).toBeVisible();
  await expect(page.getByRole("button", { name: "Anterior" })).toBeDisabled();
  await page.getByRole("button", { name: "Siguiente" }).click();
  await expect(page.getByText(/^Página 2 de \d+$/)).toBeVisible();
  await expect(page.getByRole("button", { name: "Anterior" })).toBeEnabled();
  // Cambiar la dirección vuelve a la página 1.
  await page.getByLabel("Dirección").selectOption({ label: "Ascendente" });
  await expect(page.getByText(/^Página 1 de \d+$/)).toBeVisible();

  // Limpieza (los que ya terminaron de procesarse; el resto lo borra el siguiente docker compose down -v).
  for (const id of ids) {
    await request.delete(`${API.streaming}/videos/${id}`, { headers: { "X-Usuario-Id": String(usuario.id) } });
  }
});

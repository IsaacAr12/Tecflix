// Cuota de almacenamiento (SPEC 25.2). En el entorno de pruebas la cuota es de 20 MB (25.1).
import { expect, test } from "@playwright/test";
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { CARPETA_VIDEOS, VIDEO_GRANDE, crearUsuario, entrarComo, subirPorApi } from "./ayudas";

test("un archivo más grande que la cuota se avisa antes de enviarlo", async ({ page, request }) => {
  const usuario = await crearUsuario(request, "cuota");
  const enorme = join(CARPETA_VIDEOS, "mas-grande-que-la-cuota.mp4");
  writeFileSync(enorme, Buffer.alloc(21 * 1024 * 1024));  // el contenido no importa: no se envía
  let subidas = 0;
  page.on("request", (peticion) => {
    if (peticion.method() === "POST" && peticion.url().endsWith("/videos")) subidas++;
  });

  await entrarComo(page, usuario, "/subir");
  await expect(page.getByText(/Espacio disponible/)).toBeVisible();
  await page.getByLabel("Título").fill("Demasiado grande");
  await page.getByLabel(/^Archivo/).setInputFiles(enorme);
  await page.getByRole("button", { name: "Subir" }).click();
  await expect(page.getByRole("alert")).toContainText("más grande que el espacio que le queda");
  expect(subidas).toBe(0);
});

test("dos subidas que juntas superan la cuota: la segunda la rechaza el API", async ({ page, request }) => {
  const usuario = await crearUsuario(request, "cuota");
  // La página lee el espacio disponible al abrirse (20 MB)...
  await entrarComo(page, usuario, "/subir");
  await expect(page.getByText(/Espacio disponible/)).toBeVisible();
  // ...y mientras tanto otra subida de 12 MB ocupa la cuota.
  await subirPorApi(request, usuario, "Primera grande", { archivo: VIDEO_GRANDE });

  // La comprobación del cliente usa el dato viejo y deja pasar; el servidor la rechaza.
  await page.getByLabel("Título").fill("Segunda grande");
  await page.getByLabel(/^Archivo/).setInputFiles(VIDEO_GRANDE);
  await page.getByRole("button", { name: "Subir" }).click();
  await expect(page.getByRole("alert")).toContainText(/cuota|espacio disponible/i, { timeout: 60_000 });
  await expect(page).toHaveURL(/\/subir$/);
});

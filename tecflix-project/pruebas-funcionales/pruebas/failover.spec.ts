// Failover (SPEC 25.2): con la sesión iniciada se detiene el HAProxy de A y la web sigue con el
// de B; se detiene una instancia de Usuarios y, tras unos segundos, se puede iniciar sesión y
// subir. Detiene contenedores, así que solo corre con TECFLIX_PRUEBAS_FAILOVER=1 (en el CI sí).
import { expect, test, type Page } from "@playwright/test";
import { execFileSync } from "node:child_process";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { CLAVE, VIDEO_CORTO, crearUsuario, entrarComo, esperarProcesado, subirPorApi, tarjeta } from "./ayudas";

const COMPOSE = join(dirname(fileURLToPath(import.meta.url)), "..", "..", "despliegue", "dos-nodos-local.compose.yml");

function compose(...argumentos: string[]) {
  execFileSync("docker", ["compose", "-f", COMPOSE, ...argumentos], { stdio: "inherit" });
}

// Diagnóstico: deja en la salida de la prueba cada petición del navegador a los HAProxy, las que
// fallan y la consola. Si la prueba falla, el reporte lo muestra.
function registrarPeticiones(page: Page) {
  const inicio = Date.now();
  const marca = () => `+${((Date.now() - inicio) / 1000).toFixed(1)}s`;
  page.on("request", (r) => {
    if (/:1?808[123]\//.test(r.url())) console.log(`${marca()} -> ${r.method()} ${r.url()}`);
  });
  page.on("requestfinished", async (r) => {
    if (/:1?808[123]\//.test(r.url())) console.log(`${marca()} <- ${(await r.response())?.status()} ${r.method()} ${r.url()}`);
  });
  page.on("requestfailed", (r) => console.log(`${marca()} xx ${r.method()} ${r.url()}: ${r.failure()?.errorText}`));
  page.on("console", (m) => console.log(`${marca()} consola ${m.type()}: ${m.text()}`));
  page.on("pageerror", (e) => console.log(`${marca()} error de página: ${e.message}`));
}

test.skip(process.env.TECFLIX_PRUEBAS_FAILOVER !== "1", "Defina TECFLIX_PRUEBAS_FAILOVER=1 para detener contenedores");

test("si cae el HAProxy de A, la lista y la reproducción siguen con el de B", async ({ page, request }) => {
  const usuario = await crearUsuario(request, "fo");
  const titulo = `Failover ${Date.now()}`;
  const id = await subirPorApi(request, usuario, titulo, { visibilidad: "publico" });
  expect(await esperarProcesado(request, usuario, id)).toBe("listo");
  registrarPeticiones(page);
  await entrarComo(page, usuario);
  await expect(tarjeta(page, titulo)).toBeVisible();

  compose("stop", "haproxy-a");
  console.log("haproxy-a detenido");
  try {
    await page.reload();
    await expect(tarjeta(page, titulo)).toBeVisible({ timeout: 30_000 });
    await tarjeta(page, titulo).getByRole("link", { name: titulo }).click();
    const video = page.locator("video");
    await video.evaluate((elemento: HTMLVideoElement) => {
      elemento.muted = true;
      return elemento.play().catch(() => undefined);
    });
    await expect.poll(() => video.evaluate((elemento: HTMLVideoElement) => elemento.currentTime), { timeout: 60_000 })
      .toBeGreaterThan(1);
  } finally {
    compose("start", "haproxy-a");
  }
});

test("si cae una instancia de Usuarios, se puede iniciar sesión y subir", async ({ page, request }) => {
  registrarPeticiones(page);
  const usuario = await crearUsuario(request, "fo");
  compose("stop", "user-api-a");
  try {
    // Si era el primario, la réplica toma el liderazgo al vencer el lease (unos 10 a 12 s).
    await expect
      .poll(async () => (await request.post("http://localhost:8081/usuarios/login", {
        data: { nombre_usuario: usuario.nombre_usuario, clave: CLAVE },
      })).status(), { timeout: 30_000 })
      .toBe(200);
    await page.goto("/ingresar");
    await page.getByLabel("Nombre de usuario").fill(usuario.nombre_usuario);
    await page.getByLabel("Clave").fill(CLAVE);
    await page.getByRole("button", { name: "Ingresar" }).last().click();
    await expect(page.getByRole("heading", { name: "Videos", exact: true })).toBeVisible();

    // La subida reserva cuota: es una escritura en Usuarios, que necesita primario.
    const titulo = `Tras la caída ${Date.now()}`;
    await expect.poll(async () => {
      await page.goto("/subir");
      await page.getByLabel("Título").fill(titulo);
      await page.getByLabel(/^Archivo/).setInputFiles(VIDEO_CORTO);
      await page.getByRole("button", { name: "Subir" }).click();
      return page.waitForURL(/\/$/, { timeout: 15_000 }).then(() => true, () => false);
    }, { timeout: 60_000 }).toBe(true);
    await expect(tarjeta(page, titulo)).toBeVisible();
  } finally {
    compose("start", "user-api-a");
  }
});

// SPEC 25.2: con la sesión iniciada se detiene el HAProxy de A y la lista y la reproducción
// siguen; se detiene el API de Usuarios de A y, después de unos segundos, se puede iniciar sesión
// y subir. Solo corre con TECFLIX_PRUEBAS_FAILOVER=1 (en el CI sí): detiene contenedores.
import { expect, test } from "@playwright/test";
import { execFileSync } from "node:child_process";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { CLAVE, esperarListo, ingresarPorLaWeb, nombreNuevo, registrarPorApi, sesionDirecta, subirPorLaWeb, tarjeta } from "./apoyo";

const compose =
  process.env.TECFLIX_COMPOSE ??
  path.join(path.dirname(fileURLToPath(import.meta.url)), "..", "..", "despliegue", "dos-nodos-local.compose.yml");

function docker(...argumentos: string[]) {
  execFileSync("docker", ["compose", "-f", compose, ...argumentos], { stdio: "inherit" });
}

test.describe.configure({ mode: "serial" });
test.skip(process.env.TECFLIX_PRUEBAS_FAILOVER !== "1", "Definir TECFLIX_PRUEBAS_FAILOVER=1");

test.afterAll(() => {
  docker("start", "haproxy-a", "user-api-a");
});

test("si cae el HAProxy de A, la lista y la reproducción siguen", async ({ page, request }) => {
  const usuario = await registrarPorApi(request, nombreNuevo("fo"));
  await sesionDirecta(page, usuario);
  const titulo = `Failover ${nombreNuevo()}`;
  await subirPorLaWeb(page, { titulo });
  await esperarListo(page, titulo);
  await tarjeta(page, titulo).getByRole("link", { name: titulo }).click();
  const video = page.locator("video");
  await video.evaluate((v: HTMLVideoElement) => {
    v.muted = true;
    return v.play();
  });
  await expect.poll(() => video.evaluate((v: HTMLVideoElement) => v.currentTime)).toBeGreaterThan(0.5);

  docker("stop", "haproxy-a");
  // La reproducción sigue (Shaka cambia al HAProxy de B, SPEC 15.3).
  const antes = await video.evaluate((v: HTMLVideoElement) => v.currentTime);
  await expect.poll(() => video.evaluate((v: HTMLVideoElement) => v.currentTime), { timeout: 30_000 }).toBeGreaterThan(antes + 1);
  // La lista también.
  await page.getByRole("link", { name: "Videos" }).click();
  await expect(tarjeta(page, titulo)).toBeVisible();
  docker("start", "haproxy-a");
});

test("si cae el API de Usuarios de A, a los pocos segundos se puede ingresar y subir", async ({ page, request }) => {
  const usuario = await registrarPorApi(request, nombreNuevo("fo"));
  docker("stop", "user-api-a");
  // Si A era el primario, B toma el liderazgo cuando vence el lease (≤ 10 s, SPEC 17.5).
  await expect(async () => {
    await ingresarPorLaWeb(page, usuario.nombre, CLAVE);
    await expect(page.getByRole("heading", { name: "Videos" })).toBeVisible({ timeout: 5_000 });
  }).toPass({ timeout: 60_000 });
  const titulo = `Tras la caída ${nombreNuevo()}`;
  await expect(async () => {
    await page.goto("/");
    await subirPorLaWeb(page, { titulo });
  }).toPass({ timeout: 60_000 });
  await esperarListo(page, titulo);
  docker("start", "user-api-a");
});

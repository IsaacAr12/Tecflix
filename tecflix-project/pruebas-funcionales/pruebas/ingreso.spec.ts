// SPEC 25.2: registro, inicio de sesión, validaciones y rutas protegidas.
import { expect, test } from "@playwright/test";
import { CLAVE, ingresarPorLaWeb, nombreNuevo, registrarPorApi, registrarPorLaWeb } from "./apoyo";

test("registrarse inicia la sesión automáticamente", async ({ page }) => {
  const nombre = await registrarPorLaWeb(page);
  await page.reload();  // la sesión sobrevive a recargar la página
  await expect(page.getByRole("navigation", { name: "Principal" }).getByText(nombre)).toBeVisible();
});

test("iniciar sesión con la clave incorrecta muestra el mensaje del API", async ({ page, request }) => {
  const usuario = await registrarPorApi(request);
  await ingresarPorLaWeb(page, usuario.nombre, "otra-clave-mala");
  await expect(page.getByRole("alert")).toHaveText("Nombre de usuario o clave incorrectos");
  await expect(page).toHaveURL(/\/ingresar$/);
  await ingresarPorLaWeb(page, usuario.nombre, CLAVE);
  await expect(page.getByRole("heading", { name: "Videos" })).toBeVisible();
});

test("un nombre de usuario repetido responde 409", async ({ page, request }) => {
  const usuario = await registrarPorApi(request);
  await page.goto("/ingresar");
  await page.getByRole("button", { name: "Registrarse" }).click();
  await page.getByLabel("Nombre de usuario").fill(usuario.nombre);
  await page.getByLabel("Email").fill(`${nombreNuevo()}@pruebas.tecflix`);
  await page.getByLabel("Clave").fill(CLAVE);
  await page.getByRole("button", { name: "Crear cuenta" }).click();
  await expect(page.getByRole("alert")).toHaveText("El nombre de usuario ya está registrado");
});

test("las validaciones del cliente se muestran sin llamar al API", async ({ page }) => {
  let llamadas = 0;
  page.on("request", (r) => {
    if (r.url().includes("/usuarios") && r.method() === "POST") llamadas++;
  });
  await page.goto("/ingresar");
  await page.getByRole("button", { name: "Registrarse" }).click();
  const enviar = page.getByRole("button", { name: "Crear cuenta" });

  await page.getByLabel("Nombre de usuario").fill("ab");
  await enviar.click();
  await expect(page.getByRole("alert")).toHaveText("El nombre de usuario debe tener entre 3 y 31 caracteres");

  await page.getByLabel("Nombre de usuario").fill(nombreNuevo());
  await page.getByLabel("Email").fill("sin-arroba");
  await enviar.click();
  await expect(page.getByRole("alert")).toHaveText("El email debe tener una sola «@»");

  await page.getByLabel("Email").fill("alguien@pruebas.tecflix");
  await page.getByLabel("Clave").fill("corta");
  await enviar.click();
  await expect(page.getByRole("alert")).toHaveText("La clave debe tener entre 8 y 128 caracteres");

  // Al ingresar solo se exige que no estén vacíos.
  await page.getByRole("button", { name: "Ingresar", exact: true }).first().click();
  await page.getByLabel("Nombre de usuario").fill("");
  await page.getByRole("button", { name: "Ingresar", exact: true }).last().click();
  await expect(page.getByRole("alert")).toHaveText("Escriba su nombre de usuario y su clave");
  expect(llamadas).toBe(0);
});

test("cerrar sesión vuelve a la pantalla de ingreso", async ({ page }) => {
  await registrarPorLaWeb(page);
  await page.getByRole("button", { name: "Salir" }).click();
  await expect(page).toHaveURL(/\/ingresar$/);
  await page.goto("/");
  await expect(page).toHaveURL(/\/ingresar$/);
});

test("una ruta protegida sin sesión redirige a /ingresar", async ({ page }) => {
  for (const ruta of ["/", "/subir", "/videos/656f1a2b3c4d5e6f7a8b9c0d"]) {
    await page.goto(ruta);
    await expect(page).toHaveURL(/\/ingresar$/);
    await expect(page.getByRole("heading", { name: "Ingresar" })).toBeVisible();
  }
});

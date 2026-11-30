// Registro, inicio y cierre de sesión (SPEC 25.2).
import { expect, test } from "@playwright/test";
import { CLAVE, crearUsuario, nombreAleatorio } from "./ayudas";

test("registrarse inicia la sesión automáticamente", async ({ page }) => {
  const nombre = nombreAleatorio("reg");
  await page.goto("/ingresar");
  await page.getByRole("button", { name: "Registrarse" }).click();
  await page.getByLabel("Nombre de usuario").fill(nombre);
  await page.getByLabel("Email").fill(`${nombre}@pruebas.tecflix`);
  await page.getByLabel("Clave").fill(CLAVE);
  await page.getByRole("button", { name: "Crear cuenta" }).click();

  await expect(page).toHaveURL(/\/$/);
  await expect(page.getByRole("heading", { name: "Videos", exact: true })).toBeVisible();
  await expect(page.getByText(nombre)).toBeVisible();
  await expect(page.getByLabel("Cuota usada")).toBeVisible();
});

test("iniciar sesión con la clave incorrecta muestra el mensaje del API", async ({ page, request }) => {
  const usuario = await crearUsuario(request);
  await page.goto("/ingresar");
  await page.getByLabel("Nombre de usuario").fill(usuario.nombre_usuario);
  await page.getByLabel("Clave").fill("otra-clave-mala");
  await page.getByRole("button", { name: "Ingresar" }).last().click();
  await expect(page.getByRole("alert")).toContainText("Nombre de usuario o clave incorrectos");
  await expect(page).toHaveURL(/\/ingresar$/);

  await page.getByLabel("Clave").fill(CLAVE);
  await page.getByRole("button", { name: "Ingresar" }).last().click();
  await expect(page.getByRole("heading", { name: "Videos", exact: true })).toBeVisible();
});

test("un nombre repetido responde 409 y se muestra", async ({ page, request }) => {
  const existente = await crearUsuario(request);
  await page.goto("/ingresar");
  await page.getByRole("button", { name: "Registrarse" }).click();
  await page.getByLabel("Nombre de usuario").fill(existente.nombre_usuario);
  await page.getByLabel("Email").fill(`otro_${existente.nombre_usuario}@pruebas.tecflix`.slice(0, 60));
  await page.getByLabel("Clave").fill(CLAVE);
  await page.getByRole("button", { name: "Crear cuenta" }).click();
  await expect(page.getByRole("alert")).toContainText("ya está registrado");
});

test("las validaciones del cliente avisan antes de enviar", async ({ page }) => {
  let peticiones = 0;
  page.on("request", (peticion) => {
    if (peticion.url().includes("/usuarios")) peticiones++;
  });
  await page.goto("/ingresar");
  await page.getByRole("button", { name: "Registrarse" }).click();
  await page.getByLabel("Nombre de usuario").fill("ab");
  await page.getByLabel("Email").fill("correo@pruebas.tecflix");
  await page.getByLabel("Clave").fill(CLAVE);
  await page.getByRole("button", { name: "Crear cuenta" }).click();
  await expect(page.getByRole("alert")).toContainText("entre 3 y 31 caracteres");

  await page.getByLabel("Nombre de usuario").fill(nombreAleatorio());
  await page.getByLabel("Email").fill("sin-arroba");
  await page.getByRole("button", { name: "Crear cuenta" }).click();
  await expect(page.getByRole("alert")).toContainText("una sola «@»");

  await page.getByLabel("Email").fill("correo@pruebas.tecflix");
  await page.getByLabel("Clave").fill("corta");
  await page.getByRole("button", { name: "Crear cuenta" }).click();
  await expect(page.getByRole("alert")).toContainText("entre 8 y 128 caracteres");
  expect(peticiones).toBe(0);
});

test("cerrar sesión vuelve a /ingresar y las rutas protegidas redirigen", async ({ page, request }) => {
  const usuario = await crearUsuario(request);
  await page.goto("/subir");
  await expect(page).toHaveURL(/\/ingresar$/);  // ruta protegida sin sesión

  await page.getByLabel("Nombre de usuario").fill(usuario.nombre_usuario);
  await page.getByLabel("Clave").fill(CLAVE);
  await page.getByRole("button", { name: "Ingresar" }).last().click();
  await expect(page).toHaveURL(/\/subir$/);  // vuelve a donde quería ir

  await page.getByRole("button", { name: "Salir" }).click();
  await expect(page).toHaveURL(/\/ingresar$/);
  await page.goto("/");
  await expect(page).toHaveURL(/\/ingresar$/);
});

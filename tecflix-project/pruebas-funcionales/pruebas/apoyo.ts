// Funciones comunes de las pruebas. Los selectores son por rol y por etiqueta (SPEC 25.1), los
// mismos que ya usa la web (SPEC 12.5).
import { expect, type APIRequestContext, type Page } from "@playwright/test";
import path from "node:path";
import { fileURLToPath } from "node:url";

const carpeta = path.join(path.dirname(fileURLToPath(import.meta.url)), "..", ".videos");

export const VIDEOS = {
  carpeta,
  corto: path.join(carpeta, "corto-5s.mp4"),
  mediano: path.join(carpeta, "mediano-12mb.mp4"),
  grande: path.join(carpeta, "grande-25mb.mp4"),
};

export const CLAVE = "clave-segura-1";

// URLs de los APIs (HAProxy "A" de dos-nodos-local.compose.yml) y el token interno, para preparar
// datos directamente cuando la prueba no trata de eso.
export const API = {
  usuarios: process.env.TECFLIX_URL_USUARIOS ?? "http://localhost:8081",
  metadata: process.env.TECFLIX_URL_METADATA ?? "http://localhost:8082",
  token: process.env.TOKEN_INTERNO ?? "token-solo-para-desarrollo",
};

// Nombre aleatorio: cada prueba crea sus propios usuarios para poder correr en paralelo.
export function nombreNuevo(prefijo = "pw"): string {
  return `${prefijo}_${Date.now().toString(36)}${Math.random().toString(36).slice(2, 7)}`;
}

export interface Usuario {
  id: number;
  nombre: string;
}

export async function registrarPorLaWeb(page: Page, nombre = nombreNuevo()): Promise<string> {
  await page.goto("/ingresar");
  await page.getByRole("button", { name: "Registrarse" }).click();
  await page.getByLabel("Nombre de usuario").fill(nombre);
  await page.getByLabel("Email").fill(`${nombre}@pruebas.tecflix`);
  await page.getByLabel("Clave").fill(CLAVE);
  await page.getByRole("button", { name: "Crear cuenta" }).click();
  await expect(page.getByRole("heading", { name: "Videos" })).toBeVisible();
  await expect(page.getByRole("navigation", { name: "Principal" }).getByText(nombre)).toBeVisible();
  return nombre;
}

export async function ingresarPorLaWeb(page: Page, nombre: string, clave = CLAVE) {
  await page.goto("/ingresar");
  await page.getByLabel("Nombre de usuario").fill(nombre);
  await page.getByLabel("Clave").fill(clave);
  await page.getByRole("button", { name: "Ingresar", exact: true }).last().click();
}

// Registra un usuario por el API (más rápido que la web cuando la prueba no trata del registro).
export async function registrarPorApi(request: APIRequestContext, nombre = nombreNuevo()): Promise<Usuario> {
  const res = await request.post(`${API.usuarios}/usuarios`, {
    data: { nombre_usuario: nombre, email: `${nombre}@pruebas.tecflix`, clave: CLAVE },
  });
  expect(res.status()).toBe(201);
  const cuerpo = await res.json();
  return { id: cuerpo.id, nombre };
}

// Inicia la sesión en la web sin pasar por el formulario: guarda lo mismo que guarda la web
// (SPEC 12.3) en localStorage.
export async function sesionDirecta(page: Page, usuario: Usuario) {
  await page.goto("/ingresar");
  await page.evaluate((u) => {
    for (let i = 0; i < window.localStorage.length; i++) {
      const clave = window.localStorage.key(i);
      if (clave !== null) window.localStorage.removeItem(clave);
    }
    window.localStorage.setItem(
      "tecflix.sesion",
      JSON.stringify({ id: u.id, nombre_usuario: u.nombre, email: `${u.nombre}@pruebas.tecflix` }),
    );
  }, usuario);
  await page.goto("/");
  await expect(page.getByRole("heading", { name: "Videos" })).toBeVisible();
}

export interface DatosVideo {
  titulo: string;
  tema?: string;
  etiquetas?: string;
  visibilidad?: "Público" | "Privado";
  archivo?: string;
}

// Sube un video por la web y vuelve al listado.
export async function subirPorLaWeb(page: Page, datos: DatosVideo) {
  await page.getByRole("link", { name: "Subir video" }).click();
  await expect(page.getByRole("heading", { name: "Subir video" })).toBeVisible();
  await page.getByLabel("Título").fill(datos.titulo);
  if (datos.tema) await page.getByLabel("Tema").fill(datos.tema);
  if (datos.etiquetas) await page.getByLabel("Etiquetas (separadas por coma)").fill(datos.etiquetas);
  if (datos.visibilidad) await page.getByLabel("Visibilidad").selectOption({ label: datos.visibilidad });
  await page.getByLabel(/^Archivo/).setInputFiles(datos.archivo ?? VIDEOS.corto);
  await page.getByRole("button", { name: "Subir" }).click();
  await expect(page.getByRole("heading", { name: "Videos" })).toBeVisible();
}

export function tarjeta(page: Page, titulo: string) {
  return page.getByRole("listitem").filter({ has: page.getByRole("heading", { name: titulo }) });
}

// La lista se recarga sola cada 3 s mientras haya videos procesándose (SPEC 12.4).
export async function esperarListo(page: Page, titulo: string) {
  await expect(tarjeta(page, titulo).getByText("Listo", { exact: true })).toBeVisible({ timeout: 150_000 });
}

// Texto de la barra de cuota, por ejemplo "4,8 MB de 20 MB".
export async function textoCuota(page: Page): Promise<string> {
  const barra = page.getByRole("navigation", { name: "Principal" }).locator(".cuota span").first();
  await expect(barra).not.toHaveText(/Cuota…/);
  return (await barra.textContent()) ?? "";
}

// Bytes usados según el API (para comparar sin depender del formato de la web).
export async function usadoBytes(request: APIRequestContext, usuario: Usuario): Promise<number> {
  const res = await request.get(`${API.usuarios}/usuarios/${usuario.id}/cuota`, {
    headers: { "X-Usuario-Id": String(usuario.id) },
  });
  expect(res.status()).toBe(200);
  return (await res.json()).usado_bytes;
}

// Crea un video "listo" directamente en Metadata (sin archivos), para las pruebas del listado.
export async function crearVideoListo(request: APIRequestContext, autor: Usuario, titulo: string, visibilidad = "privado") {
  const creado = await request.post(`${API.metadata}/videos`, {
    headers: { "X-Token-Interno": API.token },
    data: { titulo, autor_id: autor.id, autor_nombre: autor.nombre, tamano_original_bytes: 1000, visibilidad },
  });
  expect(creado.status()).toBe(201);
  const { id } = await creado.json();
  const listo = await request.patch(`${API.metadata}/videos/${id}`, {
    headers: { "X-Token-Interno": API.token },
    data: { estado: "listo", duracion_seg: 5, ruta_manifest: `videos/${id}/manifest.mpd`, tamano_bytes: 1000 },
  });
  expect(listo.status()).toBe(200);
  return id as string;
}

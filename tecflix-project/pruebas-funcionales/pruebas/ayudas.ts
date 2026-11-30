// Ayudas compartidas por las pruebas funcionales. Las pruebas usan selectores por rol y etiqueta
// (getByRole, getByLabel), que la web ya expone por la sección 12.5.
import { expect, type APIRequestContext, type Locator, type Page } from "@playwright/test";
import { readFileSync, statSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const aqui = dirname(fileURLToPath(import.meta.url));
export const CARPETA_VIDEOS = join(aqui, "..", ".videos");
export const VIDEO_CORTO = join(CARPETA_VIDEOS, "corto-5s-360p.mp4");
export const VIDEO_GRANDE = join(CARPETA_VIDEOS, "grande-12mb.mp4");

// Los HAProxy de la "máquina" A (el primero de la lista que usa la web).
export const API = {
  usuarios: process.env.URL_API_USUARIOS ?? "http://localhost:8081",
  metadata: process.env.URL_API_METADATA ?? "http://localhost:8082",
  streaming: process.env.URL_API_STREAMING ?? "http://localhost:8083",
};

export const CLAVE = "clave-de-prueba-123";

export interface Usuario {
  id: number;
  nombre_usuario: string;
  email: string;
}

// Nombre único por prueba: así las pruebas pueden correr en paralelo y repetirse.
export function nombreAleatorio(prefijo = "pw"): string {
  return `${prefijo}_${Date.now().toString(36)}${Math.random().toString(36).slice(2, 6)}`.slice(0, 31);
}

// Registra un usuario directamente en el API (más rápido que por la interfaz).
export async function crearUsuario(request: APIRequestContext, prefijo = "pw"): Promise<Usuario> {
  const nombre = nombreAleatorio(prefijo);
  const respuesta = await request.post(`${API.usuarios}/usuarios`, {
    data: { nombre_usuario: nombre, email: `${nombre}@pruebas.tecflix`, clave: CLAVE },
  });
  expect(respuesta.status(), await respuesta.text()).toBe(201);
  return (await respuesta.json()) as Usuario;
}

// Deja la sesión iniciada en el navegador como lo hace la web (localStorage, SPEC 12.3).
export async function entrarComo(page: Page, usuario: Usuario, ruta = "/"): Promise<void> {
  await page.goto("/ingresar");
  await page.evaluate((sesion) => {
    window.localStorage.setItem("tecflix.sesion", JSON.stringify(sesion));
  }, { id: usuario.id, nombre_usuario: usuario.nombre_usuario, email: usuario.email });
  await page.goto(ruta);
  await expect(page.getByRole("button", { name: "Salir" })).toBeVisible();
}

// Sube un video por el API (los campos de texto antes del archivo, SPEC 6.6) y devuelve su id.
export async function subirPorApi(
  request: APIRequestContext,
  usuario: Usuario,
  titulo: string,
  opciones: { visibilidad?: "publico" | "privado"; archivo?: string } = {},
): Promise<string> {
  const archivo = opciones.archivo ?? VIDEO_CORTO;
  const respuesta = await request.post(`${API.streaming}/videos`, {
    headers: { "X-Usuario-Id": String(usuario.id) },
    multipart: {
      titulo,
      descripcion: "Video de las pruebas funcionales",
      tema: "pruebas",
      etiquetas: JSON.stringify(["playwright"]),
      visibilidad: opciones.visibilidad ?? "privado",
      archivo: { name: "video.mp4", mimeType: "video/mp4", buffer: readFileSync(archivo) },
    },
    timeout: 120_000,
  });
  expect(respuesta.status(), await respuesta.text()).toBe(202);
  return ((await respuesta.json()) as { id_video: string }).id_video;
}

// Espera (consultando el API) a que el video deje de estar "procesando" y devuelve su estado.
export async function esperarProcesado(request: APIRequestContext, usuario: Usuario, id: string): Promise<string> {
  let estado = "procesando";
  await expect
    .poll(
      async () => {
        const respuesta = await request.get(`${API.metadata}/videos/${id}`, {
          headers: { "X-Usuario-Id": String(usuario.id) },
        });
        estado = respuesta.ok() ? ((await respuesta.json()) as { estado: string }).estado : "procesando";
        return estado;
      },
      { timeout: 150_000, intervals: [1_000, 2_000, 3_000] },
    )
    .not.toBe("procesando");
  return estado;
}

// Tarjeta de un video en la lista de /.
export function tarjeta(page: Page, titulo: string): Locator {
  return page.getByRole("listitem").filter({ has: page.getByRole("heading", { name: titulo }) });
}

export async function cuotaUsada(request: APIRequestContext, usuario: Usuario): Promise<number> {
  const respuesta = await request.get(`${API.usuarios}/usuarios/${usuario.id}/cuota`, {
    headers: { "X-Usuario-Id": String(usuario.id) },
  });
  return ((await respuesta.json()) as { usado_bytes: number }).usado_bytes;
}

export function tamano(archivo: string): number {
  return statSync(archivo).size;
}

// Todos los títulos de la lista: vuelve a la página 1 y recorre las demás con "Siguiente".
export async function titulosDeTodasLasPaginas(page: Page): Promise<string[]> {
  const anterior = page.getByRole("button", { name: "Anterior" });
  while ((await anterior.count()) > 0 && (await anterior.isEnabled())) {
    const textoPagina = await page.getByText(/^Página \d+ de \d+$/).innerText();
    await anterior.click();
    await expect(page.getByText(/^Página \d+ de \d+$/)).not.toHaveText(textoPagina);
  }
  const titulos: string[] = [];
  for (let vuelta = 0; vuelta < 50; vuelta++) {
    await expect(page.getByRole("list").first()).toBeVisible();
    titulos.push(...(await page.getByRole("listitem").getByRole("heading").allInnerTexts()));
    const siguiente = page.getByRole("button", { name: "Siguiente" });
    if ((await siguiente.count()) === 0 || (await siguiente.isDisabled())) break;
    const textoPagina = await page.getByText(/^Página \d+ de \d+$/).innerText();
    await siguiente.click();
    await expect(page.getByText(/^Página \d+ de \d+$/)).not.toHaveText(textoPagina);
  }
  return titulos;
}

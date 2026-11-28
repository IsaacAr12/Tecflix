import { render } from "@testing-library/react";
import type { ReactElement } from "react";
import { MemoryRouter, Route, Routes } from "react-router-dom";
import { vi } from "vitest";
import { ProveedorSesion, CLAVE_SESION } from "../sesion/ContextoSesion";
import type { Cuota, Usuario, Video } from "../tipos";

export const USUARIO: Usuario = {
  id: 7, nombre_usuario: "ana", email: "ana@correo.com",
  cuota_bytes: 1000, usado_bytes: 250, disponible_bytes: 750, fecha_registro: 1767225600,
};
export const CUOTA: Cuota = { cuota_bytes: 1000, usado_bytes: 250, disponible_bytes: 750 };

export function crearVideo(cambios: Partial<Video> = {}): Video {
  return {
    id: "v1", titulo: "Mi video", descripcion: "Descripción", autor_id: 7, autor_nombre: "ana",
    duracion_seg: 65, fecha_carga: "2026-01-02T03:04:05Z", tema: "Música", etiquetas: ["a", "b"],
    visibilidad: "publico", estado: "listo", ruta_manifest: "x", tamano_original_bytes: 2048, tamano_bytes: 1024,
    ...cambios,
  };
}

export function iniciarSesionGuardada(): void {
  window.localStorage.setItem(CLAVE_SESION, JSON.stringify({ id: USUARIO.id, nombre_usuario: USUARIO.nombre_usuario, email: USUARIO.email }));
}

export function respuesta(estado: number, cuerpo?: unknown): Response {
  return new Response(cuerpo === undefined ? null : JSON.stringify(cuerpo), { status: estado });
}

export function errorApi(codigo: string, mensaje: string) {
  return { error: { codigo, mensaje } };
}

// fetch falso: recibe (url, init) y devuelve la respuesta según la URL.
export type Manejador = (url: string, init: RequestInit) => Response | Promise<Response> | undefined;
export function falsearFetch(manejador: Manejador) {
  const simulado = vi.fn(async (url: string, init: RequestInit = {}) => {
    const r = await manejador(String(url), init);
    return r ?? respuesta(404, errorApi("NO_ENCONTRADO", "no encontrado"));
  });
  vi.stubGlobal("fetch", simulado);
  return simulado;
}

export function renderizar(ui: ReactElement, ruta = "/", patron = ruta.split("?")[0] ?? "/") {
  return render(
    <MemoryRouter initialEntries={[ruta]}>
      <ProveedorSesion>
        <Routes>
          <Route path={patron} element={ui} />
          <Route path="/ingresar" element={<p>pantalla ingreso</p>} />
          {patron !== "/" && <Route path="/" element={<p>pantalla inicio</p>} />}
        </Routes>
      </ProveedorSesion>
    </MemoryRouter>,
  );
}

// La aplicación completa, con sus propias rutas (sin pantallas de relleno).
export function renderizarApp(ui: ReactElement, ruta = "/") {
  return render(
    <MemoryRouter initialEntries={[ruta]}>
      <ProveedorSesion>{ui}</ProveedorSesion>
    </MemoryRouter>,
  );
}

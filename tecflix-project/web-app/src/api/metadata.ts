// API de Metadata (SPEC 7.2). El orden y la paginación los hace el API, no la web (SPEC 12.4).
import { leerConfiguracion } from "../config";
import type { ConsultaVideos, DatosVideo, PaginaVideos, Video } from "../tipos";
import { pedir } from "./http";

export function listarVideos(consulta: ConsultaVideos, usuarioId: number, signal?: AbortSignal): Promise<PaginaVideos> {
  const parametros = new URLSearchParams({
    ordenar: consulta.ordenar,
    orden: consulta.orden,
    pagina: String(consulta.pagina),
    limite: String(consulta.limite),
  });
  return pedir<PaginaVideos>(`${leerConfiguracion().urlMetadata}/videos?${parametros}`, { usuarioId, signal });
}

export function obtenerVideo(id: string, usuarioId: number, signal?: AbortSignal): Promise<Video> {
  return pedir<Video>(`${leerConfiguracion().urlMetadata}/videos/${encodeURIComponent(id)}`, { usuarioId, signal });
}

// Solo titulo, descripcion, tema, etiquetas y visibilidad: otro campo da 400.
export function actualizarVideo(id: string, cambios: DatosVideo, usuarioId: number): Promise<Video> {
  return pedir<Video>(`${leerConfiguracion().urlMetadata}/videos/${encodeURIComponent(id)}`, {
    metodo: "PUT",
    usuarioId,
    cuerpo: cambios,
  });
}

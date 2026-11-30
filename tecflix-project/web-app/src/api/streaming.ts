// API de Streaming (SPEC 6.6, 6.7, 6.8 y 8.2).
import type { DatosVideo, RespuestaSubida } from "../tipos";
import { urlActiva } from "./failover";
import { ErrorApi, errorDeRespuesta, leerJson, pedir } from "./http";

export const MENSAJE_CONEXION_CORTADA =
  "La conexión se cerró antes de terminar. El archivo pudo superar su cuota o el tamaño máximo permitido, o el servidor no responde.";

// Con el HAProxy activo; el reproductor agrega las URL equivalentes del otro (SPEC 15.3).
export function urlManifiesto(idVideo: string): string {
  return `${urlActiva("streaming")}/videos/${encodeURIComponent(idVideo)}/manifest.mpd`;
}

export function eliminarVideo(idVideo: string, usuarioId: number): Promise<void> {
  return pedir<void>("streaming", `/videos/${encodeURIComponent(idVideo)}`, {
    metodo: "DELETE",
    usuarioId,
  });
}

export interface PeticionSubida {
  datos: DatosVideo;
  archivo: File;
  usuarioId: number;
  // Avance de 0 a 1 de lo enviado.
  alProgresar?: (fraccion: number) => void;
  signal?: AbortSignal;
}

// Se usa XMLHttpRequest porque fetch no informa el avance de una subida (SPEC 12.4).
// La subida va al HAProxy activo y no se repite sola si se corta (SPEC 15.3): el archivo puede
// ser grande y el usuario decide si la vuelve a enviar.
// Los campos de texto van ANTES que el archivo: Streaming valida lo anterior antes de recibir el video.
export function subirVideo(peticion: PeticionSubida): Promise<RespuestaSubida> {
  const { datos, archivo, usuarioId, alProgresar, signal } = peticion;
  return new Promise<RespuestaSubida>((resolver, rechazar) => {
    const xhr = new XMLHttpRequest();
    xhr.open("POST", `${urlActiva("streaming")}/videos`);
    xhr.setRequestHeader("X-Usuario-Id", String(usuarioId));

    xhr.upload.onprogress = (evento) => {
      if (evento.lengthComputable && evento.total > 0) alProgresar?.(evento.loaded / evento.total);
    };
    xhr.onload = () => {
      const cuerpo = leerJson(xhr.responseText);
      if (xhr.status >= 200 && xhr.status < 300) resolver(cuerpo as RespuestaSubida);
      else rechazar(errorDeRespuesta(xhr.status, cuerpo));
    };
    // El servidor corta la conexión sin contestar cuando rechaza un archivo demasiado grande sin leerlo.
    xhr.onerror = () => rechazar(new ErrorApi(0, "CONEXION_CORTADA", MENSAJE_CONEXION_CORTADA));
    xhr.onabort = () => rechazar(new DOMException("Subida cancelada", "AbortError"));
    signal?.addEventListener("abort", () => xhr.abort());

    const formulario = new FormData();
    formulario.append("titulo", datos.titulo);
    formulario.append("descripcion", datos.descripcion);
    formulario.append("tema", datos.tema);
    formulario.append("etiquetas", JSON.stringify(datos.etiquetas));
    formulario.append("visibilidad", datos.visibilidad);
    formulario.append("archivo", archivo);
    xhr.send(formulario);
  });
}

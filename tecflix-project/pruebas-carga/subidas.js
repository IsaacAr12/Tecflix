// Usuarios subiendo videos (SPEC 23.3): cada VU sube un video (5 MB por defecto), mide el 202,
// consulta cada 3 s hasta que el video queda "listo" (o "error") y al final lo borra.
// Métrica propia: tiempo_hasta_listo_seg (subida + cola + transcodificación).
//
//   ./generar-videos.sh   (una vez)
//   k6 run -e PERFIL=sostenido -e VUS=5 -e STREAMING_URL=... -e METADATA_URL=... -e USUARIOS_URL=... subidas.js
import http from "k6/http";
import { check, sleep } from "k6";
import exec from "k6/execution";
import { Counter, Trend } from "k6/metrics";
import { CANTIDAD_USUARIOS, comoUsuario, iniciarSesion, nombreUsuario, url } from "./lib/config.js";
import { formulario } from "./lib/multipart.js";
import { escalonActual, escenario, submetricasPorEscalon, umbralesBase } from "./lib/perfiles.js";

const VIDEO = open(__ENV.VIDEO_SUBIDA || "./videos/video-5mb.mp4", "b");
const ESPERA_MAXIMA_SEG = parseInt(__ENV.ESPERA_MAXIMA_SEG || "600", 10);

const tiempoHastaListo = new Trend("tiempo_hasta_listo_seg");
const transcodificacionesFallidas = new Counter("transcodificaciones_fallidas");

export const options = {
  scenarios: { subidas: escenario("subir") },
  thresholds: submetricasPorEscalon(Object.assign(umbralesBase(), { transcodificaciones_fallidas: ["count<1"] })),
  summaryTrendStats: ["avg", "min", "med", "p(90)", "p(95)", "p(99)", "max"],
};

let sesion = null;

// Sube VIDEO como `usuario` y devuelve la respuesta (202 con id_video si se aceptó).
export function enviarVideo(usuarioId, titulo, etiquetas, visibilidad = "privado") {
  const { cuerpo, tipo } = formulario(
    [
      ["titulo", titulo],
      ["descripcion", "Video de la prueba de carga"],
      ["tema", "carga"],
      ["etiquetas", JSON.stringify(["k6"])],
      ["visibilidad", visibilidad],
    ],
    { nombre: "carga.mp4", contenido: VIDEO, tipo: "video/mp4" },
  );
  return http.post(`${url("streaming")}/videos`, cuerpo, {
    headers: comoUsuario(usuarioId, { "Content-Type": tipo }),
    tags: Object.assign({ operacion: "subida" }, etiquetas),
    timeout: "10m",
  });
}

// Consulta Metadata cada 3 s hasta que el video deja de estar "procesando".
export function esperarProcesamiento(usuarioId, idVideo, etiquetas) {
  const inicio = Date.now();
  while ((Date.now() - inicio) / 1000 < ESPERA_MAXIMA_SEG) {
    sleep(3);
    const res = http.get(`${url("metadata")}/videos/${idVideo}`, {
      headers: comoUsuario(usuarioId),
      tags: Object.assign({ operacion: "estado" }, etiquetas),
    });
    if (res.status === 200 && res.json().estado !== "procesando") return res.json().estado;
  }
  return "procesando";
}

export function subir() {
  const etiquetas = { escenario: "subidas", escalon: escalonActual(exec.scenario.startTime) };
  if (!sesion) {
    sesion = iniciarSesion(nombreUsuario(((exec.vu.idInTest - 1) % CANTIDAD_USUARIOS) + 1));
    if (!sesion) {
      sleep(1);
      return;
    }
  }
  const inicio = Date.now();
  const res = enviarVideo(sesion.id, `Carga ${exec.vu.idInTest}-${exec.vu.iterationInScenario}`, etiquetas);
  if (!check(res, { "subida 202": (r) => r.status === 202 })) {
    sleep(1);
    return;
  }
  const idVideo = res.json().id_video;
  const estado = esperarProcesamiento(sesion.id, idVideo, etiquetas);
  tiempoHastaListo.add((Date.now() - inicio) / 1000, { estado });
  if (!check(estado, { "video listo": (e) => e === "listo" })) transcodificacionesFallidas.add(1);

  if (estado !== "procesando") {
    const borrado = http.del(`${url("streaming")}/videos/${idVideo}`, null, {
      headers: comoUsuario(sesion.id),
      tags: Object.assign({ operacion: "borrar" }, etiquetas),
    });
    check(borrado, { "borrado 204": (r) => r.status === 204 });
  }
}

export default subir;

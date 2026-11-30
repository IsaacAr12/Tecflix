// Espectador (SPEC 23.3): elige un video público, pide el manifiesto y luego los segmentos A
// RITMO REAL (uno cada 4 s, la duración de un segmento). Con -e SIN_PAUSA=1 los pide sin
// esperar (estrés). Los segmentos llevan el tag tipo=segmento para su umbral (p95 < 1 s).
//
//   k6 run -e PERFIL=escalonado -e STREAMING_URL=... -e METADATA_URL=... -e USUARIOS_URL=... reproduccion.js
import http from "k6/http";
import { check, fail, sleep } from "k6";
import exec from "k6/execution";
import { CANTIDAD_USUARIOS, azar, comoUsuario, iniciarSesion, nombreUsuario, url, videosListos } from "./lib/config.js";
import { escalonActual, escenario, submetricasPorEscalon, umbralesBase } from "./lib/perfiles.js";

const SEGUNDOS_SEGMENTO = 4;
const SIN_PAUSA = __ENV.SIN_PAUSA === "1";
// Segmentos que ve cada espectador antes de cambiar de video (por defecto, el video entero).
const MAXIMO_SEGMENTOS = parseInt(__ENV.MAXIMO_SEGMENTOS || "1000", 10);

export const options = {
  scenarios: { reproduccion: escenario("reproducir") },
  thresholds: submetricasPorEscalon(
    Object.assign(umbralesBase(), { "http_req_duration{tipo:segmento}": ["p(95)<1000"] }),
    "tipo:segmento",
  ),
  summaryTrendStats: ["avg", "min", "med", "p(90)", "p(95)", "p(99)", "max"],
};

export function setup() {
  const sesion = iniciarSesion(nombreUsuario(1));
  if (!sesion) fail("No existe el usuario sembrado; ejecute primero sembrar.js");
  const videos = videosListos(sesion.id);
  if (videos.length === 0) fail("No hay videos públicos listos; ejecute primero sembrar.js");
  return { videos };
}

// "PT1M0.5S" -> 60.5
function duracionManifiesto(texto) {
  const coincide = /mediaPresentationDuration="PT(?:(\d+)H)?(?:(\d+)M)?(?:([\d.]+)S)?"/.exec(texto);
  if (!coincide) return 0;
  return (parseInt(coincide[1] || "0", 10) * 3600) + (parseInt(coincide[2] || "0", 10) * 60) + parseFloat(coincide[3] || "0");
}

let sesion = null;

export function reproducir(datos) {
  const etiquetas = { escenario: "reproduccion", escalon: escalonActual(exec.scenario.startTime) };
  if (!sesion) {
    sesion = iniciarSesion(nombreUsuario(((exec.vu.idInTest - 1) % CANTIDAD_USUARIOS) + 1));
    if (!sesion) {
      sleep(1);
      return;
    }
  }
  const cabeceras = comoUsuario(sesion.id);
  const video = azar(datos.videos);
  const base = `${url("streaming")}/videos/${video.id}`;

  const manifiesto = http.get(`${base}/manifest.mpd`, {
    headers: cabeceras,
    tags: Object.assign({ tipo: "manifiesto" }, etiquetas),
  });
  if (!check(manifiesto, { "manifiesto 200": (r) => r.status === 200 })) {
    sleep(1);
    return;
  }
  // Representación 0 (la primera calidad de video); el reproductor real cambia según el ancho de banda.
  const representacion = /<Representation id="(\d+)"/.exec(manifiesto.body);
  const id = representacion ? representacion[1] : "0";
  const segmentos = Math.min(MAXIMO_SEGMENTOS, Math.max(1, Math.ceil(duracionManifiesto(manifiesto.body) / SEGUNDOS_SEGMENTO)));

  const init = http.get(`${base}/init-${id}.m4s`, { headers: cabeceras, tags: Object.assign({ tipo: "init" }, etiquetas) });
  check(init, { "init 200": (r) => r.status === 200 });
  for (let numero = 1; numero <= segmentos; numero++) {
    const inicio = Date.now();
    const segmento = http.get(`${base}/seg-${id}-${String(numero).padStart(5, "0")}.m4s`, {
      headers: cabeceras,
      tags: Object.assign({ tipo: "segmento" }, etiquetas),
    });
    check(segmento, { "segmento 200": (r) => r.status === 200 });
    if (!SIN_PAUSA) {
      const restante = SEGUNDOS_SEGMENTO - (Date.now() - inicio) / 1000;
      if (restante > 0) sleep(restante);
    }
  }
}

export default reproducir;

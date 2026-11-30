// Prueba de CORRECCIÓN, no de rendimiento (SPEC 23.3): 20 VUs del MISMO usuario suben a la vez,
// repartidos entre A y B, con la cuota casi llena. Solo caben 5 videos. Al final se comprueba
// que usado_bytes <= cuota_bytes y que coincide con lo reservado más los videos que quedaron.
//
// Necesita TOKEN_INTERNO para llenar la cuota directamente (POST /usuarios/{id}/uso).
//   k6 run -e TOKEN_INTERNO=... -e USUARIOS_URL=http://A:8081,http://B:8081 \
//          -e STREAMING_URL=http://A:8083,http://B:8083 -e METADATA_URL=http://A:8082,http://B:8082 cuota-concurrente.js
import http from "k6/http";
import { check, fail, sleep } from "k6";
import { CLAVE, TOKEN_INTERNO, URLS, asegurarUsuario, comoUsuario } from "./lib/config.js";
import { enviarVideo, esperarProcesamiento } from "./subidas.js";

const SUBIDAS = 20;
const CABEN = 5;
const VIDEO_BYTES = parseInt(__ENV.VIDEO_BYTES || String(open(__ENV.VIDEO_SUBIDA || "./videos/video-5mb.mp4", "b").byteLength), 10);

export const options = {
  scenarios: { cuota: { executor: "per-vu-iterations", vus: SUBIDAS, iterations: 1, maxDuration: "30m" } },
  thresholds: { "checks{fase:final}": ["rate==1.0"] },
};

function interno(extra = {}) {
  return Object.assign({ "X-Token-Interno": TOKEN_INTERNO, "Content-Type": "application/json" }, extra);
}

function cuota(base, usuarioId) {
  return http.get(`${base}/usuarios/${usuarioId}/cuota`, { headers: comoUsuario(usuarioId) }).json();
}

export function setup() {
  if (!TOKEN_INTERNO) fail("Defina TOKEN_INTERNO");
  const usuario = asegurarUsuario(`cuota_${Date.now()}`, CLAVE);
  const inicial = cuota(URLS.usuarios[0], usuario.id);
  if (typeof inicial.disponible_bytes !== "number") fail(`Respuesta de cuota inesperada: ${JSON.stringify(inicial)}`);
  if (inicial.disponible_bytes < (CABEN + 1) * VIDEO_BYTES) fail("La cuota no alcanza para la prueba: use un video más chico");
  // Deja libre espacio para CABEN videos y medio: la sexta reserva ya no cabe.
  const relleno = inicial.disponible_bytes - Math.floor((CABEN + 0.5) * VIDEO_BYTES);
  const res = http.post(`${URLS.usuarios[0]}/usuarios/${usuario.id}/uso`, JSON.stringify({ delta_bytes: relleno }), {
    headers: interno({ "X-Id-Operacion": `relleno-${usuario.id}` }),
  });
  if (res.status !== 200) fail(`No se pudo llenar la cuota: ${res.status} ${res.body}`);
  return { usuarioId: usuario.id, relleno, cuotaBytes: inicial.cuota_bytes };
}

export default function (datos) {
  // Cada VU usa el HAProxy de su turno (url() reparte por número de VU entre A y B).
  const res = enviarVideo(datos.usuarioId, `Cuota ${__VU}`, { escenario: "cuota" });
  check(res, { "202 o 413": (r) => r.status === 202 || r.status === 413 });
  if (res.status === 202) esperarProcesamiento(datos.usuarioId, res.json().id_video, { escenario: "cuota" });
}

export function teardown(datos) {
  sleep(2);
  const estado = cuota(URLS.usuarios[0], datos.usuarioId);
  const listado = http
    .get(`${URLS.metadata[0]}/videos?ordenar=fecha&orden=desc&pagina=1&limite=50`, { headers: comoUsuario(datos.usuarioId) })
    .json()
    .videos.filter((video) => video.autor_id === datos.usuarioId && video.estado === "listo");
  const suma = listado.reduce((total, video) => total + video.tamano_original_bytes, 0);
  const tags = { tags: { fase: "final" } };
  console.log(`usado=${estado.usado_bytes} cuota=${estado.cuota_bytes} relleno=${datos.relleno} videos=${listado.length} suma=${suma}`);
  check(estado, { "usado <= cuota": (e) => e.usado_bytes <= e.cuota_bytes }, tags.tags);
  check(estado, { "usado = relleno + videos que quedaron": (e) => e.usado_bytes === datos.relleno + suma }, tags.tags);
  check(listado, { "quedaron a lo sumo 5 videos": (l) => l.length <= CABEN }, tags.tags);

  // Limpieza: borra los videos y libera el relleno.
  for (const video of listado) {
    http.del(`${URLS.streaming[0]}/videos/${video.id}`, null, { headers: comoUsuario(datos.usuarioId) });
  }
  http.post(`${URLS.usuarios[0]}/usuarios/${datos.usuarioId}/uso`, JSON.stringify({ delta_bytes: -datos.relleno }), {
    headers: interno({ "X-Id-Operacion": `liberar-relleno-${datos.usuarioId}` }),
  });
}

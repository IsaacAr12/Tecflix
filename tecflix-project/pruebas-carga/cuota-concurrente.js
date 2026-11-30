// Prueba de corrección (SPEC 23.3): 20 VUs del MISMO usuario suben a la vez, repartidos entre
// A y B, con la cuota casi llena. Al terminar: usado_bytes <= cuota_bytes y usado_bytes es la
// suma de los videos que quedaron. Una sola reserva de más es una falla (SPEC 6.9 y 17).
//
// Necesita una cuota chica para llenarla rápido: en dos-nodos-local.compose.yml ya es de 20 MB
// (25.1); en las máquinas reales, levantar Usuarios con CUOTA_POR_DEFECTO_BYTES=20971520.
//   VIDEO_SUBIDA  video de 5 MB (generar-videos.sh)
import http from 'k6/http';
import { check } from 'k6';
import exec from 'k6/execution';
import { cuota, eliminar, esperarProcesamiento, registrar, login, subir } from './lib/api.js';
import { todasLasUrls } from './lib/config.js';

const video = open(__ENV.VIDEO_SUBIDA || './datos/subida-5mb.mp4', 'b');
const VUS = parseInt(__ENV.VUS || '20', 10);

export const options = {
  scenarios: {
    cuota: { executor: 'per-vu-iterations', vus: VUS, iterations: 1, maxDuration: '10m' },
  },
  thresholds: {
    // Las comprobaciones del teardown tienen que pasar todas.
    'checks{fase:final}': ['rate==1'],
  },
};

export function setup() {
  const nombre = `cuota_${Date.now()}`;
  const creado = registrar(nombre);
  check(creado, { 'registro 201': (r) => r.status === 201 });
  const usuario = login(nombre);
  // Llena la cuota hasta que solo quepan dos subidas más: de los 20 intentos simultáneos,
  // solo esos dos pueden reservar.
  let disponible = cuota(usuario).json('disponible_bytes');
  while (disponible >= 3 * video.byteLength) {
    const res = subir(usuario, video, 'relleno', { visibilidad: 'privado' });
    if (res.status !== 202) break;
    disponible = cuota(usuario).json('disponible_bytes');
  }
  return { usuario, disponibleAlEmpezar: disponible };
}

export default function (datos) {
  // VU impar a la primera URL, par a la segunda: las reservas compiten entre A y B.
  const urls = todasLasUrls('streaming');
  const base = urls[exec.vu.idInTest % urls.length];
  const res = subir(datos.usuario, video, `concurrente ${exec.vu.idInTest}`, { baseStreaming: base });
  if (!check(res, { 'subida aceptada o rechazada por cuota': (r) => r.status === 202 || r.status === 413 })) {
    console.warn(`subida concurrente: ${res.status} ${res.error || ''}`);
  }
}

export function teardown(datos) {
  const usuario = datos.usuario;
  // Espera a que terminen las transcodificaciones (los videos con error liberan su cuota).
  const lista = http.get(`${todasLasUrls('metadata')[0]}/videos?limite=50`, {
    headers: { 'X-Usuario-Id': String(usuario.id) },
  });
  const propios = lista.json('videos').filter((v) => v.autor_id === usuario.id);
  for (const v of propios) {
    if (v.estado === 'procesando') esperarProcesamiento(usuario, v.id);
  }
  const final = http
    .get(`${todasLasUrls('metadata')[0]}/videos?limite=50`, { headers: { 'X-Usuario-Id': String(usuario.id) } })
    .json('videos')
    .filter((v) => v.autor_id === usuario.id && v.estado !== 'error');
  const suma = final.reduce((total, v) => total + v.tamano_original_bytes, 0);
  const estado = cuota(usuario).json();
  console.log(`cuota=${estado.cuota_bytes} usado=${estado.usado_bytes} suma_videos=${suma} videos=${final.length}`);
  check(estado, { 'usado <= cuota': (e) => e.usado_bytes <= e.cuota_bytes }, { fase: 'final' });
  check(estado, { 'usado = suma de los videos': (e) => e.usado_bytes === suma }, { fase: 'final' });
  if (__ENV.LIMPIAR !== '0') for (const v of final) eliminar(usuario, v.id);
}

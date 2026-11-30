// Lo que hace cada VU en cada escenario (SPEC 23.3). Los scripts de escenario y mixto.js los
// usan; así el escenario mixto corre exactamente el mismo código que los individuales.
import { check, sleep } from 'k6';
import { archivoDeVideo, cuota, detalle, eliminar, esperarProcesamiento, listar, login, subir } from './api.js';

const ORDENES = ['fecha', 'titulo', 'autor'];
const DURACION_SEGMENTO = 4; // s, la de la transcodificación (SPEC 6.6)

// El usuario de cada VU inicia sesión una sola vez (PBKDF2 es caro a propósito, SPEC 22.2).
let usuario = null;
function sesion() {
  if (usuario === null) usuario = login();
  return usuario;
}

function aleatorio(lista) {
  return lista[Math.floor(Math.random() * lista.length)];
}

export function navegar() {
  const u = sesion();
  const res = listar(u, {
    pagina: 1 + Math.floor(Math.random() * 3),
    limite: aleatorio([10, 20, 50]),
    ordenar: aleatorio(ORDENES),
    orden: aleatorio(['asc', 'desc']),
  });
  const videos = res.status === 200 ? res.json('videos') : [];
  if (videos.length > 0) detalle(u, aleatorio(videos).id);
  cuota(u);
  sleep(1 + Math.random() * 2);
}

let catalogo = null;
function videoListo(u) {
  if (catalogo === null || catalogo.length === 0) {
    const res = listar(u, { limite: 50 });
    catalogo = res.status === 200 ? res.json('videos').filter((v) => v.estado === 'listo') : [];
  }
  return catalogo.length > 0 ? aleatorio(catalogo) : null;
}

export function reproducir() {
  const u = sesion();
  const video = videoListo(u);
  if (video === null) {
    sleep(1);
    return;
  }
  const sinPausa = __ENV.SIN_PAUSA === '1';
  const manifiesto = archivoDeVideo(u, video.id, 'manifest.mpd');
  check(manifiesto, { 'manifiesto 200': (r) => r.status === 200 });
  archivoDeVideo(u, video.id, 'init-0.m4s');
  const segmentos = Math.max(1, Math.ceil((video.duracion_seg || 60) / DURACION_SEGMENTO));
  for (let n = 1; n <= segmentos; n++) {
    const res = archivoDeVideo(u, video.id, `seg-0-${String(n).padStart(5, '0')}.m4s`);
    check(res, { 'segmento 200': (r) => r.status === 200 });
    if (!sinPausa) sleep(DURACION_SEGMENTO); // a ritmo real: un segmento cada 4 s
  }
}

export function subirYBorrar(archivo) {
  const u = sesion();
  const res = subir(u, archivo, `Carga VU ${__VU} iteración ${__ITER}`);
  if (!check(res, { 'subida 202': (r) => r.status === 202 })) {
    sleep(1);
    return;
  }
  const id = res.json('id_video');
  const estado = esperarProcesamiento(u, id);
  check(estado, { 'video listo': (e) => e === 'listo' });
  if (estado !== 'procesando') check(eliminar(u, id), { 'eliminar 204': (r) => r.status === 204 });
}

// Uso real (SPEC 23.3): 70 % navegación, 25 % reproducción y 5 % subidas, en paralelo.
// Los VU del perfil elegido se reparten en esas proporciones.
import { navegar, reproducir, subirYBorrar } from './lib/escenarios.js';
import { perfil, umbralErrores } from './lib/config.js';

const video = open(__ENV.VIDEO_SUBIDA || './datos/subida-5mb.mp4', 'b');

// Copia el perfil escalando los VU a la proporción de cada escenario (al menos 1).
function proporcion(base, fraccion) {
  const copia = JSON.parse(JSON.stringify(base));
  const escalar = (n) => Math.max(1, Math.round(n * fraccion));
  if (copia.vus !== undefined) copia.vus = escalar(copia.vus);
  if (copia.startVUs !== undefined) copia.startVUs = Math.round(copia.startVUs * fraccion);
  if (copia.stages) copia.stages = copia.stages.map((s) => ({ duration: s.duration, target: escalar(s.target) }));
  return copia;
}

const base = perfil();

export const options = {
  scenarios: {
    navegacion: Object.assign(proporcion(base, 0.7), { exec: 'navegacion' }),
    reproduccion: Object.assign(proporcion(base, 0.25), { exec: 'reproduccion' }),
    subidas: Object.assign(proporcion(base, 0.05), { exec: 'subidas' }),
  },
  thresholds: {
    'http_req_duration{tipo:navegacion}': ['p(95)<500'],
    'http_req_duration{operacion:segmento}': ['p(95)<1000'],
    http_req_failed: umbralErrores(),
    // Solo para que el resumen exporte cuántos 503 (HAProxy) y errores de conexión hubo (SPEC 23.5).
    'http_reqs{status:503}': ['count>=0'],
    'http_reqs{status:0}': ['count>=0'],
  },
};

export function navegacion() {
  navegar();
}

export function reproduccion() {
  reproducir();
}

export function subidas() {
  subirYBorrar(video);
}

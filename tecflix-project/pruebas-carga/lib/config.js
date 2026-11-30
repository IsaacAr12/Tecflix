// Configuración común de los scripts de carga (SPEC 23). Todo se lee de variables de entorno
// (k6 -e NOMBRE=valor o variables del sistema), igual que los APIs (SPEC 6.2).
//
//   URL_USUARIOS, URL_METADATA, URL_STREAMING  una URL o varias separadas por comas. Con dos
//       (los HAProxy de A y B), cada VU usa una según su número: la carga se reparte.
//   PERFIL      humo | escalonado | sostenido | pico   (SPEC 23.4; humo es el del CI, 24)
//   VUS         usuarios concurrentes del perfil sostenido (80 % del límite encontrado)
//   CLAVE       clave de los usuarios sembrados (carga_0001 … carga_0500)
//   USUARIOS_SEMBRADOS  cuántos usuarios creó sembrar.js (500 por defecto)

export const CLAVE = __ENV.CLAVE || 'clave-de-carga-1';
export const USUARIOS_SEMBRADOS = parseInt(__ENV.USUARIOS_SEMBRADOS || '500', 10);
export const PREFIJO_USUARIO = 'carga_';

function lista(valor, porDefecto) {
  return (valor || porDefecto)
    .split(',')
    .map((url) => url.trim().replace(/\/+$/, ''))
    .filter((url) => url.length > 0);
}

const URLS = {
  usuarios: lista(__ENV.URL_USUARIOS, 'http://localhost:8081'),
  metadata: lista(__ENV.URL_METADATA, 'http://localhost:8082'),
  streaming: lista(__ENV.URL_STREAMING, 'http://localhost:8083'),
};

// URL base del API para este VU (en setup/teardown, __VU es 0).
export function url(api) {
  const opciones = URLS[api];
  const vu = typeof __VU === 'number' ? __VU : 0;
  return opciones[vu % opciones.length];
}

export function todasLasUrls(api) {
  return URLS[api].slice();
}

export function nombreUsuario(numero) {
  return PREFIJO_USUARIO + String(numero).padStart(4, '0');
}

// Usuario sembrado que le toca a este VU.
export function usuarioDelVu() {
  const vu = typeof __VU === 'number' && __VU > 0 ? __VU : 1;
  return nombreUsuario(((vu - 1) % USUARIOS_SEMBRADOS) + 1);
}

// SPEC 23.4. Cada escalón dura 2 minutos; la prueba se detiene sola si los errores pasan del 10 %.
const ESCALONES = [10, 25, 50, 100, 200, 400, 800];

export function perfil() {
  const nombre = __ENV.PERFIL || 'humo';
  switch (nombre) {
    case 'humo':
      return { executor: 'constant-vus', vus: parseInt(__ENV.VUS || '5', 10), duration: __ENV.DURACION || '30s' };
    case 'escalonado': {
      const stages = [];
      for (const vus of ESCALONES) {
        stages.push({ duration: '10s', target: vus }); // subida corta al escalón
        stages.push({ duration: '2m', target: vus });
      }
      return { executor: 'ramping-vus', startVUs: 0, stages, gracefulRampDown: '30s' };
    }
    case 'sostenido':
      return { executor: 'constant-vus', vus: parseInt(__ENV.VUS || '80', 10), duration: __ENV.DURACION || '10m' };
    case 'pico':
      return {
        executor: 'ramping-vus',
        startVUs: 10,
        stages: [
          { duration: '1m', target: 10 },
          { duration: '10s', target: 400 },
          { duration: '1m', target: 400 },
          { duration: '10s', target: 10 },
          { duration: '2m', target: 10 },
        ],
      };
    default:
      throw new Error(`PERFIL desconocido: ${nombre} (use humo, escalonado, sostenido o pico)`);
  }
}

// Umbral de errores de SPEC 23.5; en el perfil escalonado además corta la prueba con más de 10 %.
export function umbralErrores() {
  const umbrales = [{ threshold: 'rate<0.01' }];
  if ((__ENV.PERFIL || 'humo') === 'escalonado') {
    umbrales.push({ threshold: 'rate<0.10', abortOnFail: true, delayAbortEval: '30s' });
  }
  return umbrales;
}

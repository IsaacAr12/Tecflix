// Datos de prueba (SPEC 23.2). Se ejecuta UNA vez antes de cada serie, con los datos vacíos
// (docker compose down -v y volver a levantar):
//   - SEMBRAR_USUARIOS usuarios carga_0001 … (500 por defecto), todos con la misma clave. Se
//     crean antes porque registrar cuesta un PBKDF2 por usuario;
//   - SEMBRAR_VIDEOS videos públicos (50 por defecto) de 60 s a 720p, subidos por el flujo
//     normal; espera a que estén "listo".
//   k6 run -e URL_USUARIOS=... -e URL_METADATA=... -e URL_STREAMING=... sembrar.js
import { check, fail } from 'k6';
import exec from 'k6/execution';
import { esperarProcesamiento, login, registrar, subir } from './lib/api.js';
import { nombreUsuario } from './lib/config.js';

const USUARIOS = parseInt(__ENV.SEMBRAR_USUARIOS || '500', 10);
const VIDEOS = parseInt(__ENV.SEMBRAR_VIDEOS || '50', 10);
const AUTORES = Math.min(USUARIOS, 10); // los videos se reparten entre los primeros usuarios
const video = open(__ENV.VIDEO_SEMBRADO || './datos/sembrado-60s-720p.mp4', 'b');

export const options = {
  scenarios: {
    usuarios: { executor: 'shared-iterations', vus: Math.min(10, USUARIOS), iterations: USUARIOS, maxDuration: '30m', exec: 'crearUsuario' },
    videos: {
      executor: 'shared-iterations',
      vus: Math.max(1, Math.min(2, VIDEOS)),
      iterations: Math.max(1, VIDEOS),
      maxDuration: '60m',
      exec: 'subirVideo',
      startTime: '20s', // para entonces los autores ya existen
    },
  },
  thresholds: { checks: ['rate==1'] },
};

export function crearUsuario() {
  const numero = exec.scenario.iterationInTest + 1;
  const res = registrar(nombreUsuario(numero));
  // 409: ya existía (el sembrado se puede repetir sin borrar los datos).
  if (!check(res, { 'usuario creado o ya existía': (r) => r.status === 201 || r.status === 409 })) {
    fail(`registro de ${nombreUsuario(numero)}: ${res.status} ${res.body}`);
  }
}

export function subirVideo() {
  const numero = exec.scenario.iterationInTest + 1;
  const autor = login(nombreUsuario(1 + (numero % AUTORES)));
  const res = subir(autor, video, `Video de carga ${String(numero).padStart(3, '0')}`);
  if (!check(res, { 'subida 202': (r) => r.status === 202 })) return;
  check(esperarProcesamiento(autor, res.json('id_video')), { 'video listo': (e) => e === 'listo' });
}

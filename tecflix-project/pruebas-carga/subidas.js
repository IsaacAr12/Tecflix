// Usuarios subiendo videos (SPEC 23.3): sube un video de 5 MB, mide el 202, espera hasta "listo"
// consultando cada 3 s y al final lo borra.
//   VIDEO_SUBIDA  ruta del video de 5 MB (lo crea generar-videos.sh)
import { subirYBorrar } from './lib/escenarios.js';
import { perfil, umbralErrores } from './lib/config.js';

const video = open(__ENV.VIDEO_SUBIDA || './datos/subida-5mb.mp4', 'b');

export const options = {
  scenarios: { subidas: perfil() },
  thresholds: {
    'checks{check:video listo}': ['rate>0.99'],
    http_req_failed: umbralErrores(),
  },
};

export default function () {
  subirYBorrar(video);
}

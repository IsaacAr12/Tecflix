// Espectador (SPEC 23.3): manifiesto y luego los segmentos a ritmo real (uno cada 4 s).
// Con -e SIN_PAUSA=1 pide los segmentos sin esperar (estrés).
import { reproducir } from './lib/escenarios.js';
import { perfil, umbralErrores } from './lib/config.js';

export const options = {
  scenarios: { reproduccion: perfil() },
  thresholds: {
    // Bastante menos que los 4 s de un segmento, para que el reproductor no se quede sin datos.
    'http_req_duration{operacion:segmento}': ['p(95)<1000'],
    http_req_failed: umbralErrores(),
  },
};

export default function () {
  reproducir();
}

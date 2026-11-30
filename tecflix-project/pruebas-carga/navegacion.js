// Usuario que mira el catálogo (SPEC 23.3): login una vez; luego listado (orden y página al azar),
// detalle y cuota, con pausas de 1 a 3 s.
//   k6 run -e PERFIL=escalonado -e URL_METADATA=http://A:8082,http://B:8082 ... navegacion.js
import { navegar } from './lib/escenarios.js';
import { perfil, umbralErrores } from './lib/config.js';

export const options = {
  scenarios: { navegacion: perfil() },
  thresholds: {
    'http_req_duration{tipo:navegacion}': ['p(95)<500'],
    http_req_failed: umbralErrores(),
  },
};

export default function () {
  navegar();
}

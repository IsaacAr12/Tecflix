// Uso real (SPEC 23.3): 70 % navegación, 25 % reproducción y 5 % subidas, en paralelo. El
// perfil reparte sus VUs con esas proporciones (por ejemplo, 100 VUs = 70 + 25 + 5).
//
//   k6 run -e PERFIL=escalonado ... mixto.js
//   Prueba de failover (23.6): -e PERFIL=fijo -e VUS=<50 % del límite de C2> -e DURACION=10m
import { fail } from "k6";
import { iniciarSesion, nombreUsuario, videosListos } from "./lib/config.js";
import { escenario, submetricasPorEscalon, umbralesBase } from "./lib/perfiles.js";
export { navegar } from "./navegacion.js";
export { reproducir } from "./reproduccion.js";
export { subir } from "./subidas.js";

export const options = {
  scenarios: {
    navegacion: escenario("navegar", 0.7),
    reproduccion: escenario("reproducir", 0.25),
    subidas: escenario("subir", 0.05),
  },
  thresholds: submetricasPorEscalon(
    Object.assign(umbralesBase(), {
      "http_req_duration{escenario:navegacion}": ["p(95)<500"],
      "http_req_duration{tipo:segmento}": ["p(95)<1000"],
    }),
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

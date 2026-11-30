// Usuario que mira el catálogo (SPEC 23.3): inicia sesión una vez y luego, en ciclo, pide el
// listado (orden y página al azar), el detalle de un video y su cuota, con pausas de 1 a 3 s.
//
//   k6 run -e PERFIL=escalonado -e USUARIOS_URL=... -e METADATA_URL=... navegacion.js
import http from "k6/http";
import { check, sleep } from "k6";
import exec from "k6/execution";
import { CANTIDAD_USUARIOS, azar, comoUsuario, iniciarSesion, nombreUsuario, pausa, url } from "./lib/config.js";
import { escalonActual, escenario, submetricasPorEscalon, umbralesBase } from "./lib/perfiles.js";

export const options = {
  scenarios: { navegacion: escenario("navegar") },
  thresholds: submetricasPorEscalon(
    Object.assign(umbralesBase(), { "http_req_duration{escenario:navegacion}": ["p(95)<500"] }),
  ),
  summaryTrendStats: ["avg", "min", "med", "p(90)", "p(95)", "p(99)", "max"],
};

let sesion = null;  // una por VU

export function navegar() {
  const etiquetas = { escenario: "navegacion", escalon: escalonActual(exec.scenario.startTime) };
  if (!sesion) {
    sesion = iniciarSesion(nombreUsuario(((exec.vu.idInTest - 1) % CANTIDAD_USUARIOS) + 1));
    if (!sesion) {
      sleep(1);
      return;
    }
  }
  const cabeceras = comoUsuario(sesion.id);

  const orden = azar([
    ["fecha", "desc"],
    ["titulo", "asc"],
    ["autor", "asc"],
  ]);
  const pagina = 1 + Math.floor(Math.random() * 3);
  const listado = http.get(
    `${url("metadata")}/videos?ordenar=${orden[0]}&orden=${orden[1]}&pagina=${pagina}&limite=20`,
    { headers: Object.assign({ "Accept-Encoding": "gzip" }, cabeceras), tags: Object.assign({ operacion: "listado" }, etiquetas) },
  );
  check(listado, { "listado 200": (r) => r.status === 200 });

  const videos = listado.status === 200 ? listado.json().videos : [];
  if (videos.length > 0) {
    const detalle = http.get(`${url("metadata")}/videos/${azar(videos).id}`, {
      headers: cabeceras,
      tags: Object.assign({ operacion: "detalle" }, etiquetas),
    });
    check(detalle, { "detalle 200": (r) => r.status === 200 });
  }

  const cuota = http.get(`${url("usuarios")}/usuarios/${sesion.id}/cuota`, {
    headers: cabeceras,
    tags: Object.assign({ operacion: "cuota" }, etiquetas),
  });
  check(cuota, { "cuota 200": (r) => r.status === 200 });

  sleep(pausa(1, 3));
}

export default navegar;

// Datos de prueba (SPEC 23.2). Se ejecuta UNA vez antes de cada serie, con los datos vacíos
// (docker compose down -v y volver a levantar):
//   - CANTIDAD_USUARIOS usuarios (500): carga_0001 ... carga_0500, todos con la misma clave. Se
//     crean antes porque registrar cuesta un PBKDF2 por usuario.
//   - VIDEOS videos públicos (50) de 60 s a 720p, subidos por el flujo normal (los sube
//     carga_0001 ... carga_0005) y esperando a que queden "listo".
//
//   ./generar-videos.sh
//   k6 run -e USUARIOS_URL=... -e METADATA_URL=... -e STREAMING_URL=... sembrar.js
import http from "k6/http";
import { check } from "k6";
import exec from "k6/execution";
import { CANTIDAD_USUARIOS, asegurarUsuario, comoUsuario, nombreUsuario, url } from "./lib/config.js";
import { formulario } from "./lib/multipart.js";
import { esperarProcesamiento } from "./subidas.js";

const VIDEOS = parseInt(__ENV.VIDEOS || "50", 10);
const VIDEO = open(__ENV.VIDEO_SIEMBRA || "./videos/video-60s-720p.mp4", "b");

export const options = {
  scenarios: {
    usuarios: { executor: "shared-iterations", exec: "registrar", vus: Math.min(20, CANTIDAD_USUARIOS), iterations: CANTIDAD_USUARIOS, maxDuration: "30m" },
    videos: { executor: "shared-iterations", exec: "sembrarVideo", vus: Math.min(5, VIDEOS), iterations: VIDEOS, maxDuration: "120m" },
  },
  thresholds: { checks: ["rate==1.0"] },
};

export function registrar() {
  asegurarUsuario(nombreUsuario(exec.scenario.iterationInTest + 1));
}

export function sembrarVideo() {
  const numero = exec.scenario.iterationInTest + 1;
  const autor = asegurarUsuario(nombreUsuario(((numero - 1) % 5) + 1));
  const { cuerpo, tipo } = formulario(
    [
      ["titulo", `Video de carga ${String(numero).padStart(2, "0")}`],
      ["descripcion", "Video sembrado para las pruebas de carga (testsrc2, 60 s, 720p)"],
      ["tema", "carga"],
      ["etiquetas", JSON.stringify(["k6", "siembra"])],
      ["visibilidad", "publico"],
    ],
    { nombre: "siembra.mp4", contenido: VIDEO, tipo: "video/mp4" },
  );
  const res = http.post(`${url("streaming")}/videos`, cuerpo, {
    headers: comoUsuario(autor.id, { "Content-Type": tipo }),
    timeout: "10m",
  });
  if (!check(res, { "siembra: subida 202": (r) => r.status === 202 })) return;
  const estado = esperarProcesamiento(autor.id, res.json().id_video, {});
  check(estado, { "siembra: video listo": (e) => e === "listo" });
}

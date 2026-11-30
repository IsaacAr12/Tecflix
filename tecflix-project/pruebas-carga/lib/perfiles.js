// Perfiles de carga de la sección 23.4. Se elige con -e PERFIL=escalonado|sostenido|pico|humo.
//   escalonado  10, 25, 50, 100, 200, 400 y 800 VUs, 2 minutos cada escalón, para encontrar
//               límites. Se detiene solo si los errores superan el 10 %.
//   sostenido   VUS usuarios (por defecto 80) durante DURACION (10m), para ver degradación.
//   pico        de 10 a 400 VUs en 10 s y de vuelta, para ver cómo se recupera.
//   humo        5 VUs durante 30 s: solo comprueba que el script funciona (CI, SPEC 24).
//
// ESCALONES y DURACION_ESCALON permiten acortar el escalonado (por ejemplo para probarlo).

export const ESCALONES = (__ENV.ESCALONES || "10,25,50,100,200,400,800").split(",").map((n) => parseInt(n, 10));
const DURACION_ESCALON = __ENV.DURACION_ESCALON || "2m";

// Escalones con una subida corta (10 s) y una meseta de DURACION_ESCALON. Las métricas se
// separan por escalón con el tag "escalon" que agrega cada script (ver escalonActual()).
function etapasEscalonadas(factor) {
  const etapas = [];
  for (const vus of ESCALONES) {
    const objetivo = Math.max(1, Math.round(vus * factor));
    etapas.push({ duration: "10s", target: objetivo });
    etapas.push({ duration: DURACION_ESCALON, target: objetivo });
  }
  etapas.push({ duration: "10s", target: 0 });
  return etapas;
}

// Un escenario de k6 para `exec` con el perfil elegido. `factor` reparte los VUs cuando varios
// escenarios corren juntos (mixto.js: 0.70, 0.25 y 0.05).
export function escenario(exec, factor = 1) {
  const perfil = __ENV.PERFIL || "humo";
  const vus = (n) => Math.max(1, Math.round(n * factor));
  switch (perfil) {
    case "escalonado":
      return { executor: "ramping-vus", exec, startVUs: 0, stages: etapasEscalonadas(factor), gracefulRampDown: "30s" };
    case "sostenido":
      return {
        executor: "constant-vus",
        exec,
        vus: vus(parseInt(__ENV.VUS || "80", 10)),
        duration: __ENV.DURACION || "10m",
      };
    case "pico":
      return {
        executor: "ramping-vus",
        exec,
        startVUs: vus(10),
        stages: [
          { duration: "1m", target: vus(10) },
          { duration: "10s", target: vus(400) },
          { duration: "1m", target: vus(400) },
          { duration: "10s", target: vus(10) },
          { duration: "2m", target: vus(10) },
        ],
        gracefulRampDown: "30s",
      };
    case "fijo":
      // Carga constante para la prueba de failover (23.6): VUS durante DURACION.
      return { executor: "constant-vus", exec, vus: vus(parseInt(__ENV.VUS || "50", 10)), duration: __ENV.DURACION || "10m" };
    case "humo":
    default:
      return { executor: "constant-vus", exec, vus: vus(5), duration: __ENV.DURACION || "30s" };
  }
}

// Escalón en curso (índice desde 1) según el tiempo transcurrido, para etiquetar las métricas.
// Solo tiene sentido con PERFIL=escalonado; en los demás devuelve "0".
const segundosEscalon = (() => {
  const texto = DURACION_ESCALON;
  const numero = parseFloat(texto);
  if (texto.endsWith("ms")) return numero / 1000;
  if (texto.endsWith("m")) return numero * 60;
  if (texto.endsWith("h")) return numero * 3600;
  return numero;
})();

// inicioMs: exec.scenario.startTime (módulo k6/execution).
export function escalonActual(inicioMs) {
  if ((__ENV.PERFIL || "humo") !== "escalonado") return "0";
  const transcurrido = (Date.now() - inicioMs) / 1000;
  const indice = Math.floor(transcurrido / (10 + segundosEscalon));
  return String(Math.min(indice, ESCALONES.length - 1) + 1);
}

// Umbrales de la sección 23.5. Los de errores incluyen el corte del escalonado: si los errores
// superan el 10 %, la prueba se detiene (abortOnFail).
export function umbralesBase() {
  return {
    http_req_failed: [
      "rate<0.01",
      { threshold: "rate<0.10", abortOnFail: (__ENV.PERFIL || "humo") === "escalonado", delayAbortEval: "30s" },
    ],
  };
}

// Submétricas por escalón: con un umbral que siempre se cumple, k6 las incluye en el resumen
// (--summary-export), así cada escalón tiene su p50/p95/p99, tasa de errores y peticiones.
export function submetricasPorEscalon(umbrales, filtroExtra = "") {
  if ((__ENV.PERFIL || "humo") !== "escalonado") return umbrales;
  const extra = filtroExtra ? `,${filtroExtra}` : "";
  ESCALONES.forEach((_, i) => {
    const etiqueta = `{escalon:${i + 1}${extra}}`;
    umbrales[`http_req_duration${etiqueta}`] = umbrales[`http_req_duration${etiqueta}`] || ["max>=0"];
    umbrales[`http_req_failed${etiqueta}`] = umbrales[`http_req_failed${etiqueta}`] || ["rate>=0"];
    umbrales[`http_reqs${etiqueta}`] = umbrales[`http_reqs${etiqueta}`] || ["count>=0"];
    // 503 de HAProxy: el punto de rechazo (contrapresión, SPEC 15.1 y 23.5).
    umbrales[`http_reqs{escalon:${i + 1},status:503}`] = ["count>=0"];
  });
  return umbrales;
}

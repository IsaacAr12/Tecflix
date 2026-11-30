// Configuración común de las pruebas de carga (SPEC 23). Todo se lee de variables de entorno
// (k6 run -e NOMBRE=valor ...), para usar los mismos scripts contra V1, C1 y C2.
//
//   USUARIOS_URL, METADATA_URL, STREAMING_URL   una URL o varias separadas por comas. Con dos
//                                               HAProxy (C2) cada VU usa uno, repartidos por igual.
//   PREFIJO      prefijo de los usuarios sembrados (carga_ por defecto)
//   CANTIDAD_USUARIOS  usuarios sembrados (500 por defecto)
//   CLAVE        clave de los usuarios sembrados
//   TOKEN_INTERNO      solo para cuota-concurrente.js (llena la cuota directamente)
import http from "k6/http";
import { check, fail } from "k6";

function lista(nombre, porDefecto) {
  return (__ENV[nombre] || porDefecto)
    .split(",")
    .map((url) => url.trim().replace(/\/+$/, ""))
    .filter((url) => url.length > 0);
}

export const URLS = {
  usuarios: lista("USUARIOS_URL", "http://localhost:8081"),
  metadata: lista("METADATA_URL", "http://localhost:8082"),
  streaming: lista("STREAMING_URL", "http://localhost:8083"),
};

export const PREFIJO = __ENV.PREFIJO || "carga_";
export const CANTIDAD_USUARIOS = parseInt(__ENV.CANTIDAD_USUARIOS || "500", 10);
export const CLAVE = __ENV.CLAVE || "clave-de-carga-2026";
export const TOKEN_INTERNO = __ENV.TOKEN_INTERNO || "";

// El HAProxy que usa este VU (el navegador real también se queda con uno, SPEC 15.3).
export function url(api) {
  const opciones = URLS[api];
  const indice = typeof __VU === "number" && __VU > 0 ? (__VU - 1) % opciones.length : 0;
  return opciones[indice];
}

export function nombreUsuario(numero) {
  return `${PREFIJO}${String(numero).padStart(4, "0")}`;
}

export const JSON_HEADERS = { "Content-Type": "application/json" };

export function comoUsuario(id, extra = {}) {
  return Object.assign({ "X-Usuario-Id": String(id) }, extra);
}

// Inicia sesión y devuelve el usuario ({id, nombre_usuario, ...}) o null.
export function iniciarSesion(nombre, clave = CLAVE) {
  const res = http.post(`${url("usuarios")}/usuarios/login`, JSON.stringify({ nombre_usuario: nombre, clave }), {
    headers: JSON_HEADERS,
    tags: { operacion: "login" },
  });
  if (!check(res, { "login 200": (r) => r.status === 200 })) return null;
  return res.json();
}

// Registra el usuario si no existe y devuelve su sesión. Lo usan los scripts de siembra.
export function asegurarUsuario(nombre, clave = CLAVE) {
  const registro = http.post(
    `${url("usuarios")}/usuarios`,
    JSON.stringify({ nombre_usuario: nombre, email: `${nombre}@carga.tecflix`, clave }),
    { headers: JSON_HEADERS, tags: { operacion: "registro" }, responseCallback: http.expectedStatuses(201, 409) },
  );
  if (registro.status === 201) return registro.json();
  const sesion = iniciarSesion(nombre, clave);
  if (!sesion) fail(`No se pudo registrar ni iniciar sesión como ${nombre} (registro: ${registro.status})`);
  return sesion;
}

// Videos públicos y listos (para reproducir). Se piden en setup(), una sola vez por prueba.
export function videosListos(usuarioId, maximo = 50) {
  const res = http.get(`${url("metadata")}/videos?ordenar=fecha&orden=desc&pagina=1&limite=${maximo}`, {
    headers: comoUsuario(usuarioId),
  });
  if (res.status !== 200) fail(`No se pudo listar videos: ${res.status}`);
  return res
    .json()
    .videos.filter((video) => video.estado === "listo" && video.visibilidad === "publico")
    .map((video) => ({ id: video.id, duracion: video.duracion_seg }));
}

export function azar(lista) {
  return lista[Math.floor(Math.random() * lista.length)];
}

export function pausa(minimo, maximo) {
  return minimo + Math.random() * (maximo - minimo);
}

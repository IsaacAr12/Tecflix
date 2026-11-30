// Cliente HTTP común de los tres APIs (SPEC 12.3, 12.5 y 15.3).
import type { NombreApi } from "../config";
import { marcarActiva, urlsEnOrden } from "./failover";

// Error de un API. `estado` es el código HTTP (0 si el API no respondió) y `codigo` el de la
// tabla de la sección 6.4 del SPEC (por ejemplo CUOTA_EXCEDIDA).
export class ErrorApi extends Error {
  readonly estado: number;
  readonly codigo: string;

  constructor(estado: number, codigo: string, mensaje: string) {
    super(mensaje);
    this.name = "ErrorApi";
    this.estado = estado;
    this.codigo = codigo;
  }
}

export const MENSAJE_SIN_CONEXION = "No se pudo conectar con el servidor";

function esObjeto(valor: unknown): valor is Record<string, unknown> {
  return typeof valor === "object" && valor !== null;
}

// Convierte la respuesta de error {"error": {"codigo", "mensaje"}} en un ErrorApi. Muestra el
// `mensaje` del API y nunca el cuerpo crudo.
export function errorDeRespuesta(estado: number, cuerpo: unknown): ErrorApi {
  const detalle = esObjeto(cuerpo) ? cuerpo["error"] : undefined;
  if (esObjeto(detalle) && typeof detalle["mensaje"] === "string") {
    const codigo = typeof detalle["codigo"] === "string" ? detalle["codigo"] : "ERROR_INTERNO";
    return new ErrorApi(estado, codigo, detalle["mensaje"]);
  }
  return new ErrorApi(estado, "ERROR_INTERNO", `El servidor respondió con el error ${estado}`);
}

export function leerJson(texto: string): unknown {
  try {
    return texto.length > 0 ? JSON.parse(texto) : undefined;
  } catch {
    return undefined;
  }
}

// Tiempo máximo de cada intento. Si una máquina está apagada, la conexión no se rechaza: queda
// esperando. Pasado este tiempo se prueba con el otro HAProxy.
export const LIMITE_INTENTO_MS = 10_000;

export interface OpcionesPeticion {
  metodo?: "GET" | "POST" | "PUT" | "DELETE";
  usuarioId?: number;
  cuerpo?: unknown;
  signal?: AbortSignal;
  // Si un error de red permite repetir la petición en el otro HAProxy. Por defecto, todo menos
  // POST (SPEC 15.3); el login y el registro lo activan.
  reintentable?: boolean;
  // Se llama cada vez que la petición se repite en otra URL.
  alReintentar?: () => void;
}

export function esCancelacion(error: unknown): boolean {
  return error instanceof DOMException && error.name === "AbortError";
}

// Un intento contra una URL. Distingue la cancelación del usuario (se propaga tal cual) del
// tiempo agotado de este intento (se trata como un error de red).
async function intentar(url: string, init: RequestInit, signal?: AbortSignal): Promise<Response> {
  const controlador = new AbortController();
  const abortar = () => controlador.abort();
  if (signal?.aborted) abortar();
  signal?.addEventListener("abort", abortar);
  const limite = setTimeout(abortar, LIMITE_INTENTO_MS);
  try {
    return await fetch(url, { ...init, signal: controlador.signal });
  } catch (error) {
    if (controlador.signal.aborted && !signal?.aborted) throw new TypeError("Tiempo de espera agotado");
    throw error;
  } finally {
    clearTimeout(limite);
    signal?.removeEventListener("abort", abortar);
  }
}

// Petición a un API por su ruta (por ejemplo "/usuarios/7"). Si el HAProxy activo no responde,
// la repite en el otro. Una respuesta HTTP, aunque sea un error, nunca cambia de URL.
export async function pedir<T>(api: NombreApi, ruta: string, opciones: OpcionesPeticion = {}): Promise<T> {
  const { metodo = "GET", usuarioId, cuerpo, signal, alReintentar } = opciones;
  const reintentable = opciones.reintentable ?? metodo !== "POST";
  const cabeceras: Record<string, string> = {};
  if (usuarioId !== undefined) cabeceras["X-Usuario-Id"] = String(usuarioId);
  if (cuerpo !== undefined) cabeceras["Content-Type"] = "application/json";
  const init: RequestInit = {
    method: metodo,
    headers: cabeceras,
    body: cuerpo === undefined ? undefined : JSON.stringify(cuerpo),
  };

  const urls = urlsEnOrden(api);
  let respuesta: Response | undefined;
  for (const [indice, base] of urls.entries()) {
    try {
      respuesta = await intentar(base + ruta, init, signal);
    } catch (error) {
      if (esCancelacion(error)) throw error;
      if (!reintentable || indice + 1 === urls.length) break;
      alReintentar?.();
      continue;
    }
    marcarActiva(api, base);
    break;
  }
  if (respuesta === undefined) throw new ErrorApi(0, "SERVICIO_NO_DISPONIBLE", MENSAJE_SIN_CONEXION);

  if (respuesta.status === 204) return undefined as T;
  const datos = leerJson(await respuesta.text());
  if (!respuesta.ok) throw errorDeRespuesta(respuesta.status, datos);
  return datos as T;
}

// Cliente HTTP común de los tres APIs (SPEC 12.3 y 12.5).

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

export interface OpcionesPeticion {
  metodo?: "GET" | "POST" | "PUT" | "DELETE";
  usuarioId?: number;
  cuerpo?: unknown;
  signal?: AbortSignal;
}

export function esCancelacion(error: unknown): boolean {
  return error instanceof DOMException && error.name === "AbortError";
}

export async function pedir<T>(url: string, opciones: OpcionesPeticion = {}): Promise<T> {
  const { metodo = "GET", usuarioId, cuerpo, signal } = opciones;
  const cabeceras: Record<string, string> = {};
  if (usuarioId !== undefined) cabeceras["X-Usuario-Id"] = String(usuarioId);
  if (cuerpo !== undefined) cabeceras["Content-Type"] = "application/json";

  let respuesta: Response;
  try {
    respuesta = await fetch(url, {
      method: metodo,
      headers: cabeceras,
      body: cuerpo === undefined ? undefined : JSON.stringify(cuerpo),
      signal,
    });
  } catch (error) {
    if (esCancelacion(error)) throw error;
    throw new ErrorApi(0, "SERVICIO_NO_DISPONIBLE", MENSAJE_SIN_CONEXION);
  }

  if (respuesta.status === 204) return undefined as T;
  const datos = leerJson(await respuesta.text());
  if (!respuesta.ok) throw errorDeRespuesta(respuesta.status, datos);
  return datos as T;
}

// Failover entre los HAProxy de las máquinas A y B (SPEC 15.3). Por cada API se recuerda la
// última URL que respondió; las peticiones siguientes empiezan por ella.
import { leerConfiguracion, type NombreApi } from "../config";

const activas = new Map<NombreApi, string>();

// Las URL del API, empezando por la activa.
export function urlsEnOrden(api: NombreApi): string[] {
  const urls = leerConfiguracion()[api];
  const activa = activas.get(api);
  const indice = activa === undefined ? -1 : urls.indexOf(activa);
  return indice <= 0 ? urls : [...urls.slice(indice), ...urls.slice(0, indice)];
}

export function urlActiva(api: NombreApi): string {
  return urlsEnOrden(api)[0] as string;
}

export function marcarActiva(api: NombreApi, url: string): void {
  activas.set(api, url);
}

// Base (una de las URL configuradas) con la que empieza `uri`, si alguna coincide.
function baseDe(api: NombreApi, uri: string): string | undefined {
  return leerConfiguracion()[api].find((base) => uri === base || uri.startsWith(`${base}/`));
}

// La misma ruta en cada HAProxy, con el activo primero. Shaka prueba las URI en orden en cada
// reintento, así la reproducción sigue si un HAProxy cae a mitad del video.
export function urlsEquivalentes(api: NombreApi, uri: string): string[] {
  const base = baseDe(api, uri);
  if (base === undefined) return [uri];
  const resto = uri.slice(base.length);
  return urlsEnOrden(api).map((otra) => otra + resto);
}

// Marca como activa la base de una URI que sí respondió (la usa el reproductor).
export function marcarActivaPorUri(api: NombreApi, uri: string): void {
  const base = baseDe(api, uri);
  if (base !== undefined) marcarActiva(api, base);
}

// Solo para las pruebas.
export function reiniciarFailover(): void {
  activas.clear();
}

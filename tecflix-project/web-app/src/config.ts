// Configuración en tiempo de ejecución (SPEC 12.2). Las URL de los APIs no se escriben en el
// código ni se fijan al compilar: las define config.js, que carga index.html antes de la app.
// V2.0 (SPEC 15.3): cada variable puede traer una lista separada por comas (los dos HAProxy).

export interface ConfiguracionApis {
  usuarios: string[];
  metadata: string[];
  streaming: string[];
}

export type NombreApi = keyof ConfiguracionApis;

declare global {
  interface Window {
    TECFLIX_CONFIG?: Record<string, string | undefined>;
  }
}

// Falta una URL o no es http(s). La aplicación lo muestra en pantalla en lugar de fallar en silencio.
export class ErrorConfiguracion extends Error {}

function leerUrl(nombre: string, valor: string): string {
  let url: URL;
  try {
    url = new URL(valor);
  } catch {
    throw new ErrorConfiguracion(`${nombre} no es una URL válida: "${valor}"`);
  }
  if (url.protocol !== "http:" && url.protocol !== "https:") {
    throw new ErrorConfiguracion(`${nombre} debe empezar con http:// o https://`);
  }
  return valor.replace(/\/+$/, "");
}

// Se valida CADA URL de la lista.
function leerUrls(nombre: string, valor: string | undefined): string[] {
  const urls = (valor ?? "").split(",").map((parte) => parte.trim()).filter((parte) => parte.length > 0);
  if (urls.length === 0) throw new ErrorConfiguracion(`Falta ${nombre} en config.js`);
  return urls.map((url) => leerUrl(nombre, url));
}

export function leerConfiguracion(origen: Window["TECFLIX_CONFIG"] = window.TECFLIX_CONFIG): ConfiguracionApis {
  return {
    usuarios: leerUrls("URL_API_USUARIOS", origen?.URL_API_USUARIOS),
    metadata: leerUrls("URL_API_METADATA", origen?.URL_API_METADATA),
    streaming: leerUrls("URL_API_STREAMING", origen?.URL_API_STREAMING),
  };
}

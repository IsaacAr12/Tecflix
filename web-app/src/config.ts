// Configuración en tiempo de ejecución (SPEC 12.2). Las URL de los APIs no se escriben en el
// código ni se fijan al compilar: las define config.js, que carga index.html antes de la app.

export interface ConfiguracionApis {
  urlUsuarios: string;
  urlMetadata: string;
  urlStreaming: string;
}

declare global {
  interface Window {
    TECFLIX_CONFIG?: Record<string, string | undefined>;
  }
}

// Falta una URL o no es http(s). La aplicación lo muestra en pantalla en lugar de fallar en silencio.
export class ErrorConfiguracion extends Error {}

function leerUrl(nombre: string, valor: string | undefined): string {
  if (!valor) throw new ErrorConfiguracion(`Falta ${nombre} en config.js`);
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

export function leerConfiguracion(origen: Window["TECFLIX_CONFIG"] = window.TECFLIX_CONFIG): ConfiguracionApis {
  return {
    urlUsuarios: leerUrl("URL_API_USUARIOS", origen?.URL_API_USUARIOS),
    urlMetadata: leerUrl("URL_API_METADATA", origen?.URL_API_METADATA),
    urlStreaming: leerUrl("URL_API_STREAMING", origen?.URL_API_STREAMING),
  };
}

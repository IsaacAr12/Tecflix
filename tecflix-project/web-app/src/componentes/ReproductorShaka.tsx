import { useEffect, useRef, useState } from "react";
import shaka from "shaka-player/dist/shaka-player.compiled";
import { marcarActivaPorUri, urlsEquivalentes } from "../api/failover";

interface Props {
  urlManifiesto: string;
  usuarioId: number;
}

// Cuando el manifiesto o un segmento responde con un HTTP de error, Shaka lo reporta con el código 1001
// (BAD_HTTP_STATUS) y el estado en data[1].
const BAD_HTTP_STATUS = 1001;

// SPEC 15.3: con varias URI por petición, Shaka pasa a la siguiente en cada reintento. Cuatro
// intentos alcanzan para probar los dos HAProxy dos veces; connectionTimeout evita esperar
// demasiado a una máquina apagada.
const REINTENTOS = {
  maxAttempts: 4,
  baseDelay: 500,
  backoffFactor: 2,
  fuzzFactor: 0.5,
  timeout: 20_000,
  stallTimeout: 5_000,
  connectionTimeout: 3_000,
};

interface PeticionShaka {
  headers: Record<string, string>;
  uris?: string[];
}

export function mensajeDeErrorShaka(error: unknown): string {
  const e = error as { code?: number; data?: unknown[] } | null;
  if (e && e.code === BAD_HTTP_STATUS) {
    const estado = e.data?.[1];
    if (estado === 404) return "El video no existe o no tiene permiso para verlo.";
    if (estado === 409) return "El video todavía se está procesando.";
    if (estado === 403) return "No tiene permiso para ver este video.";
  }
  return "No se pudo reproducir el video.";
}

// Reproduce un video DASH enviando X-Usuario-Id en cada petición (manifiesto y segmentos).
export function ReproductorShaka({ urlManifiesto, usuarioId }: Props) {
  const video = useRef<HTMLVideoElement>(null);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    const elemento = video.current;
    if (elemento === null) return;
    shaka.polyfill.installAll();
    if (!shaka.Player.isBrowserSupported()) {
      setError("Este navegador no puede reproducir el video.");
      return;
    }
    const reproductor = new shaka.Player();
    let activo = true;
    const alFallar = (evento: Event) => {
      if (activo) setError(mensajeDeErrorShaka((evento as Event & { detail?: unknown }).detail));
    };
    reproductor.addEventListener("error", alFallar);
    reproductor.configure({ manifest: { retryParameters: REINTENTOS }, streaming: { retryParameters: REINTENTOS } });
    const red = reproductor.getNetworkingEngine();
    red?.registerRequestFilter((_tipo: unknown, peticion: PeticionShaka) => {
      peticion.headers["X-Usuario-Id"] = String(usuarioId);
      const primera = peticion.uris?.[0];
      if (primera !== undefined) peticion.uris = urlsEquivalentes("streaming", primera);
    });
    // La URI que respondió pasa a ser la primera en las peticiones siguientes.
    red?.registerResponseFilter((_tipo: unknown, respuesta: { uri: string }) => {
      marcarActivaPorUri("streaming", respuesta.uri);
    });
    reproductor
      .attach(elemento)
      .then(() => reproductor.load(urlManifiesto))
      .catch((e: unknown) => {
        if (activo) setError(mensajeDeErrorShaka(e));
      });
    return () => {
      activo = false;
      void reproductor.destroy();
    };
  }, [urlManifiesto, usuarioId]);

  return (
    <div className="reproductor">
      <video ref={video} controls />
      {error !== null && <p role="alert" className="error">{error}</p>}
    </div>
  );
}

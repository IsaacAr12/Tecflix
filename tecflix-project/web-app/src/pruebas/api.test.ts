import { afterEach, describe, expect, it, vi } from "vitest";
import { ErrorConfiguracion, leerConfiguracion } from "../config";
import { ErrorApi, MENSAJE_SIN_CONEXION, errorDeRespuesta, esCancelacion, leerJson, pedir } from "../api/http";
import { actualizarVideo, listarVideos, obtenerVideo } from "../api/metadata";
import { marcarActiva, marcarActivaPorUri, urlActiva, urlsEnOrden, urlsEquivalentes } from "../api/failover";
import { LIMITE_INTENTO_MS } from "../api/http";
import { eliminarVideo, subirVideo, urlManifiesto, MENSAJE_CONEXION_CORTADA } from "../api/streaming";
import { iniciarSesion, obtenerCuota, obtenerUsuario, registrar } from "../api/usuarios";
import { CUOTA, USUARIO, crearVideo, errorApi, falsearFetch, respuesta } from "./ayudas";

afterEach(() => vi.unstubAllGlobals());

describe("config", () => {
  it("lee y limpia las URL", () => {
    expect(leerConfiguracion({ URL_API_USUARIOS: "http://a/", URL_API_METADATA: "https://b", URL_API_STREAMING: "http://c///" })).toEqual({
      usuarios: ["http://a"], metadata: ["https://b"], streaming: ["http://c"],
    });
  });
  it("acepta listas separadas por comas y valida cada URL (SPEC 15.3)", () => {
    const ok = { URL_API_USUARIOS: "http://a:8081/, http://b:8081", URL_API_METADATA: "http://a,,http://b", URL_API_STREAMING: "http://c" };
    expect(leerConfiguracion(ok)).toEqual({
      usuarios: ["http://a:8081", "http://b:8081"], metadata: ["http://a", "http://b"], streaming: ["http://c"],
    });
    expect(() => leerConfiguracion({ ...ok, URL_API_STREAMING: " , " })).toThrow(/Falta URL_API_STREAMING/);
    expect(() => leerConfiguracion({ ...ok, URL_API_METADATA: "http://a,ftp://b" })).toThrow(/http/);
  });
  it("lee window.TECFLIX_CONFIG por defecto", () => {
    expect(leerConfiguracion().usuarios).toEqual(["http://usuarios.test"]);
  });
  it("rechaza faltantes, inválidas y otros protocolos", () => {
    const ok = { URL_API_USUARIOS: "http://a", URL_API_METADATA: "http://b", URL_API_STREAMING: "http://c" };
    window.TECFLIX_CONFIG = undefined;
    expect(() => leerConfiguracion()).toThrow(ErrorConfiguracion);
    expect(() => leerConfiguracion({ ...ok, URL_API_METADATA: "" })).toThrow(/Falta URL_API_METADATA/);
    expect(() => leerConfiguracion({ ...ok, URL_API_STREAMING: "no es url" })).toThrow(/no es una URL válida/);
    expect(() => leerConfiguracion({ ...ok, URL_API_USUARIOS: "ftp://x" })).toThrow(/http/);
  });
});

describe("http", () => {
  it("errorDeRespuesta usa el mensaje del API o uno genérico", () => {
    const e = errorDeRespuesta(409, errorApi("CONFLICTO", "ya existe"));
    expect(e).toMatchObject({ estado: 409, codigo: "CONFLICTO", message: "ya existe", name: "ErrorApi" });
    expect(errorDeRespuesta(500, { error: { mensaje: "x" } }).codigo).toBe("ERROR_INTERNO");
    expect(errorDeRespuesta(502, "<html>").message).toContain("502");
    expect(errorDeRespuesta(500, null).message).toContain("500");
  });
  it("leerJson tolera vacío e inválido", () => {
    expect(leerJson("")).toBeUndefined();
    expect(leerJson("{no")).toBeUndefined();
    expect(leerJson('{"a":1}')).toEqual({ a: 1 });
  });
  it("pedir envía cabeceras y cuerpo", async () => {
    const f = falsearFetch(() => respuesta(200, { ok: 1 }));
    await expect(pedir("usuarios", "/x", { metodo: "POST", usuarioId: 3, cuerpo: { a: 1 } })).resolves.toEqual({ ok: 1 });
    expect(f.mock.calls[0]?.[0]).toBe("http://usuarios.test/x");
    const init = f.mock.calls[0]?.[1] as RequestInit;
    expect(init.method).toBe("POST");
    expect(init.headers).toMatchObject({ "X-Usuario-Id": "3", "Content-Type": "application/json" });
    expect(init.body).toBe('{"a":1}');
  });
  it("pedir sin usuario ni cuerpo no agrega cabeceras", async () => {
    const f = falsearFetch(() => respuesta(200, {}));
    await pedir("metadata", "/x");
    expect((f.mock.calls[0]?.[1] as RequestInit).headers).toEqual({});
  });
  it("pedir devuelve undefined en 204", async () => {
    falsearFetch(() => new Response(null, { status: 204 }));
    await expect(pedir("metadata", "/x")).resolves.toBeUndefined();
  });
  it("pedir lanza ErrorApi con la respuesta de error", async () => {
    falsearFetch(() => respuesta(403, errorApi("PROHIBIDO", "no")));
    await expect(pedir("metadata", "/x")).rejects.toMatchObject({ estado: 403, codigo: "PROHIBIDO" });
  });
  it("pedir convierte un fallo de red en ErrorApi de estado 0", async () => {
    vi.stubGlobal("fetch", vi.fn().mockRejectedValue(new TypeError("fallo")));
    const e = await pedir("metadata", "/x").catch((x: unknown) => x);
    expect(e).toBeInstanceOf(ErrorApi);
    expect(e).toMatchObject({ estado: 0, message: MENSAJE_SIN_CONEXION });
  });
  it("pedir propaga la cancelación", async () => {
    vi.stubGlobal("fetch", vi.fn().mockRejectedValue(new DOMException("x", "AbortError")));
    const e = await pedir("metadata", "/x").catch((x: unknown) => x);
    expect(esCancelacion(e)).toBe(true);
    expect(esCancelacion(new Error("x"))).toBe(false);
  });
});

describe("api de usuarios", () => {
  it("usa las rutas y cuerpos esperados", async () => {
    const f = falsearFetch((url) => (url.endsWith("/cuota") ? respuesta(200, CUOTA) : respuesta(200, USUARIO)));
    await registrar({ nombre_usuario: "ana", email: "a@b.cr", clave: "12345678" });
    await iniciarSesion({ nombre_usuario: "ana", clave: "12345678" });
    await obtenerUsuario(7);
    await expect(obtenerCuota(7)).resolves.toEqual(CUOTA);
    expect(f.mock.calls.map((c) => c[0])).toEqual([
      "http://usuarios.test/usuarios", "http://usuarios.test/usuarios/login",
      "http://usuarios.test/usuarios/7", "http://usuarios.test/usuarios/7/cuota",
    ]);
    expect(JSON.parse(String((f.mock.calls[1]?.[1] as RequestInit).body))).toEqual({ nombre_usuario: "ana", clave: "12345678" });
    expect((f.mock.calls[2]?.[1] as RequestInit).headers).toMatchObject({ "X-Usuario-Id": "7" });
  });
});

describe("api de metadata", () => {
  it("lista con orden y paginación del servidor", async () => {
    const f = falsearFetch(() => respuesta(200, { videos: [], pagina: 2, limite: 10, total: 0, total_paginas: 1 }));
    await listarVideos({ ordenar: "titulo", orden: "asc", pagina: 2, limite: 10 }, 7);
    expect(f.mock.calls[0]?.[0]).toBe("http://metadata.test/videos?ordenar=titulo&orden=asc&pagina=2&limite=10");
  });
  it("obtiene y actualiza", async () => {
    const f = falsearFetch(() => respuesta(200, crearVideo()));
    await obtenerVideo("a/b", 7);
    const datos = { titulo: "t", descripcion: "", tema: "", etiquetas: [], visibilidad: "privado" as const };
    await actualizarVideo("v1", datos, 7);
    expect(f.mock.calls[0]?.[0]).toBe("http://metadata.test/videos/a%2Fb");
    const put = f.mock.calls[1]?.[1] as RequestInit;
    expect(put.method).toBe("PUT");
    expect(JSON.parse(String(put.body))).toEqual(datos);
  });
});

class XhrFalso {
  static ultima: XhrFalso;
  upload: { onprogress: ((e: { lengthComputable: boolean; loaded: number; total: number }) => void) | null } = { onprogress: null };
  onload: (() => void) | null = null;
  onerror: (() => void) | null = null;
  onabort: (() => void) | null = null;
  status = 0;
  responseText = "";
  cabeceras: Record<string, string> = {};
  metodo = "";
  url = "";
  cuerpo: FormData | null = null;
  constructor() { XhrFalso.ultima = this; }
  open(m: string, u: string) { this.metodo = m; this.url = u; }
  setRequestHeader(k: string, v: string) { this.cabeceras[k] = v; }
  send(c: FormData) { this.cuerpo = c; }
  abort() { this.onabort?.(); }
}

describe("api de streaming", () => {
  const datos = { titulo: "t", descripcion: "d", tema: "m", etiquetas: ["a"], visibilidad: "publico" as const };
  const archivo = new File(["x"], "v.mp4");

  it("arma la URL del manifiesto y elimina", async () => {
    expect(urlManifiesto("a b")).toBe("http://streaming.test/videos/a%20b/manifest.mpd");
    const f = falsearFetch(() => new Response(null, { status: 204 }));
    await eliminarVideo("v1", 7);
    expect(f.mock.calls[0]).toMatchObject(["http://streaming.test/videos/v1", { method: "DELETE" }]);
  });

  it("sube con el archivo al final y reporta progreso", async () => {
    vi.stubGlobal("XMLHttpRequest", XhrFalso);
    const avances: number[] = [];
    const promesa = subirVideo({ datos, archivo, usuarioId: 7, alProgresar: (f) => avances.push(f) });
    const x = XhrFalso.ultima;
    expect(x.cabeceras["X-Usuario-Id"]).toBe("7");
    expect([...(x.cuerpo?.keys() ?? [])]).toEqual(["titulo", "descripcion", "tema", "etiquetas", "visibilidad", "archivo"]);
    expect(x.cuerpo?.get("etiquetas")).toBe('["a"]');
    x.upload.onprogress?.({ lengthComputable: true, loaded: 1, total: 4 });
    x.upload.onprogress?.({ lengthComputable: false, loaded: 1, total: 0 });
    x.status = 202;
    x.responseText = '{"id_video":"v9","estado":"procesando"}';
    x.onload?.();
    await expect(promesa).resolves.toEqual({ id_video: "v9", estado: "procesando" });
    expect(avances).toEqual([0.25]);
  });

  it("sube sin callback de progreso", async () => {
    vi.stubGlobal("XMLHttpRequest", XhrFalso);
    const promesa = subirVideo({ datos, archivo, usuarioId: 7 });
    XhrFalso.ultima.upload.onprogress?.({ lengthComputable: true, loaded: 1, total: 2 });
    XhrFalso.ultima.status = 202;
    XhrFalso.ultima.responseText = "{}";
    XhrFalso.ultima.onload?.();
    await promesa;
  });

  it("rechaza con el error del API, con conexión cortada y al cancelar", async () => {
    vi.stubGlobal("XMLHttpRequest", XhrFalso);
    const a = subirVideo({ datos, archivo, usuarioId: 7 });
    XhrFalso.ultima.status = 413;
    XhrFalso.ultima.responseText = JSON.stringify(errorApi("CUOTA_EXCEDIDA", "sin espacio"));
    XhrFalso.ultima.onload?.();
    await expect(a).rejects.toMatchObject({ estado: 413, codigo: "CUOTA_EXCEDIDA" });

    const b = subirVideo({ datos, archivo, usuarioId: 7 });
    XhrFalso.ultima.onerror?.();
    await expect(b).rejects.toMatchObject({ estado: 0, message: MENSAJE_CONEXION_CORTADA });

    const control = new AbortController();
    const c = subirVideo({ datos, archivo, usuarioId: 7, signal: control.signal });
    control.abort();
    const e = await c.catch((x: unknown) => x);
    expect(esCancelacion(e)).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// V2.0: failover entre los dos HAProxy (SPEC 15.3)
// ---------------------------------------------------------------------------

const DOS_NODOS = {
  URL_API_USUARIOS: "http://a:8081,http://b:8081",
  URL_API_METADATA: "http://a:8082,http://b:8082",
  URL_API_STREAMING: "http://a:8083,http://b:8083",
};

// fetch que falla con error de red para las URL de la máquina A.
function aCaida(manejador: (url: string, init: RequestInit) => Response) {
  return falsearFetch((url, init) => {
    if (url.startsWith("http://a:")) throw new TypeError("Failed to fetch");
    return manejador(url, init);
  });
}

describe("failover", () => {
  it("ordena las URL empezando por la activa", () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    expect(urlsEnOrden("metadata")).toEqual(["http://a:8082", "http://b:8082"]);
    marcarActiva("metadata", "http://b:8082");
    expect(urlsEnOrden("metadata")).toEqual(["http://b:8082", "http://a:8082"]);
    expect(urlActiva("metadata")).toBe("http://b:8082");
    expect(urlActiva("usuarios")).toBe("http://a:8081");  // cada API por separado
    marcarActiva("usuarios", "http://ya-no-existe");
    expect(urlActiva("usuarios")).toBe("http://a:8081");
  });

  it("da la misma ruta en cada HAProxy, con el activo primero", () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    expect(urlsEquivalentes("streaming", "http://a:8083/videos/v1/seg1.m4s")).toEqual([
      "http://a:8083/videos/v1/seg1.m4s", "http://b:8083/videos/v1/seg1.m4s",
    ]);
    marcarActivaPorUri("streaming", "http://b:8083/videos/v1/seg1.m4s");
    expect(urlsEquivalentes("streaming", "http://a:8083/videos/v1/seg2.m4s")[0]).toBe("http://b:8083/videos/v1/seg2.m4s");
    expect(urlsEquivalentes("streaming", "http://otro/x")).toEqual(["http://otro/x"]);
    marcarActivaPorUri("streaming", "http://otro/x");  // no cambia nada
    expect(urlActiva("streaming")).toBe("http://b:8083");
  });

  it("un GET pasa al otro HAProxy si el activo no responde, y lo recuerda", async () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    const f = aCaida(() => respuesta(200, USUARIO));
    await expect(obtenerUsuario(7)).resolves.toEqual(USUARIO);
    await obtenerCuota(7);
    expect(f.mock.calls.map((c) => c[0])).toEqual([
      "http://a:8081/usuarios/7", "http://b:8081/usuarios/7", "http://b:8081/usuarios/7/cuota",
    ]);
  });

  it("una respuesta de error no cambia de HAProxy", async () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    const f = falsearFetch(() => respuesta(503, errorApi("SERVICIO_NO_DISPONIBLE", "saturado")));
    await expect(obtenerVideo("v1", 7)).rejects.toMatchObject({ estado: 503 });
    expect(f).toHaveBeenCalledTimes(1);
  });

  it("un POST no se repite, salvo el login y el registro", async () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    const f = aCaida(() => respuesta(200, USUARIO));
    await expect(pedir("usuarios", "/usuarios/7/algo", { metodo: "POST" })).rejects.toMatchObject({ estado: 0 });
    expect(f).toHaveBeenCalledTimes(1);
    await expect(iniciarSesion({ nombre_usuario: "ana", clave: "12345678" })).resolves.toEqual(USUARIO);
    expect(f.mock.calls.at(-1)?.[0]).toBe("http://b:8081/usuarios/login");
  });

  it("todas caídas: error de red", async () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    const f = falsearFetch(() => {
      throw new TypeError("Failed to fetch");
    });
    await expect(eliminarVideo("v1", 7)).rejects.toMatchObject({ estado: 0, message: MENSAJE_SIN_CONEXION });
    expect(f).toHaveBeenCalledTimes(2);
  });

  it("registro repetido que responde 409: el primero llegó, se inicia sesión", async () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    const f = aCaida((url) => (url.endsWith("/login") ? respuesta(200, USUARIO) : respuesta(409, errorApi("CONFLICTO", "ya existe"))));
    await expect(registrar({ nombre_usuario: "ana", email: "a@b.cr", clave: "12345678" })).resolves.toEqual(USUARIO);
    expect(f.mock.calls.map((c) => c[0])).toEqual([
      "http://a:8081/usuarios", "http://b:8081/usuarios", "http://b:8081/usuarios/login",
    ]);
  });

  it("registro repetido con 409 de verdad: se informa el conflicto", async () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    aCaida((url) => (url.endsWith("/login") ? respuesta(401, errorApi("NO_AUTENTICADO", "clave")) : respuesta(409, errorApi("CONFLICTO", "ya existe"))));
    await expect(registrar({ nombre_usuario: "ana", email: "a@b.cr", clave: "x" })).rejects.toMatchObject({ estado: 409, message: "ya existe" });
  });

  it("un 409 sin repetición no intenta el login", async () => {
    const f = falsearFetch(() => respuesta(409, errorApi("CONFLICTO", "ya existe")));
    await expect(registrar({ nombre_usuario: "ana", email: "a@b.cr", clave: "x" })).rejects.toMatchObject({ estado: 409 });
    expect(f).toHaveBeenCalledTimes(1);
  });

  it("un HAProxy que no contesta se abandona al vencer el tiempo del intento", async () => {
    vi.useFakeTimers();
    try {
      window.TECFLIX_CONFIG = DOS_NODOS;
      const f = vi.fn((url: string, init: RequestInit) => {
        if (url.startsWith("http://b:")) return Promise.resolve(respuesta(200, USUARIO));
        // Máquina apagada: no responde hasta que se cancela.
        return new Promise<Response>((_resolver, rechazar) => {
          init.signal?.addEventListener("abort", () => rechazar(new DOMException("x", "AbortError")));
        });
      });
      vi.stubGlobal("fetch", f);
      const promesa = obtenerUsuario(7);
      await vi.advanceTimersByTimeAsync(LIMITE_INTENTO_MS);
      await expect(promesa).resolves.toEqual(USUARIO);
      expect(f).toHaveBeenCalledTimes(2);
    } finally {
      vi.useRealTimers();
    }
  });

  it("la cancelación del usuario no se reintenta", async () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    const control = new AbortController();
    control.abort();
    const f = vi.fn((_url: string, init: RequestInit) =>
      init.signal?.aborted ? Promise.reject(new DOMException("x", "AbortError")) : Promise.resolve(respuesta(200, {})));
    vi.stubGlobal("fetch", f);
    const e = await listarVideos({ ordenar: "titulo", orden: "asc", pagina: 1, limite: 10 }, 7, control.signal).catch((x: unknown) => x);
    expect(esCancelacion(e)).toBe(true);
    expect(f).toHaveBeenCalledTimes(1);
  });

  it("la subida y el manifiesto usan el HAProxy activo", () => {
    window.TECFLIX_CONFIG = DOS_NODOS;
    marcarActiva("streaming", "http://b:8083");
    expect(urlManifiesto("v1")).toBe("http://b:8083/videos/v1/manifest.mpd");
    vi.stubGlobal("XMLHttpRequest", XhrFalso);
    void subirVideo({ datos: { titulo: "t", descripcion: "", tema: "", etiquetas: [], visibilidad: "publico" }, archivo: new File(["x"], "v.mp4"), usuarioId: 7 });
    expect(XhrFalso.ultima.url).toBe("http://b:8083/videos");
  });
});

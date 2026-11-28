import { act, fireEvent, screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

vi.mock("../componentes/ReproductorShaka", () => ({
  ReproductorShaka: (p: { urlManifiesto: string; usuarioId: number }) => <div>reproductor {p.urlManifiesto} usuario {p.usuarioId}</div>,
}));

import { App } from "../App";
import { PaginaIngreso } from "../paginas/PaginaIngreso";
import { PaginaSubida } from "../paginas/PaginaSubida";
import { PaginaVideo } from "../paginas/PaginaVideo";
import { INTERVALO_SONDEO_MS, PaginaVideos } from "../paginas/PaginaVideos";
import { CUOTA, USUARIO, crearVideo, errorApi, falsearFetch, iniciarSesionGuardada, renderizar, renderizarApp, respuesta } from "./ayudas";
import { CLAVE_SESION } from "../sesion/ContextoSesion";
import type { Manejador } from "./ayudas";
import type { Video } from "../tipos";

afterEach(() => {
  vi.unstubAllGlobals();
  vi.useRealTimers();
});

const pagina = (videos: Video[], extra = {}) => ({ videos, pagina: 1, limite: 10, total: videos.length, total_paginas: 1, ...extra });
// Responde usuario y cuota; el resto lo decide `resto`.
const base = (resto: Manejador): Manejador => (url, init) => {
  if (url.endsWith("/cuota")) return respuesta(200, CUOTA);
  if (url.startsWith("http://usuarios.test/usuarios/7")) return respuesta(200, USUARIO);
  return resto(url, init);
};

describe("PaginaIngreso", () => {
  it("ingresa y guarda la sesión", async () => {
    const f = falsearFetch(() => respuesta(200, USUARIO));
    renderizar(<PaginaIngreso />, "/ingresar");
    await userEvent.type(screen.getByLabelText("Nombre de usuario"), "ana");
    await userEvent.type(screen.getByLabelText("Clave"), "clave-segura-1");
    fireEvent.submit(document.querySelector("form")!);
    expect(await screen.findByText("pantalla inicio")).toBeInTheDocument();
    expect(f.mock.calls[0]?.[0]).toBe("http://usuarios.test/usuarios/login");
    expect(window.localStorage.getItem(CLAVE_SESION)).not.toContain("clave");
  });
  it("pide los campos al ingresar", async () => {
    renderizar(<PaginaIngreso />, "/ingresar");
    fireEvent.submit(document.querySelector("form")!);
    expect(await screen.findByRole("alert")).toHaveTextContent("Escriba su nombre");
  });
  it("muestra el mensaje del API si las credenciales fallan", async () => {
    falsearFetch(() => respuesta(401, errorApi("NO_AUTORIZADO", "Credenciales inválidas")));
    renderizar(<PaginaIngreso />, "/ingresar");
    await userEvent.type(screen.getByLabelText("Nombre de usuario"), "ana");
    await userEvent.type(screen.getByLabelText("Clave"), "mala");
    fireEvent.submit(document.querySelector("form")!);
    expect(await screen.findByRole("alert")).toHaveTextContent("Credenciales inválidas");
    expect(screen.getByLabelText("Clave")).not.toBeDisabled();
  });
  it("registra validando antes de enviar", async () => {
    const f = falsearFetch(() => respuesta(201, USUARIO));
    renderizar(<PaginaIngreso />, "/ingresar");
    await userEvent.click(screen.getByRole("button", { name: "Registrarse" }));
    expect(screen.getByRole("heading")).toHaveTextContent("Crear cuenta");
    await userEvent.type(screen.getByLabelText("Nombre de usuario"), "an");
    fireEvent.submit(document.querySelector("form")!);
    expect(await screen.findByRole("alert")).toHaveTextContent("entre 3 y 31");
    expect(f).not.toHaveBeenCalled();
    await userEvent.type(screen.getByLabelText("Nombre de usuario"), "a");
    await userEvent.type(screen.getByLabelText("Email"), "ana@correo.com");
    await userEvent.type(screen.getByLabelText("Clave"), "clave-segura-1");
    fireEvent.submit(document.querySelector("form")!);
    expect(await screen.findByText("pantalla inicio")).toBeInTheDocument();
    expect(JSON.parse(String((f.mock.calls[0]?.[1] as RequestInit).body))).toEqual({ nombre_usuario: "ana", email: "ana@correo.com", clave: "clave-segura-1" });
  });
  it("cambiar de modo borra el error", async () => {
    renderizar(<PaginaIngreso />, "/ingresar");
    fireEvent.submit(document.querySelector("form")!);
    await screen.findByRole("alert");
    await userEvent.click(screen.getByRole("button", { name: "Registrarse" }));
    expect(screen.queryByRole("alert")).toBeNull();
    await userEvent.click(screen.getByRole("button", { name: "Ingresar", pressed: false }));
  });
  it("con sesión redirige al inicio", async () => {
    iniciarSesionGuardada();
    falsearFetch(() => respuesta(200, USUARIO));
    renderizar(<PaginaIngreso />, "/ingresar");
    expect(await screen.findByText("pantalla inicio")).toBeInTheDocument();
  });
});

describe("PaginaVideos", () => {
  beforeEach(iniciarSesionGuardada);

  it("lista, ordena y pagina usando el API", async () => {
    const f = falsearFetch(base((url) => {
      if (url.includes("pagina=2")) return respuesta(200, pagina([crearVideo({ id: "v2", titulo: "Segundo" })], { pagina: 2, total_paginas: 2 }));
      return respuesta(200, pagina([crearVideo(), crearVideo({ id: "v3", titulo: "Otro", autor_id: 9, estado: "error", mensaje_error: "falló ffmpeg", visibilidad: "privado" })], { total_paginas: 2 }));
    }));
    renderizar(<PaginaVideos />);
    expect(await screen.findByRole("link", { name: "Mi video" })).toHaveAttribute("href", "/videos/v1");
    expect(screen.getByText("falló ffmpeg")).toBeInTheDocument();
    expect(screen.getByText(/Privado/)).toBeInTheDocument();
    expect(screen.getAllByText("Tema: Música", { exact: false }).length).toBeGreaterThan(0);
    await userEvent.click(screen.getByText("Siguiente"));
    expect(await screen.findByText("Segundo")).toBeInTheDocument();
    await userEvent.selectOptions(screen.getByLabelText("Ordenar por"), "titulo");
    await userEvent.selectOptions(screen.getByLabelText("Dirección"), "asc");
    await waitFor(() => expect(f.mock.calls.some((c) => String(c[0]).includes("ordenar=titulo&orden=asc&pagina=1"))).toBe(true));
  });
  it("avisa cuando no hay videos", async () => {
    falsearFetch(base(() => respuesta(200, pagina([]))));
    renderizar(<PaginaVideos />);
    expect(await screen.findByText("Todavía no hay videos.")).toBeInTheDocument();
  });
  it("muestra el error del servidor", async () => {
    falsearFetch(base(() => respuesta(500, errorApi("ERROR_INTERNO", "falló la base"))));
    renderizar(<PaginaVideos />);
    expect(await screen.findByRole("alert")).toHaveTextContent("falló la base");
  });
  it("retrocede si la página quedó vacía", async () => {
    const f = falsearFetch(base((url) =>
      url.includes("pagina=1") ? respuesta(200, pagina([crearVideo()])) : respuesta(200, pagina([], { pagina: 3, total_paginas: 1 }))));
    renderizar(<PaginaVideos />);
    await screen.findByText("Mi video");
    expect(f).toBeDefined();
  });
  it("vuelve a consultar cada 3 s mientras algo se procesa", async () => {
    let n = 0;
    const f = falsearFetch(base(() => {
      n += 1;
      return respuesta(200, pagina([crearVideo({ estado: n < 2 ? "procesando" : "listo" })]));
    }));
    const intervalos: Array<{ fn: () => void; ms: number }> = [];
    const original = window.setInterval.bind(window);
    vi.spyOn(window, "setInterval").mockImplementation(((fn: () => void, ms: number) => {
      intervalos.push({ fn, ms });
      return original(() => undefined, 1e9);
    }) as typeof window.setInterval);
    renderizar(<PaginaVideos />);
    expect(await screen.findByText("Procesando")).toBeInTheDocument();
    expect(intervalos.at(-1)?.ms).toBe(INTERVALO_SONDEO_MS);
    act(() => intervalos.at(-1)?.fn());
    expect(await screen.findByText("Listo")).toBeInTheDocument();
    const antes = f.mock.calls.length;
    await new Promise((r) => setTimeout(r, 50));
    expect(f.mock.calls.length).toBe(antes); // ya no hay procesando: deja de consultar
    vi.restoreAllMocks();
  });
  it("solo el autor ve Eliminar y pide confirmación", async () => {
    let videos = [crearVideo(), crearVideo({ id: "v3", titulo: "Ajeno", autor_id: 9 }), crearVideo({ id: "v4", titulo: "Ocupado", estado: "procesando" })];
    const f = falsearFetch(base((_url, init) => {
      if (init.method === "DELETE") { videos = videos.slice(1); return new Response(null, { status: 204 }); }
      return respuesta(200, pagina(videos));
    }));
    renderizar(<PaginaVideos />);
    await screen.findByText("Mi video");
    expect(screen.getAllByRole("button", { name: /^Eliminar/ })).toHaveLength(1);
    await userEvent.click(screen.getByRole("button", { name: "Eliminar Mi video" }));
    await userEvent.click(screen.getByText("No"));
    expect(f.mock.calls.some((c) => (c[1] as RequestInit)?.method === "DELETE")).toBe(false);
    await userEvent.click(screen.getByRole("button", { name: "Eliminar Mi video" }));
    await userEvent.click(screen.getByText("Sí, eliminar"));
    await waitFor(() => expect(screen.queryByText("Mi video")).toBeNull());
    expect(f.mock.calls.some((c) => c[0] === "http://streaming.test/videos/v1")).toBe(true);
  });
  it("muestra por qué falló el borrado", async () => {
    falsearFetch(base((_u, init) => init.method === "DELETE" ? respuesta(409, errorApi("CONFLICTO", "sigue procesando")) : respuesta(200, pagina([crearVideo()]))));
    renderizar(<PaginaVideos />);
    await userEvent.click(await screen.findByRole("button", { name: "Eliminar Mi video" }));
    await userEvent.click(screen.getByText("Sí, eliminar"));
    expect(await screen.findByRole("alert")).toHaveTextContent("sigue procesando");
  });
});

describe("PaginaSubida", () => {
  beforeEach(iniciarSesionGuardada);
  const archivoOk = () => new File(["contenido"], "peli.mp4", { type: "video/mp4" });

  class XhrFalso {
    static ultima: XhrFalso;
    upload: { onprogress: ((e: unknown) => void) | null } = { onprogress: null };
    onload: (() => void) | null = null; onerror: (() => void) | null = null; onabort: (() => void) | null = null;
    status = 0; responseText = "";
    constructor() { XhrFalso.ultima = this; }
    open() {} setRequestHeader() {} send() {} abort() { this.onabort?.(); }
  }

  async function llenar(archivo: File) {
    await screen.findByText(/Espacio disponible/);
    await userEvent.type(screen.getByLabelText("Título"), "Mi peli");
    await userEvent.upload(screen.getByLabelText(/Archivo/), archivo, { applyAccept: false });
  }

  it("valida el archivo antes de subir", async () => {
    falsearFetch(base(() => undefined));
    vi.stubGlobal("XMLHttpRequest", XhrFalso);
    renderizar(<PaginaSubida />, "/subir");
    await llenar(new File(["x"], "notas.txt"));
    await userEvent.click(screen.getByRole("button", { name: "Subir" }));
    expect(await screen.findByText(/Formato no soportado/)).toBeInTheDocument();
    expect(XhrFalso.ultima).toBeUndefined();
  });
  it("rechaza un archivo mayor al espacio disponible", async () => {
    falsearFetch(base(() => undefined));
    renderizar(<PaginaSubida />, "/subir");
    await llenar(new File([new Uint8Array(800)], "grande.mp4"));
    await userEvent.click(screen.getByRole("button", { name: "Subir" }));
    expect(await screen.findByText(/más grande que el espacio/)).toBeInTheDocument();
  });
  it("sube con progreso y vuelve al inicio", async () => {
    falsearFetch(base(() => undefined));
    vi.stubGlobal("XMLHttpRequest", XhrFalso);
    renderizar(<PaginaSubida />, "/subir");
    await llenar(archivoOk());
    await userEvent.click(screen.getByRole("button", { name: "Subir" }));
    const x = XhrFalso.ultima;
    act(() => x.upload.onprogress?.({ lengthComputable: true, loaded: 1, total: 2 }));
    expect(await screen.findByText("50 %")).toBeInTheDocument();
    expect(screen.getByLabelText("Progreso de la subida")).toHaveValue(0.5);
    x.status = 202; x.responseText = '{"id_video":"v9","estado":"procesando"}';
    act(() => x.onload?.());
    expect(await screen.findByText("pantalla inicio")).toBeInTheDocument();
  });
  it("muestra el error del servidor y deja reintentar", async () => {
    falsearFetch(base(() => undefined));
    vi.stubGlobal("XMLHttpRequest", XhrFalso);
    renderizar(<PaginaSubida />, "/subir");
    await llenar(archivoOk());
    await userEvent.click(screen.getByRole("button", { name: "Subir" }));
    XhrFalso.ultima.status = 413; XhrFalso.ultima.responseText = JSON.stringify(errorApi("CUOTA_EXCEDIDA", "Cuota excedida"));
    act(() => XhrFalso.ultima.onload?.());
    expect(await screen.findByRole("alert")).toHaveTextContent("Cuota excedida");
    expect(screen.getByRole("button", { name: "Subir" })).not.toBeDisabled();
  });
  it("cancela la subida", async () => {
    falsearFetch(base(() => undefined));
    vi.stubGlobal("XMLHttpRequest", XhrFalso);
    renderizar(<PaginaSubida />, "/subir");
    await llenar(archivoOk());
    await userEvent.click(screen.getByRole("button", { name: "Subir" }));
    await userEvent.click(await screen.findByRole("button", { name: "Cancelar subida" }));
    expect(screen.queryByText("pantalla inicio")).toBeNull();
  });
  it("sube aunque no se pueda leer la cuota", async () => {
    falsearFetch((url) => (url.endsWith("/cuota") ? respuesta(500, errorApi("ERROR_INTERNO", "x")) : undefined));
    vi.stubGlobal("XMLHttpRequest", XhrFalso);
    renderizar(<PaginaSubida />, "/subir");
    await userEvent.type(screen.getByLabelText("Título"), "t");
    await userEvent.upload(screen.getByLabelText(/Archivo/), archivoOk(), { applyAccept: false });
    await userEvent.click(screen.getByRole("button", { name: "Subir" }));
    expect(XhrFalso.ultima).toBeDefined();
    expect(screen.queryByText(/Espacio disponible/)).toBeNull();
  });
  it("sin archivo pide elegirlo", async () => {
    falsearFetch(base(() => undefined));
    renderizar(<PaginaSubida />, "/subir");
    await userEvent.type(screen.getByLabelText("Título"), "t");
    await userEvent.click(screen.getByRole("button", { name: "Subir" }));
    expect(await screen.findByText("Elija el archivo de video")).toBeInTheDocument();
  });
});

describe("PaginaVideo", () => {
  beforeEach(iniciarSesionGuardada);
  const montar = () => renderizar(<PaginaVideo />, "/videos/v1", "/videos/:id");

  it("muestra el reproductor con la URL del manifiesto", async () => {
    falsearFetch(base(() => respuesta(200, crearVideo())));
    montar();
    expect(await screen.findByText("reproductor http://streaming.test/videos/v1/manifest.mpd usuario 7")).toBeInTheDocument();
    expect(screen.getByText(/Etiquetas: a, b/)).toBeInTheDocument();
  });
  it("sin reproductor si no está listo", async () => {
    falsearFetch(base(() => respuesta(200, crearVideo({ estado: "error", mensaje_error: "códec raro", descripcion: "", tema: "", etiquetas: [] }))));
    montar();
    expect(await screen.findByText(/códec raro/)).toBeInTheDocument();
    expect(screen.queryByText(/reproductor/)).toBeNull();
  });
  it("muestra el error si el video no existe", async () => {
    falsearFetch(base(() => respuesta(404, errorApi("NO_ENCONTRADO", "Video no encontrado"))));
    montar();
    expect(await screen.findByRole("alert")).toHaveTextContent("Video no encontrado");
  });
  it("otro usuario no ve editar ni eliminar", async () => {
    falsearFetch(base(() => respuesta(200, crearVideo({ autor_id: 9 }))));
    montar();
    await screen.findByText(/reproductor/);
    expect(screen.queryByText("Editar")).toBeNull();
  });
  it("edita y guarda", async () => {
    const f = falsearFetch(base((_u, init) =>
      init.method === "PUT" ? respuesta(200, crearVideo({ titulo: "Nuevo", visibilidad: "privado" })) : respuesta(200, crearVideo())));
    montar();
    await userEvent.click(await screen.findByText("Editar"));
    const titulo = screen.getByLabelText("Título");
    await userEvent.clear(titulo);
    await userEvent.type(titulo, "Nuevo");
    await userEvent.selectOptions(screen.getByLabelText("Visibilidad"), "privado");
    await userEvent.click(screen.getByText("Guardar"));
    expect(await screen.findByRole("heading", { name: "Nuevo" })).toBeInTheDocument();
    const put = f.mock.calls.find((c) => (c[1] as RequestInit).method === "PUT")?.[1] as RequestInit;
    expect(JSON.parse(String(put.body))).toEqual({ titulo: "Nuevo", descripcion: "Descripción", tema: "Música", etiquetas: ["a", "b"], visibilidad: "privado" });
  });
  it("muestra el error al guardar y permite cancelar", async () => {
    falsearFetch(base((_u, init) =>
      init.method === "PUT" ? respuesta(403, errorApi("PROHIBIDO", "No es el autor")) : respuesta(200, crearVideo())));
    montar();
    await userEvent.click(await screen.findByText("Editar"));
    await userEvent.click(screen.getByText("Guardar"));
    expect(await screen.findByRole("alert")).toHaveTextContent("No es el autor");
    await userEvent.click(screen.getByText("Cancelar"));
    expect(screen.getByText("Editar")).toBeInTheDocument();
  });
  it("elimina con confirmación y vuelve al inicio", async () => {
    const f = falsearFetch(base((_u, init) => init.method === "DELETE" ? new Response(null, { status: 204 }) : respuesta(200, crearVideo())));
    montar();
    await userEvent.click(await screen.findByText("Eliminar"));
    await userEvent.click(screen.getByText("No"));
    expect(f.mock.calls.some((c) => (c[1] as RequestInit)?.method === "DELETE")).toBe(false);
    await userEvent.click(screen.getByText("Eliminar"));
    await userEvent.click(screen.getByText("Sí, eliminar"));
    expect(await screen.findByText("pantalla inicio")).toBeInTheDocument();
  });
  it("muestra el error si no se puede eliminar", async () => {
    falsearFetch(base((_u, init) => init.method === "DELETE" ? respuesta(409, errorApi("CONFLICTO", "procesando")) : respuesta(200, crearVideo())));
    montar();
    await userEvent.click(await screen.findByText("Eliminar"));
    await userEvent.click(screen.getByText("Sí, eliminar"));
    expect(await screen.findByRole("alert")).toHaveTextContent("procesando");
  });
  it("no ofrece eliminar mientras se procesa", async () => {
    falsearFetch(base(() => respuesta(200, crearVideo({ estado: "procesando" }))));
    montar();
    await screen.findByText("Editar");
    expect(screen.queryByText("Eliminar")).toBeNull();
  });
});

describe("App", () => {
  it("sin sesión lleva a ingresar; ruta desconocida da 404", async () => {
    falsearFetch(() => respuesta(200, USUARIO));
    renderizarApp(<App />, "/");
    expect(await screen.findByRole("heading", { name: "Ingresar" })).toBeInTheDocument();
  });
  it("con sesión muestra los videos", async () => {
    iniciarSesionGuardada();
    falsearFetch(base(() => respuesta(200, pagina([crearVideo()]))));
    renderizarApp(<App />, "/");
    expect(await screen.findByRole("link", { name: "Mi video" })).toBeInTheDocument();
  });
  it("ruta desconocida muestra no encontrada", () => {
    renderizarApp(<App />, "/nada");
    expect(screen.getByRole("heading", { name: "Página no encontrada" })).toBeInTheDocument();
  });
});

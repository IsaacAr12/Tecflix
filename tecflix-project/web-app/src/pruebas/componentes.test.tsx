import { screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";

const sim = vi.hoisted(() => {
  const filtros: Array<(t: unknown, p: { headers: Record<string, string>; uris?: string[] }) => void> = [];
  const filtrosRespuesta: Array<(t: unknown, r: { uri: string }) => void> = [];
  const oyentes: Record<string, (e: Event) => void> = {};
  const estado = { soportado: true, falloCarga: null as unknown, red: true };
  const reproductor = {
    addEventListener: (n: string, f: (e: Event) => void) => { oyentes[n] = f; },
    getNetworkingEngine: () => (estado.red ? {
      registerRequestFilter: (f: (typeof filtros)[number]) => filtros.push(f),
      registerResponseFilter: (f: (typeof filtrosRespuesta)[number]) => filtrosRespuesta.push(f),
    } : null),
    configure: vi.fn(),
    attach: vi.fn(async () => undefined),
    load: vi.fn(async () => { if (estado.falloCarga) throw estado.falloCarga; }),
    destroy: vi.fn(async () => undefined),
  };
  return { filtros, filtrosRespuesta, oyentes, estado, reproductor };
});

vi.mock("shaka-player/dist/shaka-player.compiled", () => ({
  default: {
    polyfill: { installAll: vi.fn() },
    Player: Object.assign(function () { return sim.reproductor; }, { isBrowserSupported: () => sim.estado.soportado }),
  },
}));

import { BarraCuota } from "../componentes/BarraCuota";
import { Encabezado } from "../componentes/Encabezado";
import { EstadoVideo } from "../componentes/EstadoVideo";
import { FormularioVideo } from "../componentes/FormularioVideo";
import { Paginacion } from "../componentes/Paginacion";
import { ReproductorShaka, mensajeDeErrorShaka } from "../componentes/ReproductorShaka";
import { RutaProtegida } from "../componentes/RutaProtegida";
import { render } from "@testing-library/react";
import { MemoryRouter, Route, Routes } from "react-router-dom";
import { ProveedorSesion, useSesion } from "../sesion/ContextoSesion";
import { CLAVE_SESION } from "../sesion/ContextoSesion";
import { CUOTA, USUARIO, errorApi, falsearFetch, iniciarSesionGuardada, renderizar, respuesta } from "./ayudas";
import { render as r2 } from "@testing-library/react";

afterEach(() => vi.unstubAllGlobals());

describe("sesión", () => {
  function Sonda() {
    const s = useSesion();
    return (
      <div>
        <p>{s.verificando ? "verificando" : s.sesion ? `sesion:${s.sesion.nombre_usuario}` : "sin sesion"}</p>
        <button onClick={() => s.ingresar(USUARIO)}>entrar</button>
        <button onClick={s.salir}>salir</button>
        <button onClick={s.cuotaCambio}>cuota</button>
        <span>v{s.versionCuota}</span>
      </div>
    );
  }
  const montar = () => r2(<ProveedorSesion><Sonda /></ProveedorSesion>);

  it("sin sesión guardada no consulta al API", () => {
    const f = falsearFetch(() => respuesta(200, USUARIO));
    montar();
    expect(screen.getByText("sin sesion")).toBeInTheDocument();
    expect(f).not.toHaveBeenCalled();
  });
  it("ingresar guarda solo id, nombre y email; salir lo borra", async () => {
    montar();
    await userEvent.click(screen.getByText("entrar"));
    expect(JSON.parse(window.localStorage.getItem(CLAVE_SESION) ?? "")).toEqual({ id: 7, nombre_usuario: "ana", email: "ana@correo.com" });
    await userEvent.click(screen.getByText("cuota"));
    expect(screen.getByText("v1")).toBeInTheDocument();
    await userEvent.click(screen.getByText("salir"));
    expect(window.localStorage.getItem(CLAVE_SESION)).toBeNull();
    expect(screen.getByText("sin sesion")).toBeInTheDocument();
  });
  it("conserva una sesión guardada que el API confirma", async () => {
    iniciarSesionGuardada();
    falsearFetch(() => respuesta(200, USUARIO));
    montar();
    expect(screen.getByText("verificando")).toBeInTheDocument();
    expect(await screen.findByText("sesion:ana")).toBeInTheDocument();
  });
  it("descarta una sesión que el API no reconoce", async () => {
    iniciarSesionGuardada();
    falsearFetch(() => respuesta(404, errorApi("NO_ENCONTRADO", "no")));
    montar();
    expect(await screen.findByText("sin sesion")).toBeInTheDocument();
    expect(window.localStorage.getItem(CLAVE_SESION)).toBeNull();
  });
  it("conserva la sesión si no hay conexión", async () => {
    iniciarSesionGuardada();
    vi.stubGlobal("fetch", vi.fn().mockRejectedValue(new TypeError("x")));
    montar();
    expect(await screen.findByText("sesion:ana")).toBeInTheDocument();
  });
  it("ignora datos guardados dañados o incompletos", () => {
    window.localStorage.setItem(CLAVE_SESION, "{no json");
    montar();
    expect(screen.getByText("sin sesion")).toBeInTheDocument();
  });
  it("ignora un objeto guardado con forma incorrecta", () => {
    window.localStorage.setItem(CLAVE_SESION, JSON.stringify({ id: "7" }));
    montar();
    expect(screen.getByText("sin sesion")).toBeInTheDocument();
  });
  it("sigue funcionando sin localStorage", async () => {
    const original = Storage.prototype.setItem;
    Storage.prototype.setItem = () => { throw new Error("lleno"); };
    try {
      montar();
      await userEvent.click(screen.getByText("entrar"));
      expect(screen.getByText("sesion:ana")).toBeInTheDocument();
    } finally {
      Storage.prototype.setItem = original;
    }
  });
  it("useSesion fuera del proveedor falla", () => {
    const silencio = vi.spyOn(console, "error").mockImplementation(() => undefined);
    expect(() => render(<Sonda />)).toThrow(/ProveedorSesion/);
    silencio.mockRestore();
  });
});

describe("RutaProtegida", () => {
  function montar() {
    return render(
      <MemoryRouter initialEntries={["/privada"]}>
        <ProveedorSesion>
          <Routes>
            <Route element={<RutaProtegida />}><Route path="/privada" element={<p>secreto</p>} /></Route>
            <Route path="/ingresar" element={<p>ingreso</p>} />
          </Routes>
        </ProveedorSesion>
      </MemoryRouter>,
    );
  }
  it("redirige sin sesión", () => {
    montar();
    expect(screen.getByText("ingreso")).toBeInTheDocument();
  });
  it("muestra el contenido con sesión, tras verificar", async () => {
    iniciarSesionGuardada();
    falsearFetch(() => respuesta(200, USUARIO));
    montar();
    expect(screen.getByRole("status")).toHaveTextContent("Comprobando");
    expect(await screen.findByText("secreto")).toBeInTheDocument();
  });
});

describe("BarraCuota", () => {
  beforeEach(iniciarSesionGuardada);
  it("muestra lo usado", async () => {
    falsearFetch((url) => (url.endsWith("/cuota") ? respuesta(200, CUOTA) : respuesta(200, USUARIO)));
    renderizar(<BarraCuota />);
    expect(await screen.findByText("250 B de 1000 B")).toBeInTheDocument();
    expect(screen.getByLabelText("Cuota usada")).toHaveValue(25);
  });
  it("avisa si no se puede leer", async () => {
    falsearFetch((url) => (url.endsWith("/cuota") ? respuesta(500, errorApi("ERROR_INTERNO", "x")) : respuesta(200, USUARIO)));
    renderizar(<BarraCuota />);
    expect(await screen.findByText("Cuota no disponible")).toBeInTheDocument();
  });
});

describe("Encabezado", () => {
  it("sin sesión solo muestra la marca", () => {
    renderizar(<Encabezado />);
    expect(screen.queryByRole("navigation")).toBeNull();
  });
  it("con sesión permite salir", async () => {
    iniciarSesionGuardada();
    falsearFetch((url) => (url.endsWith("/cuota") ? respuesta(200, CUOTA) : respuesta(200, USUARIO)));
    renderizar(<Encabezado />);
    expect(await screen.findByText("ana")).toBeInTheDocument();
    await userEvent.click(screen.getByRole("button", { name: "Salir" }));
    expect(await screen.findByText("pantalla ingreso")).toBeInTheDocument();
    expect(window.localStorage.getItem(CLAVE_SESION)).toBeNull();
  });
});

describe("EstadoVideo y Paginacion", () => {
  it("muestra el estado con texto", () => {
    renderizar(<EstadoVideo estado="procesando" />);
    expect(screen.getByText("Procesando")).toBeInTheDocument();
  });
  it("pagina y deshabilita los extremos", async () => {
    const cambiar = vi.fn();
    const { rerender } = render(<Paginacion pagina={1} totalPaginas={3} alCambiar={cambiar} />);
    expect(screen.getByText("Anterior")).toBeDisabled();
    await userEvent.click(screen.getByText("Siguiente"));
    expect(cambiar).toHaveBeenCalledWith(2);
    rerender(<Paginacion pagina={3} totalPaginas={3} alCambiar={cambiar} />);
    expect(screen.getByText("Siguiente")).toBeDisabled();
    await userEvent.click(screen.getByText("Anterior"));
    expect(cambiar).toHaveBeenCalledWith(2);
    rerender(<Paginacion pagina={1} totalPaginas={1} alCambiar={cambiar} />);
    expect(screen.queryByRole("navigation")).toBeNull();
  });
});

describe("FormularioVideo", () => {
  it("valida y envía los datos limpios", async () => {
    const enviar = vi.fn();
    const cancelar = vi.fn();
    render(<FormularioVideo textoBoton="Guardar" alEnviar={enviar} alCancelar={cancelar} error="fallo del servidor" />);
    expect(screen.getByRole("alert")).toHaveTextContent("fallo del servidor");
    await userEvent.click(screen.getByText("Guardar"));
    expect(screen.getByRole("alert")).toHaveTextContent("título es obligatorio");
    expect(enviar).not.toHaveBeenCalled();
    await userEvent.type(screen.getByLabelText("Título"), "  Hola ");
    await userEvent.type(screen.getByLabelText("Descripción"), "desc");
    await userEvent.type(screen.getByLabelText("Tema"), " Rock ");
    await userEvent.type(screen.getByLabelText(/Etiquetas/), "a, b,, a");
    await userEvent.selectOptions(screen.getByLabelText("Visibilidad"), "privado");
    await userEvent.click(screen.getByText("Guardar"));
    expect(enviar).toHaveBeenCalledWith({ titulo: "Hola", descripcion: "desc", tema: "Rock", etiquetas: ["a", "b"], visibilidad: "privado" });
    await userEvent.click(screen.getByText("Cancelar"));
    expect(cancelar).toHaveBeenCalled();
  });
  it("deshabilita todo mientras envía", () => {
    render(<FormularioVideo textoBoton="Subir" enviando alEnviar={vi.fn()} />);
    expect(screen.getByText("Subir")).toBeDisabled();
    expect(screen.getByLabelText("Título")).toBeDisabled();
  });
});

describe("ReproductorShaka", () => {
  beforeEach(() => {
    sim.filtros.length = 0;
    sim.filtrosRespuesta.length = 0;
    sim.estado.soportado = true;
    sim.estado.falloCarga = null;
    sim.estado.red = true;
    sim.reproductor.load.mockClear();
    sim.reproductor.destroy.mockClear();
  });
  it("carga el manifiesto y agrega X-Usuario-Id a cada petición", async () => {
    const { unmount } = render(<ReproductorShaka urlManifiesto="http://s/m.mpd" usuarioId={7} />);
    await waitFor(() => expect(sim.reproductor.load).toHaveBeenCalledWith("http://s/m.mpd"));
    const peticion = { headers: {} as Record<string, string> };
    sim.filtros[0]?.(0, peticion);
    expect(peticion.headers).toEqual({ "X-Usuario-Id": "7" });
    unmount();
    expect(sim.reproductor.destroy).toHaveBeenCalled();
  });
  it("pide cada segmento a los dos HAProxy y recuerda el que respondió (SPEC 15.3)", async () => {
    window.TECFLIX_CONFIG = { ...window.TECFLIX_CONFIG, URL_API_STREAMING: "http://a:8083,http://b:8083" };
    render(<ReproductorShaka urlManifiesto="http://a:8083/videos/v1/manifest.mpd" usuarioId={7} />);
    await waitFor(() => expect(sim.reproductor.load).toHaveBeenCalled());
    expect(sim.reproductor.configure).toHaveBeenCalledWith(
      expect.objectContaining({ streaming: { retryParameters: expect.objectContaining({ maxAttempts: 4 }) } }));
    const segmento = { headers: {} as Record<string, string>, uris: ["http://a:8083/videos/v1/seg1.m4s"] };
    sim.filtros[0]?.(1, segmento);
    expect(segmento.uris).toEqual(["http://a:8083/videos/v1/seg1.m4s", "http://b:8083/videos/v1/seg1.m4s"]);
    sim.filtrosRespuesta[0]?.(1, { uri: "http://b:8083/videos/v1/seg1.m4s" });
    const siguiente = { headers: {} as Record<string, string>, uris: ["http://a:8083/videos/v1/seg2.m4s"] };
    sim.filtros[0]?.(1, siguiente);
    expect(siguiente.uris?.[0]).toBe("http://b:8083/videos/v1/seg2.m4s");
  });
  it("traduce los errores HTTP de Shaka", () => {
    const http = (estado: number) => ({ code: 1001, data: ["u", estado] });
    expect(mensajeDeErrorShaka(http(404))).toContain("no existe");
    expect(mensajeDeErrorShaka(http(409))).toContain("procesando");
    expect(mensajeDeErrorShaka(http(403))).toContain("permiso");
    expect(mensajeDeErrorShaka(http(500))).toContain("No se pudo reproducir");
    expect(mensajeDeErrorShaka({ code: 3016 })).toContain("No se pudo reproducir");
    expect(mensajeDeErrorShaka(null)).toContain("No se pudo reproducir");
  });
  it("muestra el error si falla la carga", async () => {
    sim.estado.falloCarga = { code: 1001, data: ["u", 409] };
    render(<ReproductorShaka urlManifiesto="http://s/m.mpd" usuarioId={7} />);
    expect(await screen.findByRole("alert")).toHaveTextContent("procesando");
  });
  it("muestra el error de eventos del reproductor", async () => {
    render(<ReproductorShaka urlManifiesto="http://s/m.mpd" usuarioId={7} />);
    await waitFor(() => expect(sim.reproductor.load).toHaveBeenCalled());
    const evento = Object.assign(new Event("error"), { detail: { code: 1001, data: ["u", 404] } });
    sim.oyentes["error"]?.(evento);
    expect(await screen.findByRole("alert")).toHaveTextContent("no existe");
  });
  it("avisa si el navegador no es compatible", () => {
    sim.estado.soportado = false;
    render(<ReproductorShaka urlManifiesto="http://s/m.mpd" usuarioId={7} />);
    expect(screen.getByRole("alert")).toHaveTextContent("no puede reproducir");
  });
  it("tolera que no exista el motor de red", async () => {
    sim.estado.red = false;
    render(<ReproductorShaka urlManifiesto="http://s/m.mpd" usuarioId={7} />);
    await waitFor(() => expect(sim.reproductor.load).toHaveBeenCalled());
  });
});

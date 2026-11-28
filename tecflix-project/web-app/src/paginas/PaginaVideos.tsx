import { useCallback, useEffect, useState } from "react";
import { Link } from "react-router-dom";
import { listarVideos } from "../api/metadata";
import { eliminarVideo } from "../api/streaming";
import { EstadoVideo } from "../componentes/EstadoVideo";
import { Paginacion } from "../componentes/Paginacion";
import { useSesion } from "../sesion/ContextoSesion";
import type { CampoOrden, Direccion, PaginaVideos as Pagina } from "../tipos";
import { formatearDuracion, formatearFecha } from "../utilidades/formato";

const LIMITE = 10;
export const INTERVALO_SONDEO_MS = 3000;

export function PaginaVideos() {
  const { sesion, cuotaCambio } = useSesion();
  const usuarioId = sesion?.id ?? 0;
  const [ordenar, setOrdenar] = useState<CampoOrden>("fecha");
  const [orden, setOrden] = useState<Direccion>("desc");
  const [pagina, setPagina] = useState(1);
  const [datos, setDatos] = useState<Pagina | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [cargando, setCargando] = useState(true);
  const [porBorrar, setPorBorrar] = useState<string | null>(null);
  const [recarga, setRecarga] = useState(0);

  const hayProcesando = datos?.videos.some((v) => v.estado === "procesando") ?? false;

  useEffect(() => {
    const control = new AbortController();
    setCargando(true);
    listarVideos({ ordenar, orden, pagina, limite: LIMITE }, usuarioId, control.signal)
      .then((d) => {
        setDatos(d);
        setError(null);
        // Si la página quedó vacía (por ejemplo tras borrar el último de ella) se retrocede.
        if (d.videos.length === 0 && d.pagina > 1) setPagina(Math.max(1, d.total_paginas));
      })
      .catch((e: unknown) => {
        if (control.signal.aborted) return;
        setError(e instanceof Error ? e.message : "No se pudieron cargar los videos");
      })
      .finally(() => {
        if (!control.signal.aborted) setCargando(false);
      });
    return () => control.abort();
  }, [ordenar, orden, pagina, usuarioId, recarga]);

  // Mientras haya videos procesándose se vuelve a consultar cada 3 s para ver cuándo quedan listos.
  useEffect(() => {
    if (!hayProcesando) return;
    const temporizador = window.setInterval(() => setRecarga((r) => r + 1), INTERVALO_SONDEO_MS);
    return () => window.clearInterval(temporizador);
  }, [hayProcesando]);

  const borrar = useCallback(
    async (id: string) => {
      setPorBorrar(null);
      try {
        await eliminarVideo(id, usuarioId);
        cuotaCambio();
        setRecarga((r) => r + 1);
      } catch (e) {
        setError(e instanceof Error ? e.message : "No se pudo eliminar el video");
      }
    },
    [usuarioId, cuotaCambio],
  );

  return (
    <main className="pagina">
      <h1>Videos</h1>
      <div className="controles">
        <label>
          Ordenar por
          <select value={ordenar} onChange={(e) => { setOrdenar(e.target.value as CampoOrden); setPagina(1); }}>
            <option value="fecha">Fecha</option>
            <option value="titulo">Título</option>
            <option value="autor">Autor</option>
          </select>
        </label>
        <label>
          Dirección
          <select value={orden} onChange={(e) => { setOrden(e.target.value as Direccion); setPagina(1); }}>
            <option value="asc">Ascendente</option>
            <option value="desc">Descendente</option>
          </select>
        </label>
      </div>
      {error !== null && <p role="alert" className="error">{error}</p>}
      {cargando && datos === null && <p role="status" className="aviso">Cargando…</p>}
      {datos !== null && datos.videos.length === 0 && <p className="aviso">Todavía no hay videos.</p>}
      {datos !== null && datos.videos.length > 0 && (
        <ul className="lista-videos">
          {datos.videos.map((v) => (
            <li key={v.id} className="tarjeta">
              <div>
                <h2>
                  {v.estado === "listo" ? <Link to={`/videos/${v.id}`}>{v.titulo}</Link> : v.titulo}
                </h2>
                <p className="meta">
                  {v.autor_nombre} · {formatearFecha(v.fecha_carga)} · {formatearDuracion(v.duracion_seg)}
                  {v.visibilidad === "privado" && " · Privado"}
                </p>
                {v.tema !== "" && <p className="meta">Tema: {v.tema}</p>}
                {v.estado === "error" && v.mensaje_error && <p className="error">{v.mensaje_error}</p>}
              </div>
              <div className="lado">
                <EstadoVideo estado={v.estado} />
                {v.autor_id === sesion?.id && v.estado !== "procesando" && (
                  porBorrar === v.id ? (
                    <span className="confirmar">
                      ¿Eliminar?
                      <button type="button" onClick={() => void borrar(v.id)}>Sí, eliminar</button>
                      <button type="button" onClick={() => setPorBorrar(null)}>No</button>
                    </span>
                  ) : (
                    <button type="button" onClick={() => setPorBorrar(v.id)} aria-label={`Eliminar ${v.titulo}`}>Eliminar</button>
                  )
                )}
              </div>
            </li>
          ))}
        </ul>
      )}
      {datos !== null && <Paginacion pagina={datos.pagina} totalPaginas={datos.total_paginas} alCambiar={setPagina} />}
    </main>
  );
}

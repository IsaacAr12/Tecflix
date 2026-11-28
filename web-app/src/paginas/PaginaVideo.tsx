import { useEffect, useState } from "react";
import { Link, useNavigate, useParams } from "react-router-dom";
import { actualizarVideo, obtenerVideo } from "../api/metadata";
import { eliminarVideo, urlManifiesto } from "../api/streaming";
import { EstadoVideo } from "../componentes/EstadoVideo";
import { FormularioVideo } from "../componentes/FormularioVideo";
import { ReproductorShaka } from "../componentes/ReproductorShaka";
import { useSesion } from "../sesion/ContextoSesion";
import type { DatosVideo, Video } from "../tipos";
import { formatearBytes, formatearDuracion, formatearFecha } from "../utilidades/formato";

export function PaginaVideo() {
  const { id = "" } = useParams();
  const { sesion, cuotaCambio } = useSesion();
  const navegar = useNavigate();
  const usuarioId = sesion?.id ?? 0;
  const [video, setVideo] = useState<Video | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [editando, setEditando] = useState(false);
  const [guardando, setGuardando] = useState(false);
  const [confirmando, setConfirmando] = useState(false);

  useEffect(() => {
    const control = new AbortController();
    obtenerVideo(id, usuarioId, control.signal)
      .then((v) => {
        setVideo(v);
        setError(null);
      })
      .catch((e: unknown) => {
        if (!control.signal.aborted) setError(e instanceof Error ? e.message : "No se pudo cargar el video");
      });
    return () => control.abort();
  }, [id, usuarioId]);

  async function guardar(datos: DatosVideo) {
    setGuardando(true);
    try {
      setVideo(await actualizarVideo(id, datos, usuarioId));
      setError(null);
      setEditando(false);
    } catch (e) {
      setError(e instanceof Error ? e.message : "No se pudo guardar");
    } finally {
      setGuardando(false);
    }
  }

  async function borrar() {
    try {
      await eliminarVideo(id, usuarioId);
      cuotaCambio();
      navegar("/");
    } catch (e) {
      setConfirmando(false);
      setError(e instanceof Error ? e.message : "No se pudo eliminar el video");
    }
  }

  if (video === null) {
    return (
      <main className="pagina">
        <p><Link to="/">← Volver</Link></p>
        {error !== null ? <p role="alert" className="error">{error}</p> : <p role="status" className="aviso">Cargando…</p>}
      </main>
    );
  }

  const esAutor = video.autor_id === sesion?.id;
  return (
    <main className="pagina">
      <p><Link to="/">← Volver</Link></p>
      <h1>{video.titulo}</h1>
      {video.estado === "listo" ? (
        <ReproductorShaka urlManifiesto={urlManifiesto(video.id)} usuarioId={usuarioId} />
      ) : (
        <p className="aviso"><EstadoVideo estado={video.estado} /> {video.mensaje_error}</p>
      )}
      {error !== null && <p role="alert" className="error">{error}</p>}
      {editando ? (
        <FormularioVideo
          inicial={{ titulo: video.titulo, descripcion: video.descripcion, tema: video.tema, etiquetas: video.etiquetas, visibilidad: video.visibilidad }}
          textoBoton="Guardar"
          enviando={guardando}
          alEnviar={(d) => void guardar(d)}
          alCancelar={() => setEditando(false)}
        />
      ) : (
        <section>
          <p className="meta">
            {video.autor_nombre} · {formatearFecha(video.fecha_carga)} · {formatearDuracion(video.duracion_seg)} ·{" "}
            {formatearBytes(video.tamano_bytes)} · {video.visibilidad === "privado" ? "Privado" : "Público"}
          </p>
          {video.tema !== "" && <p>Tema: {video.tema}</p>}
          {video.descripcion !== "" && <p className="descripcion">{video.descripcion}</p>}
          {video.etiquetas.length > 0 && <p className="meta">Etiquetas: {video.etiquetas.join(", ")}</p>}
          {esAutor && (
            <div className="acciones">
              <button type="button" onClick={() => setEditando(true)}>Editar</button>
              {confirmando ? (
                <span className="confirmar">
                  ¿Eliminar este video?
                  <button type="button" onClick={() => void borrar()}>Sí, eliminar</button>
                  <button type="button" onClick={() => setConfirmando(false)}>No</button>
                </span>
              ) : (
                video.estado !== "procesando" && <button type="button" onClick={() => setConfirmando(true)}>Eliminar</button>
              )}
            </div>
          )}
        </section>
      )}
    </main>
  );
}

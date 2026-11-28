import { useEffect, useRef, useState } from "react";
import { useNavigate } from "react-router-dom";
import { esCancelacion } from "../api/http";
import { subirVideo } from "../api/streaming";
import { obtenerCuota } from "../api/usuarios";
import { FormularioVideo } from "../componentes/FormularioVideo";
import { useSesion } from "../sesion/ContextoSesion";
import type { DatosVideo } from "../tipos";
import { formatearBytes } from "../utilidades/formato";
import { EXTENSIONES_VIDEO, validarArchivo } from "../utilidades/validaciones";

export function PaginaSubida() {
  const { sesion, cuotaCambio } = useSesion();
  const navegar = useNavigate();
  const [archivo, setArchivo] = useState<File | null>(null);
  const [errorArchivo, setErrorArchivo] = useState<string | null>(null);
  const [errorServidor, setErrorServidor] = useState<string | null>(null);
  const [progreso, setProgreso] = useState<number | null>(null);
  const [disponible, setDisponible] = useState<number | undefined>(undefined);
  const control = useRef<AbortController | null>(null);
  const usuarioId = sesion?.id ?? 0;

  useEffect(() => {
    let activo = true;
    obtenerCuota(usuarioId)
      .then((c) => {
        if (activo) setDisponible(c.disponible_bytes);
      })
      .catch(() => undefined); // sin la cuota solo se omite la comprobación previa; el servidor decide
    return () => {
      activo = false;
      control.current?.abort();
    };
  }, [usuarioId]);

  const enviando = progreso !== null;

  async function enviar(datos: DatosVideo) {
    const problema = validarArchivo(archivo, disponible);
    setErrorArchivo(problema);
    if (problema !== null || archivo === null) return;
    setErrorServidor(null);
    setProgreso(0);
    control.current = new AbortController();
    try {
      await subirVideo({ datos, archivo, usuarioId, alProgresar: setProgreso, signal: control.current.signal });
      cuotaCambio();
      navegar("/");
    } catch (e) {
      if (esCancelacion(e)) return;
      setErrorServidor(e instanceof Error ? e.message : "No se pudo subir el video");
      setProgreso(null);
    }
  }

  return (
    <main className="pagina estrecha">
      <h1>Subir video</h1>
      <FormularioVideo textoBoton="Subir" enviando={enviando} alEnviar={(d) => void enviar(d)} error={errorServidor}>
        <label>
          Archivo ({EXTENSIONES_VIDEO.join(", ")})
          <input
            type="file"
            accept={EXTENSIONES_VIDEO.map((x) => `.${x}`).join(",")}
            disabled={enviando}
            onChange={(e) => {
              setArchivo(e.target.files?.[0] ?? null);
              setErrorArchivo(null);
            }}
          />
        </label>
        {disponible !== undefined && <p className="meta">Espacio disponible: {formatearBytes(disponible)}</p>}
        {errorArchivo !== null && <p role="alert" className="error">{errorArchivo}</p>}
        {progreso !== null && (
          <div>
            <progress max={1} value={progreso} aria-label="Progreso de la subida" />
            <span> {Math.round(progreso * 100)} %</span>
            <div>
              <button type="button" onClick={() => control.current?.abort()}>Cancelar subida</button>
            </div>
          </div>
        )}
      </FormularioVideo>
    </main>
  );
}

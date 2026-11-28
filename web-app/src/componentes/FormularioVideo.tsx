import { useState, type FormEvent } from "react";
import type { DatosVideo, Visibilidad } from "../tipos";
import { parsearEtiquetas, validarDatosVideo } from "../utilidades/validaciones";

interface Props {
  inicial?: DatosVideo;
  textoBoton: string;
  enviando?: boolean;
  alEnviar: (datos: DatosVideo) => void;
  alCancelar?: () => void;
  // Contenido extra del formulario (p. ej. el selector de archivo) antes del botón.
  children?: React.ReactNode;
  // Error externo (del servidor o del archivo) para mostrar junto al formulario.
  error?: string | null;
}

const VACIO: DatosVideo = { titulo: "", descripcion: "", tema: "", etiquetas: [], visibilidad: "publico" };

// Campos de texto y visibilidad de un video; sirve para subir y para editar.
export function FormularioVideo({ inicial = VACIO, textoBoton, enviando = false, alEnviar, alCancelar, children, error }: Props) {
  const [titulo, setTitulo] = useState(inicial.titulo);
  const [descripcion, setDescripcion] = useState(inicial.descripcion);
  const [tema, setTema] = useState(inicial.tema);
  const [etiquetas, setEtiquetas] = useState(inicial.etiquetas.join(", "));
  const [visibilidad, setVisibilidad] = useState<Visibilidad>(inicial.visibilidad);
  const [errorLocal, setErrorLocal] = useState<string | null>(null);

  function enviar(evento: FormEvent) {
    evento.preventDefault();
    const datos: DatosVideo = { titulo: titulo.trim(), descripcion, tema: tema.trim(), etiquetas: parsearEtiquetas(etiquetas), visibilidad };
    const problema = validarDatosVideo(datos);
    setErrorLocal(problema);
    if (problema === null) alEnviar(datos);
  }

  const mensaje = errorLocal ?? error ?? null;
  return (
    <form className="formulario" onSubmit={enviar} noValidate>
      <label>
        Título
        <input value={titulo} onChange={(e) => setTitulo(e.target.value)} disabled={enviando} />
      </label>
      <label>
        Descripción
        <textarea value={descripcion} onChange={(e) => setDescripcion(e.target.value)} disabled={enviando} rows={4} />
      </label>
      <label>
        Tema
        <input value={tema} onChange={(e) => setTema(e.target.value)} disabled={enviando} />
      </label>
      <label>
        Etiquetas (separadas por coma)
        <input value={etiquetas} onChange={(e) => setEtiquetas(e.target.value)} disabled={enviando} />
      </label>
      <label>
        Visibilidad
        <select value={visibilidad} onChange={(e) => setVisibilidad(e.target.value as Visibilidad)} disabled={enviando}>
          <option value="publico">Público</option>
          <option value="privado">Privado</option>
        </select>
      </label>
      {children}
      {mensaje !== null && <p role="alert" className="error">{mensaje}</p>}
      <div className="acciones">
        <button type="submit" disabled={enviando}>{textoBoton}</button>
        {alCancelar && <button type="button" onClick={alCancelar} disabled={enviando}>Cancelar</button>}
      </div>
    </form>
  );
}

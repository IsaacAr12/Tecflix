import { useState, type FormEvent } from "react";
import { Navigate, useLocation, useNavigate } from "react-router-dom";
import { iniciarSesion, registrar } from "../api/usuarios";
import { useSesion } from "../sesion/ContextoSesion";
import { validarClave, validarEmail, validarNombreUsuario } from "../utilidades/validaciones";

type Modo = "ingresar" | "registrar";

export function PaginaIngreso() {
  const { sesion, ingresar } = useSesion();
  const navegar = useNavigate();
  const ubicacion = useLocation();
  const [modo, setModo] = useState<Modo>("ingresar");
  const [nombre, setNombre] = useState("");
  const [email, setEmail] = useState("");
  const [clave, setClave] = useState("");
  const [error, setError] = useState<string | null>(null);
  const [enviando, setEnviando] = useState(false);

  if (sesion !== null) return <Navigate to="/" replace />;

  async function enviar(evento: FormEvent) {
    evento.preventDefault();
    // Al ingresar solo se pide que no estén vacíos: el login responde igual a un usuario inexistente o a una clave mala.
    const problema =
      modo === "registrar"
        ? (validarNombreUsuario(nombre) ?? validarEmail(email) ?? validarClave(clave))
        : nombre.length === 0 || clave.length === 0
          ? "Escriba su nombre de usuario y su clave"
          : null;
    setError(problema);
    if (problema !== null) return;
    setEnviando(true);
    try {
      const usuario =
        modo === "registrar"
          ? await registrar({ nombre_usuario: nombre, email, clave })
          : await iniciarSesion({ nombre_usuario: nombre, clave });
      ingresar(usuario);
      const desde = (ubicacion.state as { desde?: string } | null)?.desde ?? "/";
      navegar(desde, { replace: true });
    } catch (e) {
      setError(e instanceof Error ? e.message : "Ocurrió un error inesperado");
      setEnviando(false);
    }
  }

  function cambiarModo(nuevo: Modo) {
    setModo(nuevo);
    setError(null);
  }

  return (
    <main className="pagina estrecha">
      <h1>{modo === "ingresar" ? "Ingresar" : "Crear cuenta"}</h1>
      <div className="pestanas" role="group" aria-label="Modo">
        <button type="button" aria-pressed={modo === "ingresar"} onClick={() => cambiarModo("ingresar")}>Ingresar</button>
        <button type="button" aria-pressed={modo === "registrar"} onClick={() => cambiarModo("registrar")}>Registrarse</button>
      </div>
      <form className="formulario" onSubmit={(e) => void enviar(e)} noValidate>
        <label>
          Nombre de usuario
          <input value={nombre} onChange={(e) => setNombre(e.target.value)} autoComplete="username" disabled={enviando} />
        </label>
        {modo === "registrar" && (
          <label>
            Email
            <input type="email" value={email} onChange={(e) => setEmail(e.target.value)} autoComplete="email" disabled={enviando} />
          </label>
        )}
        <label>
          Clave
          <input
            type="password"
            value={clave}
            onChange={(e) => setClave(e.target.value)}
            autoComplete={modo === "registrar" ? "new-password" : "current-password"}
            disabled={enviando}
          />
        </label>
        {error !== null && <p role="alert" className="error">{error}</p>}
        <button type="submit" disabled={enviando}>{modo === "ingresar" ? "Ingresar" : "Crear cuenta"}</button>
      </form>
    </main>
  );
}

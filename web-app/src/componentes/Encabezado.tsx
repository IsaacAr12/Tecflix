import { Link, useNavigate } from "react-router-dom";
import { useSesion } from "../sesion/ContextoSesion";
import { BarraCuota } from "./BarraCuota";

export function Encabezado() {
  const { sesion, salir } = useSesion();
  const navegar = useNavigate();
  return (
    <header className="encabezado">
      <Link to="/" className="marca">Tecflix</Link>
      {sesion !== null && (
        <nav aria-label="Principal">
          <Link to="/">Videos</Link>
          <Link to="/subir">Subir video</Link>
          <BarraCuota />
          <span className="usuario">{sesion.nombre_usuario}</span>
          <button
            type="button"
            onClick={() => {
              salir();
              navegar("/ingresar");
            }}
          >
            Salir
          </button>
        </nav>
      )}
    </header>
  );
}

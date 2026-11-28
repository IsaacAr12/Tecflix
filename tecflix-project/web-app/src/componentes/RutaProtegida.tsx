import { Navigate, Outlet, useLocation } from "react-router-dom";
import { useSesion } from "../sesion/ContextoSesion";

// Deja pasar solo a quien tiene sesión; si no, lo manda a /ingresar.
export function RutaProtegida() {
  const { sesion, verificando } = useSesion();
  const ubicacion = useLocation();
  if (verificando) return <p role="status" className="aviso">Comprobando su sesión…</p>;
  if (sesion === null) return <Navigate to="/ingresar" replace state={{ desde: ubicacion.pathname }} />;
  return <Outlet />;
}

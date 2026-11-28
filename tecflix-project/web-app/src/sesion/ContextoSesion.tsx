// Sesión del usuario (SPEC 12.3). Se guarda en localStorage solo {id, nombre_usuario, email}.
import { createContext, useCallback, useContext, useEffect, useMemo, useState, type ReactNode } from "react";
import { ErrorApi } from "../api/http";
import { obtenerUsuario } from "../api/usuarios";
import type { Sesion, Usuario } from "../tipos";

export const CLAVE_SESION = "tecflix.sesion";

export interface ValorSesion {
  sesion: Sesion | null;
  // true mientras se comprueba con el API la sesión guardada.
  verificando: boolean;
  // Sube cada vez que cambia la cuota (subida o borrado) para que BarraCuota se vuelva a leer.
  versionCuota: number;
  ingresar: (usuario: Usuario) => void;
  salir: () => void;
  cuotaCambio: () => void;
}

const Contexto = createContext<ValorSesion | null>(null);

function leerGuardada(): Sesion | null {
  try {
    const texto = window.localStorage.getItem(CLAVE_SESION);
    if (texto === null) return null;
    const dato: unknown = JSON.parse(texto);
    if (
      typeof dato === "object" && dato !== null &&
      typeof (dato as Sesion).id === "number" &&
      typeof (dato as Sesion).nombre_usuario === "string" &&
      typeof (dato as Sesion).email === "string"
    ) {
      const { id, nombre_usuario, email } = dato as Sesion;
      return { id, nombre_usuario, email };
    }
  } catch {
    // almacenamiento no disponible o JSON dañado: se trata como sin sesión
  }
  return null;
}

function guardar(sesion: Sesion | null): void {
  try {
    if (sesion === null) window.localStorage.removeItem(CLAVE_SESION);
    else window.localStorage.setItem(CLAVE_SESION, JSON.stringify(sesion));
  } catch {
    // sin almacenamiento la sesión dura solo mientras la pestaña esté abierta
  }
}

export function ProveedorSesion({ children }: { children: ReactNode }) {
  const [sesion, setSesion] = useState<Sesion | null>(leerGuardada);
  const [verificando, setVerificando] = useState<boolean>(() => leerGuardada() !== null);
  const [versionCuota, setVersionCuota] = useState(0);

  // Al abrir la app se confirma que la sesión guardada siga existiendo (el usuario pudo borrarse).
  useEffect(() => {
    const guardada = leerGuardada();
    if (guardada === null) return;
    let activo = true;
    obtenerUsuario(guardada.id)
      .then(() => undefined)
      .catch((error: unknown) => {
        // Sin conexión (estado 0) se conserva la sesión; cualquier otra respuesta la invalida.
        if (activo && !(error instanceof ErrorApi && error.estado === 0)) {
          guardar(null);
          setSesion(null);
        }
      })
      .finally(() => {
        if (activo) setVerificando(false);
      });
    return () => {
      activo = false;
    };
  }, []);

  const ingresar = useCallback((usuario: Usuario) => {
    const nueva: Sesion = { id: usuario.id, nombre_usuario: usuario.nombre_usuario, email: usuario.email };
    guardar(nueva);
    setSesion(nueva);
  }, []);

  const salir = useCallback(() => {
    guardar(null);
    setSesion(null);
  }, []);

  const cuotaCambio = useCallback(() => setVersionCuota((v) => v + 1), []);

  const valor = useMemo(
    () => ({ sesion, verificando, versionCuota, ingresar, salir, cuotaCambio }),
    [sesion, verificando, versionCuota, ingresar, salir, cuotaCambio],
  );
  return <Contexto.Provider value={valor}>{children}</Contexto.Provider>;
}

export function useSesion(): ValorSesion {
  const valor = useContext(Contexto);
  if (valor === null) throw new Error("useSesion debe usarse dentro de ProveedorSesion");
  return valor;
}

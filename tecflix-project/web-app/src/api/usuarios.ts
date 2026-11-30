// API de Usuarios (SPEC 11.3).
import type { Cuota, Usuario } from "../tipos";
import { ErrorApi, pedir } from "./http";

// SPEC 15.3: el registro se repite en el otro HAProxy si el primero no respondió. Si esa
// repetición responde 409, el primer intento sí llegó y creó al usuario: se inicia sesión con
// las mismas credenciales y se continúa como registrado.
export async function registrar(datos: { nombre_usuario: string; email: string; clave: string }): Promise<Usuario> {
  let repetido = false;
  try {
    return await pedir<Usuario>("usuarios", "/usuarios", {
      metodo: "POST",
      cuerpo: datos,
      reintentable: true,
      alReintentar: () => {
        repetido = true;
      },
    });
  } catch (error) {
    if (!repetido || !(error instanceof ErrorApi) || error.estado !== 409) throw error;
    try {
      return await iniciarSesion({ nombre_usuario: datos.nombre_usuario, clave: datos.clave });
    } catch {
      throw error;  // el 409 era de verdad (nombre o correo de otra persona)
    }
  }
}

export function iniciarSesion(datos: { nombre_usuario: string; clave: string }): Promise<Usuario> {
  // Iniciar sesión no cambia nada en el servidor: se puede repetir.
  return pedir<Usuario>("usuarios", "/usuarios/login", { metodo: "POST", cuerpo: datos, reintentable: true });
}

export function obtenerUsuario(id: number): Promise<Usuario> {
  return pedir<Usuario>("usuarios", `/usuarios/${id}`, { usuarioId: id });
}

export function obtenerCuota(id: number): Promise<Cuota> {
  return pedir<Cuota>("usuarios", `/usuarios/${id}/cuota`, { usuarioId: id });
}

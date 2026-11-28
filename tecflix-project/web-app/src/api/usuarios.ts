// API de Usuarios (SPEC 11.3).
import { leerConfiguracion } from "../config";
import type { Cuota, Usuario } from "../tipos";
import { pedir } from "./http";

export function registrar(datos: { nombre_usuario: string; email: string; clave: string }): Promise<Usuario> {
  return pedir<Usuario>(`${leerConfiguracion().urlUsuarios}/usuarios`, { metodo: "POST", cuerpo: datos });
}

export function iniciarSesion(datos: { nombre_usuario: string; clave: string }): Promise<Usuario> {
  return pedir<Usuario>(`${leerConfiguracion().urlUsuarios}/usuarios/login`, { metodo: "POST", cuerpo: datos });
}

export function obtenerUsuario(id: number): Promise<Usuario> {
  return pedir<Usuario>(`${leerConfiguracion().urlUsuarios}/usuarios/${id}`, { usuarioId: id });
}

export function obtenerCuota(id: number): Promise<Cuota> {
  return pedir<Cuota>(`${leerConfiguracion().urlUsuarios}/usuarios/${id}/cuota`, { usuarioId: id });
}

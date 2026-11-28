// Validaciones del cliente (SPEC 12.4). Repiten las reglas de los APIs (secciones 6.6, 7.1 y 11.2)
// para avisar antes de enviar; quien decide siempre es el servidor.
// Cada función devuelve el mensaje de error, o null si el valor es válido.

import type { DatosVideo } from "../tipos";

export const EXTENSIONES_VIDEO = ["mp4", "mov", "mkv", "webm", "avi"] as const;

export const LIMITES = {
  titulo: 200,
  descripcion: 5000,
  tema: 100,
  etiquetas: 20,
  etiqueta: 50,
} as const;

// Largo en caracteres (no en unidades UTF-16), como lo cuentan los APIs.
const largo = (texto: string) => [...texto].length;

export function validarNombreUsuario(nombre: string): string | null {
  const n = largo(nombre);
  if (n < 3 || n > 31) return "El nombre de usuario debe tener entre 3 y 31 caracteres";
  if (!/^[A-Za-z0-9_.-]+$/.test(nombre)) return "Solo letras, dígitos, «_», «.» y «-»";
  return null;
}

export function validarEmail(email: string): string | null {
  if (email.length === 0 || largo(email) > 63) return "El email debe tener entre 1 y 63 caracteres";
  // eslint-disable-next-line no-control-regex
  if (/[\u0000- \u007f]/.test(email)) return "El email no puede tener espacios";
  const arroba = email.indexOf("@");
  if (arroba === -1 || arroba !== email.lastIndexOf("@")) return "El email debe tener una sola «@»";
  if (arroba === 0) return "Falta lo que va antes de la «@»";
  const dominio = email.slice(arroba + 1);
  if (dominio.length < 3 || !dominio.includes(".") || dominio.startsWith(".") || dominio.endsWith(".")) {
    return "El dominio del email no es válido";
  }
  return null;
}

export function validarClave(clave: string): string | null {
  const n = largo(clave);
  if (n < 8 || n > 128) return "La clave debe tener entre 8 y 128 caracteres";
  return null;
}

export function validarTitulo(titulo: string): string | null {
  if (titulo.trim().length === 0) return "El título es obligatorio";
  if (largo(titulo) > LIMITES.titulo) return `El título admite hasta ${LIMITES.titulo} caracteres`;
  return null;
}

export function validarDescripcion(descripcion: string): string | null {
  return largo(descripcion) > LIMITES.descripcion ? `La descripción admite hasta ${LIMITES.descripcion} caracteres` : null;
}

export function validarTema(tema: string): string | null {
  return largo(tema) > LIMITES.tema ? `El tema admite hasta ${LIMITES.tema} caracteres` : null;
}

// «a, b,,c » -> ["a", "b", "c"]. Quita espacios, vacías y repetidas.
export function parsearEtiquetas(texto: string): string[] {
  const vistas = new Set<string>();
  for (const parte of texto.split(",")) {
    const etiqueta = parte.trim();
    if (etiqueta.length > 0) vistas.add(etiqueta);
  }
  return [...vistas];
}

export function validarEtiquetas(etiquetas: string[]): string | null {
  if (etiquetas.length > LIMITES.etiquetas) return `Máximo ${LIMITES.etiquetas} etiquetas`;
  if (etiquetas.some((e) => largo(e) > LIMITES.etiqueta)) return `Cada etiqueta admite hasta ${LIMITES.etiqueta} caracteres`;
  return null;
}

export function extensionDe(nombreArchivo: string): string {
  const punto = nombreArchivo.lastIndexOf(".");
  return punto === -1 ? "" : nombreArchivo.slice(punto + 1).toLowerCase();
}

// disponibleBytes: lo que queda de la cuota; si no se conoce, solo se revisa la extensión.
export function validarArchivo(archivo: { name: string; size: number } | null, disponibleBytes?: number): string | null {
  if (archivo === null) return "Elija el archivo de video";
  if (!(EXTENSIONES_VIDEO as readonly string[]).includes(extensionDe(archivo.name))) {
    return `Formato no soportado. Use ${EXTENSIONES_VIDEO.join(", ")}`;
  }
  if (archivo.size === 0) return "El archivo está vacío";
  if (disponibleBytes !== undefined && archivo.size > disponibleBytes) {
    return "El archivo es más grande que el espacio que le queda en su cuota";
  }
  return null;
}

// Primer error de los campos de texto de un video, o null si todos son válidos.
export function validarDatosVideo(datos: DatosVideo): string | null {
  return (
    validarTitulo(datos.titulo) ??
    validarDescripcion(datos.descripcion) ??
    validarTema(datos.tema) ??
    validarEtiquetas(datos.etiquetas)
  );
}

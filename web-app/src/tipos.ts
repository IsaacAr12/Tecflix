// Formas de los datos que devuelven los APIs (SPEC 6.4, 7 y 11).

export interface Usuario {
  id: number;
  nombre_usuario: string;
  email: string;
  cuota_bytes: number;
  usado_bytes: number;
  disponible_bytes: number;
  fecha_registro: number;
}

// Lo único del usuario que se guarda en el navegador (SPEC 12.3). Nunca la contraseña.
export interface Sesion {
  id: number;
  nombre_usuario: string;
  email: string;
}

export interface Cuota {
  cuota_bytes: number;
  usado_bytes: number;
  disponible_bytes: number;
}

export type Visibilidad = "publico" | "privado";
export type EstadoVideo = "procesando" | "listo" | "error";

export interface Video {
  id: string;
  titulo: string;
  descripcion: string;
  autor_id: number;
  autor_nombre: string;
  duracion_seg: number;
  fecha_carga: string;
  tema: string;
  etiquetas: string[];
  visibilidad: Visibilidad;
  estado: EstadoVideo;
  ruta_manifest: string;
  tamano_original_bytes: number;
  tamano_bytes: number;
  mensaje_error?: string;
}

export type CampoOrden = "titulo" | "autor" | "fecha";
export type Direccion = "asc" | "desc";

export interface ConsultaVideos {
  ordenar: CampoOrden;
  orden: Direccion;
  pagina: number;
  limite: number;
}

export interface PaginaVideos {
  videos: Video[];
  pagina: number;
  limite: number;
  total: number;
  total_paginas: number;
}

// Campos que el usuario puede escribir de un video (subida y edición, SPEC 7.2 y 12.4).
export interface DatosVideo {
  titulo: string;
  descripcion: string;
  tema: string;
  etiquetas: string[];
  visibilidad: Visibilidad;
}

export interface RespuestaSubida {
  id_video: string;
  estado: EstadoVideo;
}

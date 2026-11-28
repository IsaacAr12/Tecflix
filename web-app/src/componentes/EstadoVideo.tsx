import type { EstadoVideo as Estado } from "../tipos";

const TEXTOS: Record<Estado, string> = {
  procesando: "Procesando",
  listo: "Listo",
  error: "Error",
};

// El estado se dice con texto además del color (accesibilidad, SPEC 12.5).
export function EstadoVideo({ estado }: { estado: Estado }) {
  return <span className={`estado estado-${estado}`}>{TEXTOS[estado]}</span>;
}

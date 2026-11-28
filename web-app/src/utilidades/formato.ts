// Formato de números y fechas para mostrar en pantalla.

const UNIDADES = ["B", "KB", "MB", "GB", "TB"];

export function formatearBytes(bytes: number): string {
  if (!Number.isFinite(bytes) || bytes < 0) return "—";
  let valor = bytes;
  let unidad = 0;
  while (valor >= 1024 && unidad < UNIDADES.length - 1) {
    valor /= 1024;
    unidad += 1;
  }
  const texto = unidad === 0 || valor >= 100 ? valor.toFixed(0) : valor.toFixed(1);
  return `${texto} ${UNIDADES[unidad]}`;
}

export function formatearDuracion(segundos: number): string {
  if (!Number.isFinite(segundos) || segundos <= 0) return "—";
  const total = Math.round(segundos);
  const horas = Math.floor(total / 3600);
  const minutos = Math.floor((total % 3600) / 60);
  const resto = total % 60;
  const dos = (n: number) => String(n).padStart(2, "0");
  return horas > 0 ? `${horas}:${dos(minutos)}:${dos(resto)}` : `${minutos}:${dos(resto)}`;
}

export function formatearFecha(iso: string): string {
  const fecha = new Date(iso);
  if (Number.isNaN(fecha.getTime())) return "—";
  return fecha.toLocaleDateString("es-CR", { year: "numeric", month: "short", day: "numeric" });
}

// Porcentaje usado de la cuota, entre 0 y 100.
export function porcentajeUsado(usado: number, cuota: number): number {
  if (cuota <= 0) return 100;
  return Math.min(100, Math.max(0, (usado / cuota) * 100));
}

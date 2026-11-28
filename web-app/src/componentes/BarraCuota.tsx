import { useEffect, useState } from "react";
import { obtenerCuota } from "../api/usuarios";
import { useSesion } from "../sesion/ContextoSesion";
import type { Cuota } from "../tipos";
import { formatearBytes, porcentajeUsado } from "../utilidades/formato";

// Muestra cuánto de la cuota de almacenamiento lleva usado el usuario.
export function BarraCuota() {
  const { sesion, versionCuota } = useSesion();
  const [cuota, setCuota] = useState<Cuota | null>(null);
  const [fallo, setFallo] = useState(false);
  const id = sesion?.id;

  useEffect(() => {
    if (id === undefined) return;
    let activo = true;
    obtenerCuota(id)
      .then((c) => {
        if (activo) {
          setCuota(c);
          setFallo(false);
        }
      })
      .catch(() => {
        if (activo) setFallo(true);
      });
    return () => {
      activo = false;
    };
  }, [id, versionCuota]);

  if (fallo) return <span className="cuota cuota-error">Cuota no disponible</span>;
  if (cuota === null) return <span className="cuota">Cuota…</span>;
  const porcentaje = porcentajeUsado(cuota.usado_bytes, cuota.cuota_bytes);
  return (
    <div className="cuota" title={`Disponible: ${formatearBytes(cuota.disponible_bytes)}`}>
      <span>
        {formatearBytes(cuota.usado_bytes)} de {formatearBytes(cuota.cuota_bytes)}
      </span>
      <progress max={100} value={porcentaje} aria-label="Cuota usada" />
    </div>
  );
}

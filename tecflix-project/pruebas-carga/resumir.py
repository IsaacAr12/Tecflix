#!/usr/bin/env python3
"""Tabla por escalón de una prueba escalonada de k6 (SPEC 23.5).

Lee el JSON de --summary-export de una corrida con PERFIL=escalonado y escribe, para cada
escalón: VUs, peticiones por segundo, p50/p95/p99, tasa de errores y respuestas 503. Al final
marca los tres puntos que pide el SPEC:

  - límite de capacidad: el mayor escalón que cumple todos los umbrales;
  - punto de degradación: el primer escalón con p95 mayor que el doble de la del escalón 1;
  - punto de rechazo: el primer escalón con más de 1 % de 503 o de errores de conexión.

Solo calcula los números; el análisis lo escribe el equipo en el paper.

Uso:
  python3 resumir.py docs/rendimiento/2026-12-01-navegacion-C2.json --umbral-p95-ms 500
  python3 resumir.py archivo.json --escalones 10,25,50 --duracion-escalon 2m --umbral-p95-ms 1000
"""
import argparse
import json
import sys


def segundos(texto):
    if texto.endswith("ms"):
        return float(texto[:-2]) / 1000
    if texto.endswith("m"):
        return float(texto[:-1]) * 60
    if texto.endswith("h"):
        return float(texto[:-1]) * 3600
    return float(texto.rstrip("s"))


def metrica(metricas, nombre, escalon, extra=""):
    for clave in (f"{nombre}{{escalon:{escalon}{extra}}}",):
        if clave in metricas:
            return metricas[clave]
    return None


def resumir(archivo, escalones, duracion_escalon, umbral_p95_ms, filtro):
    with open(archivo, encoding="utf-8") as entrada:
        metricas = json.load(entrada)["metrics"]
    extra = f",{filtro}" if filtro else ""
    ventana = 10 + segundos(duracion_escalon)  # subida de 10 s + meseta
    filas = []
    for indice, vus in enumerate(escalones, start=1):
        duracion = metrica(metricas, "http_req_duration", indice, extra)
        fallidas = metrica(metricas, "http_req_failed", indice)
        peticiones = metrica(metricas, "http_reqs", indice)
        rechazos = metricas.get(f"http_reqs{{escalon:{indice},status:503}}", {})
        if not duracion or not peticiones or peticiones.get("count", 0) == 0:
            break  # la prueba se detuvo antes (abortOnFail) o el escalón no tuvo tráfico
        total = peticiones["count"]
        filas.append({
            "escalon": indice,
            "vus": vus,
            "rps": total / ventana,
            "p50": duracion.get("med", 0.0),
            "p95": duracion.get("p(95)", 0.0),
            "p99": duracion.get("p(99)", 0.0),
            "errores": (fallidas or {}).get("value", 0.0),
            "rechazos": rechazos.get("count", 0) / total,
        })
    if not filas:
        sys.exit("El archivo no tiene submétricas por escalón: ¿se corrió con PERFIL=escalonado?")

    print("| Escalón | VUs | Peticiones/s | p50 (ms) | p95 (ms) | p99 (ms) | Errores | 503 |")
    print("|---:|---:|---:|---:|---:|---:|---:|---:|")
    for fila in filas:
        print(f"| {fila['escalon']} | {fila['vus']} | {fila['rps']:.1f} | {fila['p50']:.1f} | {fila['p95']:.1f} "
              f"| {fila['p99']:.1f} | {fila['errores'] * 100:.2f} % | {fila['rechazos'] * 100:.2f} % |")

    cumplen = [f for f in filas if f["p95"] < umbral_p95_ms and f["errores"] < 0.01]
    base = filas[0]["p95"]
    degradacion = next((f for f in filas if f["p95"] > 2 * base), None)
    rechazo = next((f for f in filas if f["rechazos"] > 0.01 or f["errores"] > 0.01), None)
    print()
    print(f"- Límite de capacidad (p95 < {umbral_p95_ms:g} ms y errores < 1 %): "
          + (f"{cumplen[-1]['vus']} VUs" if cumplen else "ningún escalón cumple"))
    print(f"- Punto de degradación (p95 > 2 x {base:.1f} ms): "
          + (f"{degradacion['vus']} VUs" if degradacion else "no se alcanzó"))
    print("- Punto de rechazo (> 1 % de 503 o de errores): "
          + (f"{rechazo['vus']} VUs" if rechazo else "no se alcanzó"))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("archivo", help="salida de k6 --summary-export")
    parser.add_argument("--escalones", default="10,25,50,100,200,400,800")
    parser.add_argument("--duracion-escalon", default="2m")
    parser.add_argument("--umbral-p95-ms", type=float, default=500.0,
                        help="500 para navegación, 1000 para segmentos (SPEC 23.5)")
    parser.add_argument("--filtro", default="",
                        help='submétrica de duración a usar, por ejemplo "tipo:segmento" en reproduccion.js')
    argumentos = parser.parse_args()
    escalones = [int(n) for n in argumentos.escalones.split(",")]
    resumir(argumentos.archivo, escalones, argumentos.duracion_escalon, argumentos.umbral_p95_ms, argumentos.filtro)


if __name__ == "__main__":
    main()

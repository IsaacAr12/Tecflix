# Resultados de las pruebas de carga (SPEC 23.7)

Este archivo solo guarda los **datos**. El análisis y las conclusiones van en el paper, escritos
por el equipo sin ayuda de AI (lo exige el enunciado). Los JSON de cada corrida están en esta
misma carpeta (`<fecha>-<escenario>-<config>.json`).

Definiciones (SPEC 23.5): **límite de capacidad** = mayor escalón que cumple todos los umbrales;
**punto de degradación** = primer escalón con p95 > 2 × p95 del escalón de 10 VUs; **punto de
rechazo** = primer escalón con más de 1 % de `503` de HAProxy o de errores de conexión.

## 1. Resumen por configuración (perfil escalonado, `mixto.js`)

| Config. | Límite de capacidad (VUs) | Punto de degradación (VUs) | Punto de rechazo (VUs) | Req/s en el límite |
|---|---|---|---|---|
| V1 | | | | |
| C1 | | | | |
| C2 | | | | |

## 2. Detalle por escalón

Copiar una tabla por escenario y configuración.

### `<escenario>` — `<config>`

| VUs | Req/s | p50 (ms) | p95 (ms) | p99 (ms) | Errores (%) | 503 HAProxy (%) | CPU A (%) | CPU B (%) | RAM A | RAM B |
|---|---|---|---|---|---|---|---|---|---|---|
| 10 | | | | | | | | | | |
| 25 | | | | | | | | | | |
| 50 | | | | | | | | | | |
| 100 | | | | | | | | | | |
| 200 | | | | | | | | | | |
| 400 | | | | | | | | | | |
| 800 | | | | | | | | | | |

## 3. Optimizaciones (SPEC 22, interruptor en 0 y en 1, mediana de 3)

| # | Escenario | Métrica | Con el interruptor en 0 | En 1 | Cambio |
|---|---|---|---|---|---|
| O1 | reproduccion.js | p95 segmentos (ms) / peticiones a Metadata por s | | | |
| O2 | mixto.js | `cliente_http_duracion_ms` p95 (ms) | | | |
| O3 | navegacion.js | `btree_lecturas_disco_total` por búsqueda | | | |
| O4 | navegacion.js + 10 000 videos | `totalDocsExamined` / `mongo_consulta_duracion_ms` p95 | | | |
| O5 | navegacion.js escalonado | punto de rechazo (VUs) | | | |
| O6 | reproduccion.js en C2 | tasa de aciertos de `cache_autorizacion_total` | | | |
| O7 | navegacion.js (`limite=50`) | bytes por respuesta del listado | | | |

## 4. Failover bajo carga (SPEC 23.6)

| Se apaga | Errores en la transición | Segundos hasta 0 errores | Elección de MongoDB (s) | Nuevo primario de Usuarios (s) | Resincronización de A (s) | Videos copiados al volver |
|---|---|---|---|---|---|---|
| Máquina A | | | | | | |
| Máquina B | | | | | | |
| Primario de MongoDB | | | | | | |

## 5. Capturas del dashboard

Agregar aquí las capturas de Aspire y Prometheus de cada serie (`capturas/<fecha>-<escenario>-<config>.png`).

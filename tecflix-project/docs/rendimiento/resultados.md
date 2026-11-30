# Resultados de las pruebas de carga (SPEC 23.7)

Este archivo solo guarda los **datos**. El análisis y las conclusiones van en el paper, escritos
por el equipo sin ayuda de AI (lo exige el enunciado). Los JSON de cada corrida están en esta
misma carpeta (`<fecha>-mixto-<config>-<VUs>vus.json` y `2026-11-30-failover-A.json/.csv`).

Definiciones (SPEC 23.5): **límite de capacidad** = mayor escalón que cumple todos los umbrales;
**punto de degradación** = primer escalón con p95 > 2 × p95 del escalón de 10 VUs; **punto de
rechazo** = primer escalón con más de 1 % de `503` de HAProxy o de errores de conexión.

Condiciones de esta serie (2026-11-30):
- Escalones de **30 s** (el SPEC pide 2 min), cada escalón es una corrida de k6 con VUs constantes
  (`correr_y_llenar.py`). Se corta cuando un escalón supera el 10 % de errores.
- Red entre máquinas: VPN Radmin. Máquinas en `maquinas.md`.
- CPU = promedio del escalón, suma de los contenedores de Tecflix de esa máquina (`docker stats`,
  100 % = 1 núcleo). RAM = máximo del escalón. Las ventanas de cada escalón son aproximadas (~60 s).
- "—" = no medido.

## 1. Resumen por configuración (perfil escalonado, `mixto.js`)

| Config. | Límite de capacidad (VUs) | Punto de degradación (VUs) | Punto de rechazo (VUs) | Req/s en el límite | Req/s máximo | Corte (>10 % errores) |
|---|---|---|---|---|---|---|
| V1 | 10 | 25 | nunca (sin HAProxy, no hay 503) | 6.4 | 11.8 | no se cortó (llegó a 800) |
| C1 | 10 | 50 | 200 | 6.5 | 83.2 | 400 |
| C2 | < 10 | > 200 | 100 | — | 62.6 | 200 |
| C2 sin optimizaciones | < 10 | 50 | 50 | — | 90.9 | 400 |

## 2. Detalle por escalón

### `mixto.js` — `V1` (tag `v1.0`, solo A, sin HAProxy)

| VUs | Req/s | p50 (ms) | p95 (ms) | p99 (ms) | Errores (%) | 503 HAProxy (%) | CPU A (%) | CPU B (%) | RAM A | RAM B |
|---|---|---|---|---|---|---|---|---|---|---|
| 10 | 6.4 | 14 | 219 | 599 | 0.00 | 0.00 | 6 | — | 386 MiB | — |
| 25 | 9.1 | 18 | 929 | 33185 | 2.19 | 0.00 | 21 | — | 475 MiB | — |
| 50 | 10.3 | 45 | 33335 | 44313 | 1.94 | 0.00 | 34 | — | 440 MiB | — |
| 100 | 11.8 | 48 | 43883 | 55683 | 0.56 | 0.00 | 21 | — | 471 MiB | — |
| 200 | 11.6 | 43 | 44071 | 55473 | 4.29 | 0.00 | 29 | — | 510 MiB | — |
| 400 | 11.5 | 48 | 43285 | 54948 | 6.54 | 0.00 | 37 | — | 570 MiB | — |
| 800 | 10.0 | 51 | 46128 | 58489 | 5.68 | 0.00 | 250 | — | 667 MiB | — |

### `mixto.js` — `C1` (V2.0, un nodo: APIs y HAProxy de B detenidos)

| VUs | Req/s | p50 (ms) | p95 (ms) | p99 (ms) | Errores (%) | 503 HAProxy (%) | CPU A (%) | CPU B (%) | RAM A | RAM B |
|---|---|---|---|---|---|---|---|---|---|---|
| 10 | 6.5 | 14 | 335 | 1307 | 0.00 | 0.00 | 281 | — | 725 MiB | — |
| 25 | 15.5 | 16 | 247 | 2021 | 0.00 | 0.00 | 210 | — | 748 MiB | — |
| 50 | 29.7 | 22 | 761 | 2054 | 0.00 | 0.00 | 160 | — | 786 MiB | — |
| 100 | 52.7 | 39 | 2017 | 3793 | 0.03 | 0.00 | 318 | — | 965 MiB | — |
| 200 | 71.7 | 190 | 4272 | 9068 | 2.26 | 2.23 | 339 | — | 1046 MiB | — |
| 400 | 83.2 | 637 | 8022 | 16267 | 15.38 | 14.32 | 241 | — | 1126 MiB | — |
| 800 | — | — | — | — | — | — | — | — | — | — |

### `mixto.js` — `C2` (V2.0, dos nodos) — corrida 2 (04:01–04:06)

| VUs | Req/s | p50 (ms) | p95 (ms) | p99 (ms) | Errores (%) | 503 HAProxy (%) | CPU A (%) | CPU B (%) | RAM A | RAM B |
|---|---|---|---|---|---|---|---|---|---|---|
| 10 | 4.3 | 247 | 3653 | 11827 | 0.00 | 0.00 | 22 | 22 | 902 MiB | 338 MiB |
| 25 | 11.5 | 191 | 1754 | 5707 | 0.00 | 0.00 | 23 | 22 | 903 MiB | 499 MiB |
| 50 | 19.3 | 183 | 2267 | 14292 | 0.00 | 0.00 | 34 | 139 | 925 MiB | 753 MiB |
| 100 | 33.1 | 68 | 3973 | 14162 | 6.39 | 5.79 | 195 | 10 | 1346 MiB | 383 MiB |
| 200 | 62.6 | 109 | 3725 | 7538 | 13.45 | 10.23 | 345 | 17 | 1427 MiB | 446 MiB |
| 400 | — | — | — | — | — | — | — | — | — | — |
| 800 | — | — | — | — | — | — | — | — | — | — |

### `mixto.js` — `C2` — corrida 1 (03:27–03:32, primera serie; sus JSON se sobrescribieron)

| VUs | Req/s | p50 (ms) | p95 (ms) | p99 (ms) | Errores (%) | 503 HAProxy (%) | CPU A (%) | CPU B (%) | RAM A | RAM B |
|---|---|---|---|---|---|---|---|---|---|---|
| 10 | 4.5 | 109 | 4449 | 9882 | 0.00 | 0.00 | — | — | — | — |
| 25 | 9.7 | 228 | 2449 | 9691 | 0.00 | 0.00 | 9 | — | 616 MiB | — |
| 50 | 16.0 | 517 | 4296 | 12647 | 1.98 | 1.98 | 120 | 8 | 1029 MiB | 749 MiB |
| 100 | 25.8 | 826 | 3387 | 19643 | 0.06 | 0.00 | 222 | 196 | 1079 MiB | 1155 MiB |
| 200 | 44.0 | 539 | 4295 | 29124 | 19.73 | 15.90 | 66 | 21 | 867 MiB | 802 MiB |

### `mixto.js` — `C2-sinopt` (C2 con todos los interruptores de SPEC 22 en 0)

| VUs | Req/s | p50 (ms) | p95 (ms) | p99 (ms) | Errores (%) | 503 HAProxy (%) | CPU A (%) | CPU B (%) | RAM A | RAM B |
|---|---|---|---|---|---|---|---|---|---|---|
| 10 | 6.8 | 155 | 1499 | 6141 | 0.00 | 0.00 | 101 | 9 | 743 MiB | 348 MiB |
| 25 | 10.5 | 241 | 1940 | 8040 | 0.00 | 0.00 | 74 | 18 | 504 MiB | 374 MiB |
| 50 | 19.0 | 33 | 3364 | 18450 | 3.60 | 3.16 | 75 | 19 | 516 MiB | 388 MiB |
| 100 | 37.4 | 32 | 2841 | 14738 | 5.25 | 4.63 | 288 | 18 | 761 MiB | 550 MiB |
| 200 | 59.6 | 140 | 3545 | 10268 | 9.00 | 7.15 | 335 | 113 | 771 MiB | 935 MiB |
| 400 | 90.9 | 765 | 6544 | 12205 | 12.49 | 10.10 | 191 | 129 | 777 MiB | 803 MiB |
| 800 | — | — | — | — | — | — | — | — | — | — |

## 3. Optimizaciones (SPEC 22, interruptor en 0 y en 1, mediana de 3)

No se midió cada optimización por separado ni con 3 repeticiones. Se hizo una sola corrida de C2
con **todos** los interruptores en 0 (`CACHE_AUTORIZACION_SEG=0`, `CONEXIONES_PERSISTENTES=0`,
`CACHE_BTREE_NODOS=0`, `INDICES_LISTADO_V2=0`, `AFINIDAD_VIDEO=0`, `COMPRIMIR_RESPUESTAS=0`;
`HILOS_HTTP`/`MAXCONN_API` sin cambio) y se comparó con C2 corrida 2 (todos en 1).

| # | Escenario | Métrica | Con el interruptor en 0 | En 1 | Cambio |
|---|---|---|---|---|---|
| O1 | reproduccion.js | p95 segmentos (ms) / peticiones a Metadata por s | — | — | — |
| O2 | mixto.js | `cliente_http_duracion_ms` p95 (ms) | — | — | — |
| O3 | navegacion.js | `btree_lecturas_disco_total` por búsqueda | — | — | — |
| O4 | navegacion.js + 10 000 videos | `totalDocsExamined` / `mongo_consulta_duracion_ms` p95 | — | — | — |
| O5 | navegacion.js escalonado | punto de rechazo (VUs) | — | — | — |
| O6 | reproduccion.js en C2 | tasa de aciertos de `cache_autorizacion_total` | — | — | — |
| O7 | navegacion.js (`limite=50`) | bytes por respuesta del listado | — | — | — |
| Todas | mixto.js escalonado en C2 | punto de rechazo (VUs) | 50 | 100 | — |
| Todas | mixto.js escalonado en C2 | errores a 50 VUs (%) | 3.60 | 0.00 | — |
| Todas | mixto.js escalonado en C2 | p95 a 10 VUs (ms) | 1499 | 3653 | — |
| Todas | mixto.js escalonado en C2 | escalón de corte (VUs) | 400 | 200 | — |

## 4. Failover bajo carga (SPEC 23.6)

`mixto.js`, perfil sostenido, 10 VUs, 10 min (04:29:58–04:40:26), carga solo hacia el HAProxy de B.
A detenida con `docker compose stop` (todos sus contenedores, incluido el MongoDB primario) de
04:33:00 a 04:37:00.

| Se apaga | Errores en la transición | Segundos hasta 0 errores | Elección de MongoDB (s) | Nuevo primario de Usuarios (s) | Resincronización de A (s) | Videos copiados al volver |
|---|---|---|---|---|---|---|
| Máquina A | 88 de 2262 (3.89 %) mientras A estuvo caída | ~0 s después de encender A (último error 04:37:00) | — | — | — | — |
| Máquina B | — | — | — | — | — | — |
| Primario de MongoDB | — | — | — | — | — | — |

Detalle de la prueba de la máquina A:

| Fase | Peticiones | Fallidas | Errores (%) | p95 (ms) |
|---|---|---|---|---|
| Antes (04:29:58–04:33:00) | 1215 | 6 | 0.49 | 2950 |
| A caída (04:33:00–04:37:00) | 2262 | 88 | 3.89 | 2061 |
| Después (04:37:00–04:40:26) | 1425 | 1 | 0.07 | 2244 |

| Operación (con A caída) | Peticiones | Fallidas |
|---|---|---|
| segmento | 85 | 47 |
| manifiesto | 9 | 8 |
| listado | 416 | 2 |
| detalle | 424 | 1 |
| subida | 44 | 2 |
| cuota | 443 | 0 |

- Primer error tras el stop: 04:33:02 (502 y 503).
- Total de la prueba: 4902 peticiones, 95 fallidas (1.93 %), 90 respuestas 503, 0 errores de conexión.

## 5. Capturas del dashboard

Agregar aquí las capturas de Aspire y Prometheus de cada serie (`capturas/<fecha>-<escenario>-<config>.png`).

# Resultados de las pruebas de carga (SPEC 22 y 23)

Este archivo **solo guarda los datos**. El análisis y las conclusiones los escribe el equipo en
el paper, sin ayuda de AI (lo exige el enunciado).

Las tablas por escalón se generan con `pruebas-carga/resumir.py` a partir de los JSON de esta
misma carpeta (`<fecha>-<escenario>-<config>.json`).

## 1. Límites por configuración (23.5)

### Navegación (umbral p95 < 500 ms)

| Config. | Límite de capacidad | Punto de degradación | Punto de rechazo | Archivo |
|---|---|---|---|---|
| V1 | | | | |
| C1 | | | | |
| C2 | | | | |

### Reproducción, segmentos (umbral p95 < 1000 ms)

| Config. | Límite de capacidad | Punto de degradación | Punto de rechazo | Archivo |
|---|---|---|---|---|
| V1 | | | | |
| C1 | | | | |
| C2 | | | | |

### Mixto

| Config. | Límite de capacidad | Punto de degradación | Punto de rechazo | Archivo |
|---|---|---|---|---|
| V1 | | | | |
| C1 | | | | |
| C2 | | | | |

(Pegue debajo de cada una la tabla por escalón de `resumir.py` y la CPU/memoria de cada máquina.)

## 2. Sostenido y pico (23.4)

| Prueba | Config. | VUs | p95 al inicio | p95 al final | Errores | Observaciones (memoria, cola de transcodificación, disco) |
|---|---|---|---|---|---|---|
| Sostenido 10 min | C2 | | | | | |
| Pico 10 → 400 | C2 | | | | | |

## 3. Failover bajo carga (23.6)

| Se apaga | Errores en la transición | Segundos hasta 0 errores | Elección de MongoDB (s) | Nuevo primario de Usuarios (s) | Resincronización (s) | Videos copiados al volver |
|---|---|---|---|---|---|---|
| Máquina A | | | | | | |
| Máquina B | | | | | | |
| Primario de MongoDB | | | | | | |

## 4. Optimizaciones (22.1): interruptor en 0 y en 1

Mismo ejecutable, mismo escenario, misma máquina; tres repeticiones, se reporta la mediana.

| # | Interruptor | Escenario | Métrica | Con 0 | Con 1 | Archivos |
|---|---|---|---|---|---|---|
| O1 | `CACHE_AUTORIZACION_SEG` | reproduccion.js | p95 de segmentos; peticiones/s a Metadata; `cache_autorizacion_total` | | | |
| O2 | `CONEXIONES_PERSISTENTES` | mixto.js | `cliente_http_duracion_ms` por `persistente` | | | |
| O3 | `CACHE_BTREE_NODOS` | navegacion.js | `btree_lecturas_disco_total` / búsquedas; p95 de `GET /usuarios/{id}` | | | |
| O4 | `INDICES_LISTADO_V2` | `docs/rendimiento/explain-listado.js` + navegacion.js | etapas, `totalDocsExamined`, `nReturned`; `mongo_consulta_duracion_ms` | | | |
| O5 | `HILOS_HTTP` / `MAXCONN_API` | navegacion.js escalonado | curva latencia vs. VUs; punto de rechazo | | | |
| O6 | `AFINIDAD_VIDEO` | reproduccion.js (C2) | aciertos de `cache_autorizacion_total`; p95 de segmentos | | | |
| O7 | `COMPRIMIR_RESPUESTAS` | navegacion.js | bytes recibidos (`data_received`); p95 del listado | | | |

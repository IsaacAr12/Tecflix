# Dashboard del sistema

Los tres APIs envían traces y métricas por OpenTelemetry (OTLP) al collector. El collector los reenvía a **Aspire** y expone las métricas a **Prometheus** (SPEC 9).

| Herramienta | URL | Para qué |
|---|---|---|
| Aspire | <http://localhost:18888> | Traces (menú **Seguimientos**) y métricas por servicio (menú **Métricas**) |
| Prometheus | <http://localhost:9090> | Consultas sobre las métricas y comparación entre servicios |
| Estado de cada API | `localhost:8081/salud`, `:8082/salud`, `:8083/salud` | `ok` o `degradado` (503) y sus dependencias |

Los APIs no envían *logs*, por eso la pantalla **Estructurado** de Aspire aparece vacía. Es lo esperado.

## Métricas

| Métrica | API | Qué dice del rendimiento |
|---|---|---|
| `http_peticiones_total` (`ruta`, `metodo`, `codigo`) | los tres | Cuánto tráfico recibe cada ruta y qué códigos devuelve |
| `http_duracion_ms` (histograma) | los tres | Latencia por ruta (p50, p90, p99) |
| `http_errores_total` | los tres | Respuestas 5xx |
| `btree_busqueda_duracion_ms` | Usuarios | Costo de buscar en el árbol B |
| `btree_lecturas_disco_total` (`operacion`) | Usuarios | Nodos leídos del disco por `buscar` e `insertar` |
| `mongo_consulta_duracion_ms` | Metadata | Latencia de las consultas a MongoDB |
| `transcodificacion_duracion_seg` | Streaming | Cuánto tarda ffmpeg por video |
| `transcodificaciones_en_cola` | Streaming | Videos esperando un hilo de transcodificación |
| `segmentos_servidos_total`, `bytes_servidos_total` | Streaming | Carga de reproducción |
| `compensaciones_fallidas_total` | Streaming | Subidas que fallaron a medias y no se pudieron deshacer (cuota o metadata inconsistentes) |

Las rutas están normalizadas (`/videos/:id`), así que no hay una serie por video.

## Consultas de Prometheus

Copiar en la barra de **Query** y presionar **Execute**. Si alguna no devuelve datos, escribir el nombre de la métrica y usar el autocompletado: el exportador puede agregar sufijos (`_bucket`, `_sum`, `_count`) o la unidad al nombre.

```promql
# Peticiones por segundo de cada API
sum by (exported_job) (rate(http_peticiones_total[1m]))

# Peticiones por ruta y código
sum by (exported_job, ruta, codigo) (http_peticiones_total)

# Porcentaje de respuestas 5xx
sum(rate(http_errores_total[5m])) / sum(rate(http_peticiones_total[5m]))

# Latencia p95 por API (ajustar el nombre si el exportador lo cambia)
histogram_quantile(0.95, sum by (le, exported_job) (rate(http_duracion_ms_bucket[5m])))

# Videos esperando transcodificación
transcodificaciones_en_cola

# Tiempo promedio de transcodificación
rate(transcodificacion_duracion_seg_sum[5m]) / rate(transcodificacion_duracion_seg_count[5m])

# Lecturas de disco del árbol B por operación
sum by (operacion) (btree_lecturas_disco_total)
```

## Cómo leerlo (qué buscar)

- **Un API lento:** subir la latencia p95 de ese API y ver en Aspire el trace de una petición lenta para saber qué llamada interna tarda.
- **Subidas lentas:** `transcodificacion_duracion_seg` alto o `transcodificaciones_en_cola` que no baja indican que falta capacidad de transcodificación (`HILOS_TRANSCODIFICACION`).
- **Metadata lento:** comparar `mongo_consulta_duracion_ms` con `http_duracion_ms` de `/videos`.
- **Datos inconsistentes:** `compensaciones_fallidas_total` mayor que cero.

Estas métricas son la base de la V2.0: de ellas salen las oportunidades de optimización y los límites de la prueba de carga.

## Recorrido para comprobar que funciona

1. `docker compose up --build` y abrir la web.
2. Registrar un usuario, subir un video, esperar a que pase a "Listo", reproducirlo y borrarlo.
3. En Aspire → **Seguimientos**: debe verse la subida con las llamadas de Streaming a Usuarios y a Metadata.
4. En Prometheus: `http_peticiones_total` debe mostrar rutas de los tres APIs.

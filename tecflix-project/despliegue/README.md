# Despliegue de Tecflix V2.0 (SPEC 14 a 16 y 20)

Tres máquinas en la misma LAN, con IP fija:

| Máquina | Archivo | Qué corre |
|---|---|---|
| **A** | `nodo.compose.yml` + `nodo-a.env` | HAProxy, los tres APIs, `mongo` (prioridad 1), collector, Prometheus, Aspire |
| **B** | `nodo.compose.yml` + `nodo-b.env` | Lo mismo que A |
| **C** | `web.compose.yml` + `web.env` | La web y `mongo` (prioridad 0: vota y guarda copia, nunca es primario) |

Para probar todo en una sola máquina (desarrollo y CI): `dos-nodos-local.compose.yml` (al final).

## 1. Preparar cada máquina

1. Docker y Docker Compose v2.
2. Copiar la carpeta `despliegue/` (viene en el *GitHub Release*, SPEC 24).
3. Crear el archivo de variables a partir del ejemplo y completar las IP y `TOKEN_INTERNO`
   (el mismo en A y B; generarlo con `openssl rand -hex 32`):
   ```sh
   cp nodo-a.env.ejemplo nodo-a.env     # en A  (nodo-b.env en B, web.env en C)
   ```
4. Abrir en el firewall, para las IP de las otras máquinas:

   | Puerto | Máquinas | Para qué |
   |---|---|---|
   | 8081-8083 | A, B | HAProxy (navegador y APIs) |
   | 9081-9083 | A, B | Instancias de los APIs (solo HAProxy y replicación) |
   | 8404, 8889 | A, B | Métricas de HAProxy y del collector (Prometheus) |
   | 18888, 18889 | A, B | Aspire (interfaz y OTLP) |
   | 9090 | A, B | Prometheus |
   | 27017 | A, B, C | MongoDB |
   | 5173 | C | Web |

## 2. Arrancar (en este orden)

```sh
# C: el tercer miembro de MongoDB y la web
docker compose -f web.compose.yml --env-file web.env up -d

# B
docker compose -f nodo.compose.yml --env-file nodo-b.env up -d

# A
docker compose -f nodo.compose.yml --env-file nodo-a.env up -d

# Solo la primera vez, en A: crea el replica set (es idempotente; espera a B y C)
docker compose -f nodo.compose.yml --env-file nodo-a.env --profile iniciar run --rm iniciar-replica
```

Agregar `--build` a `up` para compilar las imágenes en la máquina en lugar de descargarlas de GHCR.

## 3. Comprobar

```sh
curl http://<ip-a>:8082/salud                       # {"estado":"ok","nodo":"A" o "B",...}
curl http://<ip-a>:8404/                            # estadísticas de HAProxy: instancias UP/DOWN
docker compose -f nodo.compose.yml --env-file nodo-a.env exec mongo mongosh --quiet --eval "rs.status().members.map(m => m.name + ' ' + m.stateStr)"
```

- Web: `http://<ip-c>:5173`
- Aspire: `http://<ip-a>:18888` o `http://<ip-b>:18888` (cada uno recibe los datos de las dos máquinas)
- Prometheus: `http://<ip-a>:9090` o `http://<ip-b>:9090`. Consultas en `docs/dashboard.md`.

## 4. Demostrar las fallas (SPEC 21)

| Prueba | Cómo | Qué se debe ver |
|---|---|---|
| Cae una instancia | `docker compose ... stop metadata-api` en A | En `:8404` la instancia de A pasa a DOWN en ~2 s; la web sigue listando |
| Cae un HAProxy | `docker compose ... stop haproxy` en A | La web y Streaming pasan al HAProxy de B (`cliente_http_failover_total` sube) |
| Cae una máquina | Desconectar el cable de A | B sigue atendiendo; MongoDB elige primario en B en ~10-12 s |
| Cae el primario de MongoDB | `docker compose ... stop mongo` en la máquina primaria | Las escrituras de Metadata esperan la elección; luego siguen |

## 5. Interruptores

Todos en el archivo `.env` de cada máquina (SPEC 22). `0` vuelve al comportamiento de la V1.0
con el mismo ejecutable, para medir antes y después:

| Variable | Optimización |
|---|---|
| `CACHE_AUTORIZACION_SEG` | O1: caché de autorización de Streaming (segundos de vigencia) |
| `CONEXIONES_PERSISTENTES` | O2: keep-alive entre APIs |
| `CACHE_BTREE_NODOS` | O3: nodos del árbol B en memoria |
| `INDICES_LISTADO_V2` | O4: índices compuestos del listado (con `0` se borran) |
| `HILOS_HTTP` y `MAXCONN_API` | O5: hilos de cada API y contrapresión de HAProxy (mismo valor) |
| `AFINIDAD_VIDEO` | O6: todos los segmentos de un video al mismo nodo |
| `COMPRIMIR_RESPUESTAS` | O7: gzip de respuestas JSON de 1 KB o más |

`MODO_ACTIVO_PASIVO` va en `0`: la replicación de Usuarios (SPEC 17) y la copia de paquetes de
Streaming (SPEC 19) ya están integradas, así que los dos nodos atienden todo (activo/activo). El
valor `1` (SPEC 15.4) queda solo para diagnosticar: Usuarios y Streaming atienden en A y B queda
de respaldo.

Después de cambiar un `.env`: `docker compose -f nodo.compose.yml --env-file nodo-a.env up -d`
(recrea solo los contenedores que cambiaron).

## 6. Todo en una sola máquina

```sh
docker compose -f dos-nodos-local.compose.yml up -d --build
```

Web en `http://localhost:5173`, HAProxy "A" en 8081-8083 y "B" en 18081-18083, Aspire en
`http://localhost:18888`, Prometheus en `http://localhost:9090`. Para simular la caída de una
máquina: `docker compose -f dos-nodos-local.compose.yml stop haproxy-a user-api-a metadata-api-a streaming-api-a mongo-a`.

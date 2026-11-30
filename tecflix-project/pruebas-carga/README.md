# Pruebas de carga (SPEC 23)

Scripts de [k6](https://grafana.com/docs/k6/) que simulan usuarios concurrentes. k6 **siempre** se
ejecuta desde una máquina distinta a A y B (la D, o la C si no hay D), para no competir por CPU con
los APIs. Los resultados se guardan en `docs/rendimiento/` (SPEC 23.7).

## 1. Instalar k6 y generar los videos

```bash
# Ubuntu/Debian (ver https://grafana.com/docs/k6/latest/set-up/install-k6/ para otros sistemas)
sudo gpg -k
sudo gpg --no-default-keyring --keyring /usr/share/keyrings/k6-archive-keyring.gpg \
    --keyserver hkp://keyserver.ubuntu.com:80 --recv-keys C5AD17C747E3415A3642D57D77C6C491D6AC1D69
echo "deb [signed-by=/usr/share/keyrings/k6-archive-keyring.gpg] https://dl.k6.io/deb stable main" \
    | sudo tee /etc/apt/sources.list.d/k6.list
sudo apt-get update && sudo apt-get install k6
# Windows: winget install k6 --source winget      macOS: brew install k6

./generar-videos.sh      # necesita ffmpeg; crea datos/sembrado-60s-720p.mp4 y datos/subida-5mb.mp4
```

## 2. Variables

| Variable | Para qué | Ejemplo |
|---|---|---|
| `URL_USUARIOS`, `URL_METADATA`, `URL_STREAMING` | URL de cada API. Con dos (separadas por comas), cada VU usa una: la carga se reparte entre A y B | `http://192.168.1.10:8081,http://192.168.1.11:8081` |
| `PERFIL` | `humo` (5 VUs, 30 s), `escalonado`, `sostenido` o `pico` (SPEC 23.4) | `escalonado` |
| `VUS` | VUs del perfil `sostenido` (80 % del límite) o de `humo` | `160` |
| `DURACION` | Duración de `humo` o `sostenido` | `10m` |
| `SIN_PAUSA` | `1` = `reproduccion.js` pide los segmentos sin esperar (estrés) | `1` |
| `SEMBRAR_USUARIOS`, `SEMBRAR_VIDEOS` | Tamaño del sembrado | `500`, `50` |
| `USUARIOS_SEMBRADOS` | Cuántos usuarios creó el sembrado (para repartirlos entre los VUs) | `500` |

Para no repetirlas en cada comando:

```bash
export URL_USUARIOS=http://192.168.1.10:8081,http://192.168.1.11:8081
export URL_METADATA=http://192.168.1.10:8082,http://192.168.1.11:8082
export URL_STREAMING=http://192.168.1.10:8083,http://192.168.1.11:8083
```

## 3. Sembrar los datos (antes de CADA serie)

Cada serie empieza con los mismos datos, para que los resultados se puedan comparar (SPEC 23.2):

```bash
# En A y en B: borrar los datos y volver a levantar
docker compose -f nodo.compose.yml --env-file nodo-a.env down -v
docker compose -f nodo.compose.yml --env-file nodo-a.env up -d
# (en A, una vez: docker compose -f nodo.compose.yml --env-file nodo-a.env --profile iniciar run --rm iniciar-replica)

# Desde D: 500 usuarios y 50 videos públicos de 60 s
k6 run sembrar.js

# Solo para la serie de O4 (índices del listado): 10 000 videos más, directo en MongoDB
docker exec -i $(docker ps -qf name=mongo) mongosh "mongodb://localhost:27017/tecflix" < sembrar-metadata.js
```

## 4. Escenarios (SPEC 23.3)

| Script | Simula | Umbrales |
|---|---|---|
| `navegacion.js` | Catálogo: login una vez; listado, detalle y cuota con pausas de 1 a 3 s | `p(95) < 500 ms`, errores < 1 % |
| `reproduccion.js` | Espectador: manifiesto y un segmento cada 4 s | segmentos `p(95) < 1000 ms`, errores < 1 % |
| `subidas.js` | Sube 5 MB, espera `listo` y borra | videos listos > 99 %, errores < 1 % |
| `cuota-concurrente.js` | 20 VUs del mismo usuario suben a la vez entre A y B | `usado ≤ cuota` y `usado = suma de los videos` |
| `mixto.js` | 70 % navegación, 25 % reproducción, 5 % subidas | los de navegación y reproducción |

`cuota-concurrente.js` necesita una cuota chica: levantar Usuarios con
`CUOTA_POR_DEFECTO_BYTES=20971520` (en `dos-nodos-local.compose.yml` ya es así).

## 5. Ejecutar una serie

Cada corrida guarda su resumen en `docs/rendimiento/<fecha>-<escenario>-<config>.json` y envía las
métricas a Prometheus para verlas junto a las del sistema (SPEC 20 y 23.5):

```bash
export K6_PROMETHEUS_RW_SERVER_URL=http://192.168.1.10:9090/api/v1/write
export K6_PROMETHEUS_RW_TREND_STATS="p(50),p(95),p(99),avg,max"
FECHA=$(date +%F)
CONFIG=C2      # V1 (tag v1.0, una máquina), C1 (V2.0 con un nodo) o C2 (V2.0 con los dos)

k6 run -e PERFIL=escalonado -o experimental-prometheus-rw \
    --summary-export ../docs/rendimiento/$FECHA-navegacion-$CONFIG.json navegacion.js
```

Las tres configuraciones de SPEC 23.5 (mismo hardware, mismos datos, mismo ejecutable):

| Config. | Cómo | URLs |
|---|---|---|
| **V1** | `git checkout v1.0` y `docker compose up -d` en A | solo las de A, puertos 8081-8083 |
| **C1** | V2.0 con B apagado y, en el HAProxy de A, los servidores `b` en `disabled` (o `docker compose stop` de los APIs de B) | solo las de A |
| **C2** | V2.0 con los dos nodos | las de A y B |

Para medir una optimización, repetir el mismo escenario con su interruptor en `0` y en `1`
(SPEC 22.1, tres repeticiones, se reporta la mediana). Los interruptores están en `nodo-a.env` y
`nodo-b.env`; después de cambiarlos: `docker compose -f nodo.compose.yml --env-file nodo-a.env up -d`.

Perfiles `sostenido` y `pico`:

```bash
k6 run -e PERFIL=sostenido -e VUS=160 -o experimental-prometheus-rw \
    --summary-export ../docs/rendimiento/$FECHA-mixto-sostenido-$CONFIG.json mixto.js
k6 run -e PERFIL=pico -o experimental-prometheus-rw \
    --summary-export ../docs/rendimiento/$FECHA-mixto-pico-$CONFIG.json mixto.js
```

## 6. Prueba de failover bajo carga (SPEC 23.6)

```bash
k6 run -e PERFIL=sostenido -e VUS=<50 % del límite de C2> -e DURACION=10m -o experimental-prometheus-rw \
    --summary-export ../docs/rendimiento/$FECHA-failover-A.json mixto.js
# minuto 3, en A:  docker compose -f nodo.compose.yml --env-file nodo-a.env stop   (o desconectar el cable)
# minuto 7, en A:  docker compose -f nodo.compose.yml --env-file nodo-a.env start
```

Repetir apagando B, y apagando solo el primario de MongoDB. En Prometheus se leen los errores de
la transición, `liderazgo_cambios_total`, `replicacion_usuarios_fallos_total`,
`reconciliacion_acciones_total` y `paquetes_replicados_total`.

## 7. En el CI

El job `carga-humo` (SPEC 24) ejecuta cada script con `PERFIL=humo` (5 VUs, 30 s) contra
`dos-nodos-local.compose.yml`. No mide rendimiento: solo comprueba que los scripts siguen
funcionando con los APIs.

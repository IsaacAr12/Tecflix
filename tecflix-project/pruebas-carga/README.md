# Pruebas de carga (SPEC 23)

Scripts de [k6](https://grafana.com/docs/k6/) para medir los límites del sistema con **un
servidor y con dos**, con usuarios concurrentes, y la prueba de failover bajo carga. k6 se
ejecuta **siempre desde una máquina distinta a A y B** (D, o C si no hay D), para no competir por
CPU con los APIs; anótelo en `docs/rendimiento/maquinas.md`.

| Archivo | Qué hace |
|---|---|
| `generar-videos.sh` | Genera con FFMPEG los videos de prueba en `videos/` (no se suben al repositorio) |
| `sembrar.js` | 500 usuarios `carga_0001`…`carga_0500` y 50 videos públicos de 60 s a 720p, ya procesados |
| `sembrar-metadata.js` | (mongosh) 10 000 documentos en MongoDB para medir el listado (O4) |
| `navegacion.js` | Catálogo: login una vez; luego listado, detalle y cuota con pausas de 1 a 3 s |
| `reproduccion.js` | Manifiesto y segmentos a ritmo real (uno cada 4 s); `SIN_PAUSA=1` para estrés |
| `subidas.js` | Sube un video de 5 MB, espera a que quede `listo` y lo borra |
| `cuota-concurrente.js` | Corrección: 20 subidas simultáneas del mismo usuario repartidas entre A y B |
| `mixto.js` | 70 % navegación, 25 % reproducción, 5 % subidas, en paralelo |
| `resumir.py` | Tabla por escalón y los tres puntos de 23.5 a partir del JSON de k6 |

## 1. Instalar

```sh
# Ubuntu/Debian (o https://grafana.com/docs/k6/latest/set-up/install-k6/)
sudo gpg -k
sudo gpg --no-default-keyring --keyring /usr/share/keyrings/k6-archive-keyring.gpg \
  --keyserver hkp://keyserver.ubuntu.com:80 --recv-keys C5AD17C747E3415A3642D57D77C6C491D6AC1D69
echo "deb [signed-by=/usr/share/keyrings/k6-archive-keyring.gpg] https://dl.k6.io/deb stable main" \
  | sudo tee /etc/apt/sources.list.d/k6.list
sudo apt-get update && sudo apt-get install k6 ffmpeg mongodb-mongosh
k6 version   # se probó con v0.54
```

## 2. Variables

Todas se pasan con `-e NOMBRE=valor`. Las URL aceptan una lista separada por comas; con dos
HAProxy (C2) cada VU usa uno, repartidos por igual (igual que dos navegadores distintos).

| Variable | Por defecto | Uso |
|---|---|---|
| `USUARIOS_URL`, `METADATA_URL`, `STREAMING_URL` | `http://localhost:808x` | HAProxy (V2) o APIs (V1) |
| `PERFIL` | `humo` | `escalonado`, `sostenido`, `pico`, `fijo` o `humo` (23.4) |
| `VUS`, `DURACION` | 80 y 10m | Para `sostenido` y `fijo` |
| `ESCALONES`, `DURACION_ESCALON` | `10,25,50,100,200,400,800` y `2m` | Para acortar el escalonado al probar |
| `CANTIDAD_USUARIOS`, `VIDEOS` | 500 y 50 | Siembra |
| `TOKEN_INTERNO` | — | Solo `cuota-concurrente.js` |

Para no repetir, defina las URL una vez (ejemplo para C2):

```sh
export A=192.168.1.10 B=192.168.1.11
export URLS="-e USUARIOS_URL=http://$A:8081,http://$B:8081 -e METADATA_URL=http://$A:8082,http://$B:8082 -e STREAMING_URL=http://$A:8083,http://$B:8083"
```

## 3. Configuraciones (23.5)

Mismo hardware, mismos datos y mismo ejecutable en las tres:

| Config. | Cómo se levanta | URL para k6 |
|---|---|---|
| **V1** | `git checkout v1.0` y `docker compose up -d` en A (una máquina, sin HAProxy) | `http://$A:8081`, `:8082`, `:8083` |
| **C1** | V2.0 en A, con B **apagado** y en `nodo-a.env` los servidores de B en `disabled` (o simplemente B detenido) | `http://$A:808x` |
| **C2** | V2.0 en A y B (`despliegue/README.md`) | las dos listas de arriba |

Antes de **cada serie**: datos vacíos y siembra nueva.

```sh
# en A y B (y C para MongoDB):  docker compose -f nodo.compose.yml --env-file nodo-a.env down -v && ... up -d
./generar-videos.sh
k6 run $URLS sembrar.js
mongosh "mongodb://$A:27017/tecflix?replicaSet=rs-tecflix" sembrar-metadata.js   # solo para O4
```

## 4. Escenarios

Guarde siempre el resumen en `docs/rendimiento/<fecha>-<escenario>-<config>.json` y envíe las
métricas a Prometheus para verlas junto a las del sistema:

```sh
F=$(date +%F)
export K6_PROMETHEUS_RW_SERVER_URL=http://$A:9090/api/v1/write
export K6_PROMETHEUS_RW_TREND_STATS="p(50),p(95),p(99),max"

# Límites (escalonado): navegación, reproducción y mixto, en V1, C1 y C2
k6 run $URLS -e PERFIL=escalonado --out experimental-prometheus-rw \
  --summary-export ../docs/rendimiento/$F-navegacion-C2.json navegacion.js
k6 run $URLS -e PERFIL=escalonado --out experimental-prometheus-rw \
  --summary-export ../docs/rendimiento/$F-reproduccion-C2.json reproduccion.js
k6 run $URLS -e PERFIL=escalonado --out experimental-prometheus-rw \
  --summary-export ../docs/rendimiento/$F-mixto-C2.json mixto.js

# Sostenido (10 min al 80 % del límite encontrado) y pico (10 -> 400 VUs en 10 s)
k6 run $URLS -e PERFIL=sostenido -e VUS=160 --summary-export ../docs/rendimiento/$F-mixto-sostenido-C2.json mixto.js
k6 run $URLS -e PERFIL=pico --summary-export ../docs/rendimiento/$F-mixto-pico-C2.json mixto.js

# Subidas (pocas VUs: cada una transcodifica un video)
k6 run $URLS -e PERFIL=sostenido -e VUS=4 -e DURACION=10m --summary-export ../docs/rendimiento/$F-subidas-C2.json subidas.js

# Corrección de la cuota (solo C2, repartida entre A y B)
k6 run $URLS -e TOKEN_INTERNO=<el de nodo-a.env> cuota-concurrente.js
```

La reproducción a ritmo real pide un segmento cada 4 s por VU: para estresar el disco y la red
use `-e SIN_PAUSA=1` (y anótelo en el nombre del archivo).

## 5. Resultados por escalón

```sh
python3 resumir.py ../docs/rendimiento/$F-navegacion-C2.json --umbral-p95-ms 500
python3 resumir.py ../docs/rendimiento/$F-reproduccion-C2.json --umbral-p95-ms 1000 --filtro tipo:segmento
```

Imprime la tabla de 23.5 (peticiones/s, p50/p95/p99, errores y 503 por escalón) y marca el
**límite de capacidad**, el **punto de degradación** y el **punto de rechazo**. Copie la tabla a
`docs/rendimiento/resultados.md` junto con la CPU y memoria de cada máquina en cada escalón
(Prometheus: `rate(process_cpu_seconds_total[1m])`, o `docker stats` durante la prueba).

## 6. Failover bajo carga (23.6)

```sh
k6 run $URLS -e PERFIL=fijo -e VUS=<50 % del límite de C2> -e DURACION=10m \
  --out experimental-prometheus-rw --summary-export ../docs/rendimiento/$F-failover-A-C2.json mixto.js
```

1. Al minuto 3, apague A por completo (`docker compose -f nodo.compose.yml stop` en A, o desconecte el cable de red).
2. Al minuto 7, enciéndala de nuevo.
3. Mida en el dashboard: errores durante la transición (`http_req_failed` de k6 en Prometheus),
   segundos hasta que la tasa de error vuelve a 0, tiempo de elección de MongoDB, tiempo hasta
   el nuevo primario de Usuarios (`liderazgo_cambios_total`, `liderazgo_es_primario`), tiempo
   de resincronización de A (`instantaneas_usuarios_total`) y videos copiados por la
   reconciliación (`reconciliacion_acciones_total{accion="copia"}`).
4. Repita apagando B, y apagando solo el contenedor del primario de MongoDB.

## 7. Humo (CI)

El job `carga-humo` del CI corre cada script con 5 VUs durante 30 s contra
`despliegue/dos-nodos-local.compose.yml`. **No** mide rendimiento (el runner de GitHub no es
representativo): solo verifica que los scripts siguen funcionando.

# Redundancia de la V2.0: cómo demostrar cada falla

Guía práctica para la revisión. Resume qué hace el sistema en cada caso de la tabla de la SPEC 21
y con qué comandos se demuestra. El detalle del diseño está en las secciones 14 a 21 del SPEC; el
análisis de los resultados va en el paper.

Los comandos usan `nodo-a.env` / `nodo-b.env` en las máquinas reales (`despliegue/README.md`). En
una sola máquina, con `dos-nodos-local.compose.yml`, los contenedores se llaman `haproxy-a`,
`user-api-a`, `metadata-api-a`, `streaming-api-a`, `mongo-a` (y lo mismo con `-b`).

## 0. Antes de empezar

```bash
# En A (o en la máquina local)
curl -s http://<ip-a>:8081/salud ; curl -s http://<ip-b>:8081/salud
# ¿Quién es el primario de Usuarios? (200 = primario, 503 = réplica)
curl -s -o /dev/null -w '%{http_code}\n' http://<ip-a>:9081/salud/escritura
curl -s -o /dev/null -w '%{http_code}\n' http://<ip-b>:9081/salud/escritura
# Estado del replica set
docker exec -it $(docker ps -qf name=mongo) mongosh --quiet --eval 'rs.status().members.map(m => m.name + " " + m.stateStr)'
```

Tener abiertos: la web (con un video reproduciéndose), las estadísticas de HAProxy
(`http://<ip-a>:8404/`) y Prometheus con las consultas de `docs/dashboard.md` (sección "Liderazgo
y replicación").

## 1. Cae la máquina A completa

| Paso | Comando | Qué se ve |
|---|---|---|
| Apagar A | en A: `docker compose -f nodo.compose.yml --env-file nodo-a.env stop` (o desconectar el cable) | HAProxy de B marca los servidores `a` como `DOWN` en ~2 s |
| Reproducir | seguir mirando el video | Shaka cambia al HAProxy de B (SPEC 15.3); el video sigue |
| Navegar | recargar la lista | La web usa la URL de B; la lista carga |
| Escribir | registrar un usuario o subir un video | Si A era primario de Usuarios, las escrituras se rechazan unos 10 a 12 s (vence el lease) y luego funcionan con B como primario (`liderazgo_epoca` sube en 1). Metadata espera la elección de MongoDB si `mongo-a` era el primario |
| Volver A | en A: `... up -d` | `user-api` de A se resincroniza con una instantánea (log "Resincronizado con B"); la reconciliación copia los videos que se subieron mientras tanto (`reconciliacion_acciones_total{accion="copia"}`) |

Comprobar al final: el usuario registrado durante la caída inicia sesión en A
(`curl http://<ip-a>:9081/usuarios/login ...`) y los videos nuevos tienen `nodos: ["B","A"]`
(`GET /videos/{id}` con `X-Token-Interno`).

## 2. Cae la máquina B completa

Igual que el caso 1, apagando B. Si B era la réplica, las escrituras de Usuarios no se detienen:
A la saca de `al_dia` en la primera escritura (`replicacion_usuarios_fallos_total` sube en 1).

## 3. Cae la máquina C

```bash
# en C
docker compose -f web.compose.yml --env-file web.env stop
```

La web deja de cargar (fuera del alcance: el enunciado excluye la web). Los APIs siguen: `mongo-a`
y `mongo-b` son mayoría. Recuperación manual: levantar `web-app` en A o B con la misma imagen.

## 4. Cae un HAProxy

```bash
# en A
docker compose -f nodo.compose.yml --env-file nodo-a.env stop haproxy
```

Nada visible para el usuario: el navegador y `ClienteHttpInterno` reintentan con el HAProxy de B
(`cliente_http_failover_total` sube). Volver: `... start haproxy`.

## 5. Cae una instancia de un API

```bash
docker compose -f nodo.compose.yml --env-file nodo-a.env stop metadata-api
```

Los dos HAProxy la sacan de servicio en ~2 s (`haproxy_server_status`); las peticiones siguientes
van a la de B. Con `user-api`: si era la primaria, B toma el liderazgo cuando vence el lease.

## 6. Cae el primario de MongoDB

```bash
# en la máquina del primario (ver rs.status() del paso 0)
docker compose -f nodo.compose.yml --env-file nodo-a.env stop mongo
```

Los otros dos eligen un primario nuevo en ~10 a 12 s. Mientras tanto, las escrituras de Metadata
responden 502 y la renovación del lease de Usuarios espera; las lecturas y la reproducción siguen.

## 7. Se corta la red entre A y B (MongoDB alcanzable desde ambos)

Difícil de provocar sin tocar la red; en Linux, en A:

```bash
sudo iptables -A INPUT -s <ip-b> -p tcp --dport 9081 -j DROP   # A deja de recibir replicaciones de B
# ... probar ...
sudo iptables -D INPUT -s <ip-b> -p tcp --dport 9081 -j DROP
```

El primario saca a la réplica de `al_dia` y sigue escribiendo; al volver la red, la réplica se
resincroniza.

## 8. Disco lleno en un nodo de Streaming

`/salud` de Streaming responde 503 (almacenamiento no disponible) y HAProxy deja de enviarle
tráfico. Recuperación manual: liberar espacio en `DIR_VIDEOS`.

## 9. Prueba de corrección de la cuota con dos nodos

```bash
cd pruebas-carga
k6 run -e URL_STREAMING=http://<ip-a>:8083,http://<ip-b>:8083 cuota-concurrente.js
```

20 subidas simultáneas del mismo usuario, repartidas entre A y B, con la cuota casi llena: al
final `usado <= cuota` y `usado = suma de los videos` (la reserva es atómica porque solo el
primario de Usuarios escribe, SPEC 17).

## 10. Comparar con el modo activo/pasivo

`MODO_ACTIVO_PASIVO=1` en los dos `.env` (y `up -d`) hace que Usuarios y Streaming atiendan solo
en A, con B de respaldo (SPEC 15.4). Sirve para comparar en la prueba de carga; el valor normal es `0`.

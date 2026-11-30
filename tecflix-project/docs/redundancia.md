# Redundancia de Tecflix V2.0 (SPEC 14 a 21)

Guía para entender y **demostrar** cómo se eliminó cada punto único de falla. Todos los
miembros del equipo deben poder explicarla en la defensa (lo exige el enunciado).

## 1. Qué corre en cada máquina

| Máquina | Contenedores | Por qué |
|---|---|---|
| A y B (iguales) | HAProxy, `user-api`, `metadata-api`, `streaming-api`, `mongo`, collector, Prometheus, Aspire | Cada API tiene una instancia en cada máquina |
| C | `web-app` y `mongo` con prioridad 0 | Tercer votante de MongoDB: con dos, si uno cae no hay mayoría |

El enunciado excluye la web de la redundancia; aun así, si C cae, A y B siguen siendo mayoría en
MongoDB y la web se puede levantar en A o B con la misma imagen.

## 2. Cómo llega una petición

1. El navegador conoce **los dos** HAProxy (`URL_API_* = "http://A:808x,http://B:808x"`). Si uno no
   responde, repite la petición en el otro (`web-app/src/api/failover.ts`, SPEC 15.3). Shaka Player
   recibe las dos URL de cada segmento y prueba la otra si una falla.
2. Cada HAProxy reparte entre **las dos** instancias de cada API y las saca del balanceo si su
   `/salud` falla 2 veces seguidas (unos 2 s). Las escrituras de Usuarios van solo a la instancia
   cuyo `/salud/escritura` responde 200 (el primario).
3. Las llamadas entre APIs (`ClienteHttpInterno`) también conocen los dos HAProxy: primero el local
   y, si no responde, el del par.

## 3. Cada componente

### MongoDB (Metadata y el liderazgo de Usuarios)
Replica set `rs-tecflix` con tres miembros con datos (A, B y C). Escrituras con `w: "majority"`:
una escritura confirmada está en al menos dos máquinas y no se pierde en una elección. Si cae el
primario, los otros dos eligen uno nuevo en unos 10 a 12 s.

### API de Metadata
No guarda estado propio: las dos instancias leen y escriben el mismo replica set. Basta con
HAProxy y el failover de los clientes.

### API de Usuarios (lo más delicado)
Los usuarios se guardan en `usuarios.dat` + árbol B en disco (lo exige el enunciado), así que hay
**dos copias** de esos archivos y hay que mantenerlas iguales sin que escriban dos a la vez.

- **Un solo primario.** Un documento en MongoDB (`liderazgo`) dice quién es el líder, con un
  *lease* de 10 s que el primario renueva cada 2 s (`GestorLiderazgo`). Si el primario cae, su
  lease vence y la réplica lo toma con la **época** + 1 (el *fencing token*).
- **Auto-fencing.** Antes de cada escritura, el primario comprueba que su última renovación
  exitosa *empezó* hace menos de 6 s. MongoDB cuenta los 10 s desde que la *recibe*, así que nunca
  hay dos primarios con lease válido a la vez, aunque los relojes de A y B difieran.
- **Replicación síncrona.** Cada escritura se aplica en el primario y se envía (el registro
  binario de 176 bytes) a la réplica antes de responder al cliente (`Replicador`). Si la réplica
  no confirma, sale de `al_dia` en MongoDB **antes** de responder. Solo un nodo en `al_dia` puede
  ser líder, así que un cambio de líder nunca pierde una escritura confirmada.
- **Resincronización.** Un nodo que arranca, que deja de ser primario o que ve un salto en la
  secuencia pide una **instantánea** completa del primario (`usuarios.dat` en base64), la escribe
  en `usuarios.dat.nuevo`, la renombra (operación atómica) y reconstruye su propio índice. Luego
  confirma y el primario le envía lo escrito después y lo vuelve a poner en `al_dia`.
- **Cuota sin dobles cuentas.** Streaming envía `X-Id-Operacion` en cada reserva o liberación y
  reintenta con el mismo id; el primario guarda `id → respuesta` 10 minutos y esa tabla viaja con
  las replicaciones y en la instantánea.

### API de Streaming
Cada máquina tiene su propio disco, así que los paquetes DASH se **copian** entre nodos:
1. El nodo que transcodificó marca el video `listo` con `agregar_nodo = A` y avisa al par.
2. El par descarga el paquete en `.replicando/{id}/`, verifica cada tamaño, lo renombra a `{id}/`
   (nunca se sirve un paquete a medias) y se agrega a `nodos` en Metadata (`ReplicadorPaquetes`).
3. Si alguien pide un segmento a un nodo que todavía no terminó la copia, ese nodo lo lee del par.
4. Cada 60 s, la **reconciliación** (`Reconciliador`) copia lo que falte, borra carpetas cuyo video
   ya no existe, cierra las transcodificaciones de un nodo que murió (sin latido hace 5 min: pasa a
   `error` con un PATCH condicional y libera la cuota una sola vez) y limpia temporales.

### Telemetría
Cada collector envía a los **dos** Aspire, y cada Prometheus lee los dos collectors y los dos
HAProxy: si cae una máquina, el dashboard de la otra sigue funcionando.

## 4. Cómo demostrar cada falla

Con el sistema en uso (la web abierta, un video reproduciéndose) y el dashboard a la vista:

| Se apaga | Comando | Qué mostrar | Métricas |
|---|---|---|---|
| Máquina A completa | en A: `docker compose -f nodo.compose.yml stop` (o desconectar el cable) | La web sigue (cambia al HAProxy de B); la reproducción no se corta; tras ~12 s se puede registrar un usuario y subir | `haproxy_server_status`, `liderazgo_es_primario`, `cliente_http_failover_total` |
| A vuelve | en A: `docker compose -f nodo.compose.yml start` | A se resincroniza y copia los videos subidos mientras estaba caída | `instantaneas_usuarios_total`, `reconciliacion_acciones_total{accion="copia"}` |
| El primario de Usuarios | `docker compose stop user-api` en la máquina primaria (`GET /salud` dice `"rol"`) | Las lecturas siguen; las escrituras vuelven a los ~12 s | `liderazgo_cambios_total`, `liderazgo_epoca` |
| Un HAProxy | `docker compose stop haproxy` | Nada visible: el navegador repite en el otro | `cliente_http_failover_total` |
| El primario de MongoDB | `docker compose stop mongo` en esa máquina | Metadata responde de nuevo tras la elección (~12 s) | `mongo_consulta_duracion_ms` |
| La red entre A y B | `sudo iptables -A INPUT -s <ip-par> -p tcp --dport 9081 -j DROP` (y quitarla con `-D`) | Las escrituras siguen; la réplica sale de `al_dia` y vuelve al restaurar la red | `replicacion_usuarios_fallos_total` |
| Máquina C | `docker compose -f web.compose.yml stop` | Los APIs siguen (A y B son mayoría); la web se levanta en A o B | — |

La tabla completa de modos de falla está en la sección 21 del SPEC; los tiempos medidos bajo
carga van en `docs/rendimiento/resultados.md` (sección 23.6).

## 5. Dónde está el código

| Tema | Archivos |
|---|---|
| Liderazgo y replicación de Usuarios | `user-api/src/gestor_liderazgo.cpp`, `replicador.cpp`, `almacen_liderazgo_mongo.cpp`, `tabla_operaciones.cpp`, `cliente_par.cpp` |
| Copia de paquetes y reconciliación | `streaming-api/src/replicador_paquetes.cpp`, `reconciliador.cpp`, `cliente_par_streaming.cpp` |
| Campos de nodos y latidos | `metadata-api/src/servicio_metadata.cpp`, `repositorio_mongo.cpp` |
| Failover en los clientes | `common/src/cliente_http_interno.cpp`, `web-app/src/api/failover.ts` |
| HAProxy y despliegue | `despliegue/haproxy/haproxy.cfg`, `despliegue/nodo.compose.yml`, `despliegue/README.md` |
| Pruebas | `user-api/tests/test_replicacion_dos_nodos.cpp`, `test_replicador.cpp`, `test_gestor_liderazgo.cpp`, `streaming-api/tests/test_replicacion_paquetes.cpp`, `test_reconciliador.cpp`, `pruebas-funcionales/pruebas/failover.spec.ts` |

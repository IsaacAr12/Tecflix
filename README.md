# Tecflix

# Cómo correr Tecflix V2.0 en varias máquinas

Guía paso a paso para levantar la V2.0 (redundancia, SPEC 14 a 21) en tres máquinas con Windows,
Docker Desktop y Radmin VPN. El detalle técnico de cada archivo está en
[`tecflix-project/despliegue/README.md`](tecflix-project/despliegue/README.md).

> Para probar todo en **una sola máquina** (desarrollo), ver la sección 11.

## Índice

1. [Qué corre en cada máquina](#1-qué-corre-en-cada-máquina)
2. [Requisitos](#2-requisitos)
3. [Preparar cada máquina](#3-preparar-cada-máquina)
4. [Generar el token interno](#4-generar-el-token-interno)
5. [Crear los archivos `.env`](#5-crear-los-archivos-env)
6. [Arrancar](#6-arrancar)
7. [Comprobar que funciona](#7-comprobar-que-funciona)
8. [Apagar y volver a prender](#8-apagar-y-volver-a-prender)
9. [Si cambian las IP](#9-si-cambian-las-ip)
10. [Problemas comunes](#10-problemas-comunes)
11. [Todo en una sola máquina](#11-todo-en-una-sola-máquina)
12. [Demostrar las caídas y pruebas de carga](#12-demostrar-las-caídas-y-pruebas-de-carga)

---

## 1. Qué corre en cada máquina

| Máquina | Rol | Contenedores | Archivo |
|---|---|---|---|
| **A** | Nodo de APIs | HAProxy, Usuarios, Metadata, Streaming, MongoDB (prioridad 1), collector, Prometheus, Aspire | `nodo-a.env` |
| **B** | Nodo de APIs (igual que A) | Los mismos que A | `nodo-b.env` |
| **C** | Apoyo | La web y un MongoDB que vota y guarda copia, pero nunca es primario | `web.env` |
| **D** (opcional) | Generador de carga | k6 (no corre contenedores de Tecflix) | — |

Con tres MongoDB, si cae cualquier máquina quedan dos, que siguen siendo mayoría. Si cae A o B, el
sistema sigue funcionando; si cae C, los APIs siguen pero la web no carga.


| Máquina | Nombre del equipo | IP |
|---|---|---|
| A | | |
| B | | |
| C | | |
| D | | |

---

## 2. Requisitos

En **A, B y C**:

- Windows 10 u 11 con **virtualización activada** (Administrador de tareas → Rendimiento → CPU →
  "Virtualización: Habilitado").
- **8 GB de RAM o más** en A y B (corren muchos contenedores).
- **Docker Desktop**, **Git** y **Radmin VPN** (o estar todas en la misma red física).

Las tres máquinas tienen que verse entre sí. Con Radmin, todas deben estar unidas a la **misma red**
y en verde. En cada laptop: **Configuración → Sistema → Energía → Suspender: Nunca** (con la
corriente conectada). Una laptop que se suspende, para el sistema, es una máquina caída.

---

## 3. Preparar cada máquina

Hacer esto en **A, B y C**.

### 3.1 Instalar Docker Desktop

En **PowerShell como administrador** (Inicio → "PowerShell" → clic derecho → Ejecutar como administrador):

```powershell
wsl --install
Enable-WindowsOptionalFeature -Online -FeatureName VirtualMachinePlatform -All -NoRestart
Enable-WindowsOptionalFeature -Online -FeatureName Microsoft-Windows-Subsystem-Linux -All -NoRestart
winget install -e --id Docker.DockerDesktop
winget install -e --id Git.Git
```

**Reiniciar Windows.** Después, en PowerShell como administrador: `wsl --update`.

Abrir **Docker Desktop**, saltar el inicio de sesión (**Skip**) y esperar a que abajo a la izquierda
diga **Engine running**. En Settings → General, activar **Start Docker Desktop when you sign in**.

Comprobar en PowerShell normal:

```powershell
docker version          # debe mostrar la sección "Server"
docker compose version
```

### 3.2 Clonar el repositorio

En PowerShell normal:

```powershell
cd $HOME
git clone https://github.com/IsaacAr12/Tecflix.git
cd Tecflix\tecflix-project\despliegue
```

Si ya estaba clonado: `cd $HOME\Tecflix`, `git pull` y `cd tecflix-project\despliegue`.

**Todos los comandos de esta guía se ejecutan dentro de esa carpeta** (`despliegue`).

### 3.3 Abrir el firewall

En PowerShell **como administrador**:

```powershell
# En A y B
New-NetFirewallRule -DisplayName "Tecflix" -Direction Inbound -Protocol TCP -LocalPort 8081-8083,9081-9083,8404,8889,18888,18889,9090,27017 -Action Allow

# En C
New-NetFirewallRule -DisplayName "Tecflix" -Direction Inbound -Protocol TCP -LocalPort 27017,5173 -Action Allow
```

### 3.4 Comprobar la conexión

Desde A: `ping <IP de B>` y `ping <IP de C>`. Los dos tienen que responder.

Para saber la IP de cada máquina: en Radmin aparece arriba, junto al nombre del equipo, o con
`ipconfig | findstr 26.` Revisen bien cuál es cuál: **confundir las IP de dos máquinas es el error
más común** (sección 10).

---

## 4. Generar el token interno

Una sola vez, en cualquier máquina (PowerShell):

```powershell
-join (1..32 | % { '{0:x}' -f (Get-Random -Maximum 16) })
```

El resultado va **igual** en `nodo-a.env` y en `nodo-b.env`. A y B lo usan para reconocerse entre
ellas; si no coincide, se rechazan. C no lo necesita.

**No subir el token ni los `.env` a GitHub** (el `.gitignore` ya los excluye). Guarden una copia en
un chat privado del grupo.

---

## 5. Crear los archivos `.env`

### En A

```powershell
copy nodo-a.env.ejemplo nodo-a.env
notepad nodo-a.env
```

Cambiar solo estas líneas y guardar (Ctrl+S):

```ini
NODO_ID=A
IP_NODO_A=<IP de A>
IP_NODO_B=<IP de B>
IP_NODO_C=<IP de C>
IP_PAR=<IP de B>
ORIGEN_APP_WEB=http://<IP de C>:5173
TOKEN_INTERNO=<token>
```

### En B

```powershell
copy nodo-b.env.ejemplo nodo-b.env
notepad nodo-b.env
```

```ini
NODO_ID=B
IP_NODO_A=<IP de A>
IP_NODO_B=<IP de B>
IP_NODO_C=<IP de C>
IP_PAR=<IP de A>
ORIGEN_APP_WEB=http://<IP de C>:5173
TOKEN_INTERNO=<el mismo token>
```

Lo único distinto entre A y B es `NODO_ID` e `IP_PAR` (el par de A es B y el de B es A).

### En C

```powershell
copy web.env.ejemplo web.env
notepad web.env
```

```ini
IP_NODO_A=<IP de A>
IP_NODO_B=<IP de B>
REGISTRO=ghcr.io/isaacar12
VERSION=latest
```

### Revisar

En cada máquina: `type nodo-a.env` (o `nodo-b.env`, `web.env`). Cuidado con:

- `ORIGEN_APP_WEB` **sin** `/` al final (con la barra, el navegador bloquea las respuestas por CORS).
- El mismo token en A y B.
- Las letras raras en los comentarios (`mÃ¡quina`) son solo cómo PowerShell muestra las tildes; no importan.

El resto de las líneas (interruptores de las optimizaciones, `MODO_ACTIVO_PASIVO=0`) se dejan como vienen.

---

## 6. Arrancar

En este orden, cada comando en su máquina y dentro de la carpeta `despliegue`. La primera vez
tarda porque descarga las imágenes de GitHub (GHCR).

```powershell
# 1. En C
docker compose -f web.compose.yml --env-file web.env up -d

# 2. En B
docker compose -f nodo.compose.yml --env-file nodo-b.env up -d

# 3. En A
docker compose -f nodo.compose.yml --env-file nodo-a.env up -d
```

Revisar en cada máquina que todos los contenedores estén **Up**:

```powershell
docker compose -f nodo.compose.yml --env-file nodo-a.env ps     # en A (en B con nodo-b.env)
docker compose -f web.compose.yml --env-file web.env ps         # en C
```

En `haproxy` la columna PORTS tiene que mostrar `0.0.0.0:8081-8083->...`. Si no, ver la sección 10.

### Crear el replica set de MongoDB (solo la primera vez, solo en A)

Con las tres máquinas arriba:

```powershell
docker compose -f nodo.compose.yml --env-file nodo-a.env --profile iniciar run --rm iniciar-replica
```

Tarda hasta 2 minutos. Al final tiene que mostrar las tres IP, una como `PRIMARY` y dos como
`SECONDARY`:

```
<IP de A>:27017  PRIMARY
<IP de B>:27017  SECONDARY
<IP de C>:27017  SECONDARY
```

Hasta este paso es normal que Usuarios y Metadata muestren errores o `/salud` responda "degradado":
no había MongoDB primario.

---

## 7. Comprobar que funciona

Desde el navegador de cualquier máquina:

| Qué | URL | Qué se debe ver |
|---|---|---|
| Salud de A | `http://<IP de A>:8081/salud` (y `:8082`, `:8083`) | `"estado":"ok"` |
| Salud de B | `http://<IP de B>:8081/salud` (y `:8082`, `:8083`) | `"estado":"ok"` |
| HAProxy | `http://<IP de A>:8404/` | Los servidores `a` y `b` en verde |
| La web | `http://<IP de C>:5173` | Registrarse, subir un video, esperar "Listo" y reproducirlo |
| Aspire (dashboard) | `http://<IP de A>:18888` | Traces y métricas de las dos máquinas |
| Prometheus | `http://<IP de A>:9090` | Consultas de `tecflix-project/docs/dashboard.md` |

En HAProxy, la tabla **`usuarios_escritura`** tiene **un solo servidor en verde**: es el primario
de Usuarios, el único que escribe. El otro en rojo (`L7STS/503`) es la réplica. Es lo correcto.

---

## 8. Apagar y volver a prender

Los datos (usuarios, videos y el replica set) se conservan.

**Apagar** (en cualquier orden):

```powershell
docker compose -f nodo.compose.yml --env-file nodo-a.env stop    # A
docker compose -f nodo.compose.yml --env-file nodo-b.env stop    # B
docker compose -f web.compose.yml --env-file web.env stop        # C
```

**Prender:** abrir Docker Desktop y conectar Radmin en las tres máquinas, y luego en este orden:

```powershell
docker compose -f web.compose.yml --env-file web.env start       # C
docker compose -f nodo.compose.yml --env-file nodo-b.env start   # B
docker compose -f nodo.compose.yml --env-file nodo-a.env start   # A
```

Esperar 1 o 2 minutos y revisar `http://<IP de A>:8404/`.

**Borrar todo y empezar de cero** (se pierden usuarios, videos y el replica set): cambiar `stop`
por `down -v` y, después de volver a arrancar, repetir el `iniciar-replica` de la sección 6.

---

## 9. Si cambian las IP

Pasa si cambian de red de Radmin o se reúnen en otra red física.

1. Editar los tres `.env` con las IP nuevas (sección 5).
2. Volver a crear los contenedores, en orden C, B, A, con `up -d` (sección 6).
3. Actualizar el replica set con las IP nuevas, **solo en A** (una sola línea; reemplazar las tres IP):

   ```powershell
   docker compose -f nodo.compose.yml --env-file nodo-a.env exec mongo mongosh --quiet --eval "cfg=rs.conf(); cfg.members[0].host='IP_NUEVA_A:27017'; cfg.members[1].host='IP_NUEVA_B:27017'; cfg.members[2].host='IP_NUEVA_C:27017'; rs.reconfig(cfg,{force:true})"
   ```

4. Esperar unos 20 segundos y comprobar:

   ```powershell
   docker compose -f nodo.compose.yml --env-file nodo-a.env exec mongo mongosh --quiet --eval "rs.status().members.map(m => m.name + ' ' + m.stateStr)"
   ```

El `iniciar-replica` **no** sirve para esto: si el replica set ya existe, no cambia nada.

---

## 10. Problemas comunes

| Síntoma | Causa | Solución |
|---|---|---|
| Docker Desktop: *"Virtual Machine Platform is not enabled"* | Falta una función de Windows | Los dos `Enable-WindowsOptionalFeature` de la sección 3.1 y **reiniciar Windows** |
| `failed to connect to the docker API at npipe:...` | Docker Desktop no está abierto | Abrirlo y esperar **Engine running** |
| `Bind for 0.0.0.0:8081 failed: port is already allocated` | Sigue corriendo la versión de una sola máquina (`tecflix-local`) u otro programa usa el puerto | `docker compose -p tecflix-local down` y volver a hacer `up -d`. Si no, `netstat -ano \| findstr :8081` para ver el proceso |
| En `ps`, `haproxy` muestra `8081-8083/tcp` sin `0.0.0.0:` | El contenedor se creó cuando el puerto estaba ocupado y quedó sin puertos | `docker compose -f nodo.compose.yml --env-file nodo-a.env up -d --force-recreate haproxy` |
| `iniciar-replica` repite *"This node, <IP>:27017 ... is not electable"* | Las IP están cruzadas en los `.env` (por ejemplo, la de A y la de C al revés) | Ctrl+C, revisar la IP real de cada máquina en Radmin, corregir los tres `.env`, `up -d` en C, B, A y repetir `iniciar-replica` |
| `iniciar-replica` repite *"Esperando a los otros miembros"* hasta fallar | A no llega a B o a C | `ping` desde A; revisar Radmin, el firewall (3.3) y que B y C estén arriba |
| En HAProxy, **todos** los servidores `b` en rojo con `L4TOUT` | B está apagada, suspendida, sin Radmin o con los contenedores detenidos | Revisar la máquina B y `docker compose ... ps` en ella |
| La web carga pero falla al usar B (errores de CORS en la consola del navegador) | `ORIGEN_APP_WEB` distinto de la URL de la web (por ejemplo, con `/` al final) | Corregirlo en `nodo-a.env` y `nodo-b.env` y `up -d` |
| Usuarios responde `503 NO_ES_PRIMARIO` por unos segundos | Se está eligiendo un nuevo primario (hasta ~12 s después de una caída) | Esperar; HAProxy reintenta solo |
| Errores raros de red solo con algunas máquinas | La conexión de Radmin está en **Relay** | En Radmin, hacer ping a cada compañero; preferir conexión directa o la misma red física |

Para ver los logs de un servicio: `docker compose -f nodo.compose.yml --env-file nodo-a.env logs --tail 50 <servicio>`
(`haproxy`, `user-api`, `metadata-api`, `streaming-api`, `mongo`).

---

## 11. Todo en una sola máquina

Para desarrollo o para probar sin las otras máquinas, `dos-nodos-local.compose.yml` simula A y B
en un solo equipo (dos HAProxy, dos instancias de cada API y tres MongoDB):

```powershell
cd $HOME\Tecflix\tecflix-project\despliegue
docker compose -f dos-nodos-local.compose.yml up -d --build
```

- Web: <http://localhost:5173> · HAProxy "A": `localhost:8081-8083` · HAProxy "B": `localhost:18081-18083` · Aspire: <http://localhost:18888>
- Para simular la caída de una máquina: `docker compose -f dos-nodos-local.compose.yml stop haproxy-a user-api-a metadata-api-a streaming-api-a mongo-a`
- Para detenerla: `docker compose -p tecflix-local down`. **Hacerlo antes de usar `nodo.compose.yml`**: los dos usan los mismos puertos.

La versión V1.0 (una máquina, sin redundancia) sigue en `tecflix-project/docker-compose.yml`
(ver el [README](README.md)).

---

## 12. Demostrar las caídas y pruebas de carga

- **Caídas** (para la revisión): [`tecflix-project/docs/redundancia.md`](tecflix-project/docs/redundancia.md).
  Ejemplo rápido: en `http://<IP de A>:8404/` ver cuál servidor está en verde en `usuarios_escritura`,
  detener su `user-api` (`docker compose ... stop user-api` en esa máquina) y, en unos 10 a 15 s,
  el otro pasa a verde y la web sigue registrando usuarios. Volverlo a levantar con `start user-api`.
- **Pruebas de carga** (desde la máquina D): [`tecflix-project/pruebas-carga/README.md`](tecflix-project/pruebas-carga/README.md).
  Los resultados van en `tecflix-project/docs/rendimiento/`.

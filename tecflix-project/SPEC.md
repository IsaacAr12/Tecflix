# Documento de Especificaciones: Sistema Tecflix (V1.0 y V2.0)

> Las secciones 1 a 12 describen la V1.0 (tag `v1.0`). Las secciones 13 a 26 describen la V2.0 (rama `v2`, tag `v2.0`). Cuando una sección de la V2.0 cambia algo de la V1.0, lo dice explícitamente; si no dice nada, la regla de la V1.0 sigue vigente.

## 1. Descripción General del Sistema
Tecflix es una plataforma distribuida de streaming de video compuesta por una aplicación web en ReactJS y tres microservicios independientes escritos en C++. El diseño debe contemplar la orientación a objetos, modularidad, preparación para redundancia en fases futuras, instrumentación con OpenTelemetry y una cobertura mínima de pruebas del 90%.

## 2. Especificaciones de los Componentes (V1.0)

### A. API de Usuarios (C++)
- **Tipo:** REST API en C++.
- **Almacenamiento de Datos:** Archivos en formato binario estructurado en disco (`usuarios.dat` e `indice.idx`).
- **Estructura de Datos Obligatoria:** Implementación de un Árbol B en disco de orden M=5 dentro del espacio de nombres `tecflix` para optimizar el rendimiento de las búsquedas por ID de usuario.
- **Detalle:** ver sección 11 (registro, endpoints, unicidad, contraseñas, concurrencia) y sección 6.9 (cuota).

### B. API de Metadata (C++)
- **Tipo:** REST API en C++.
- **Almacenamiento de Datos:** Integración con base de datos MongoDB para gestionar la información de los catálogos.
- **Detalle:** ver sección 7.

### C. API de Streaming (C++)
- **Tipo:** REST API en C++ integrado con FFMPEG para transcodificación y segmentación de video en bloques multimedia.
- **Detalle:** ver sección 8.

## 3. Diseño Detallado del Índice (Árbol B en Disco)
Para garantizar el rendimiento óptimo exigido por la cátedra, el índice estructurado del API de Usuarios no utilizará punteros tradicionales en memoria RAM, sino desplazamientos de bytes fijos (`uint64_t`) para navegar por las páginas del archivo binario.

### 3.1 Estructura del Nodo (`NodoBTree`)
- **Parámetros de Capacidad:** Orden $ORDEN\_M = 5$. Máximo de claves permitidas por nodo = 4 (`MAX_CLAVES`).
- **Componentes Fijos:**
  - `numClaves`: `uint32_t` que almacena la cantidad actual de claves activas en el nodo.
  - `elementos`: Contenedor estático `std::array<ParClaveValor, MAX_CLAVES>` para los pares compuestos de datos.
  - `hijos`: Contenedor estático `std::array<uint64_t, ORDEN_M>` que almacena las posiciones en bytes (`Offsets`) de los nodos hijos en el archivo.

### 3.2 Estructura de Asociación (`ParClaveValor`)
- `id_usuario`: `uint32_t` (Clave primaria del usuario).
- `byte_offset`: `uint64_t` (Posición física real del registro completo del usuario dentro del archivo secuencial por bloques `usuarios.dat`).

### 3.3 Gestión y Persistencia de Archivos
- El archivo binario de índices maneja la persistencia directa mediante bloques de memoria del mismo tamaño mapeados con `reinterpret_cast<char*>(&nodo)`.
- El archivo de índices empieza con una cabecera de 8 bytes que guarda la posición de la raíz (`uint64_t`). Los nodos se escriben a partir del byte 8, por lo que la posición `0` significa "sin nodo" (hijo nulo o árbol vacío). Si el archivo no existe, se crea con la cabecera y un nodo raíz vacío en el byte 8.

## 4. Lógica Algorítmica y Control del Flujo en Disco

### 4.1 Navegación y Búsqueda en Disco
- La función de búsqueda lee recursivamente el nodo desde la posición en bytes actual.
- Realiza un escaneo lineal interno en el arreglo estático de `elementos`. Si halla el ID, retorna éxito devolviendo el `byte_offset` correspondiente; de lo contrario, extrae la posición en bytes del hijo correspondiente para saltar físicamente a ese bloque en el disco mediante `seekg()`.

### 4.2 Restricción Crítica de Inserción y Escritura (Algoritmo Split)
- Cuando un nodo alcanza su capacidad máxima (`MAX_CLAVES = 4`), se activa la función de división (`dividirNodo`).
- **Garantía de No Sobrescritura:** Para evitar que la obtención de posiciones de escritura destruya o pise bloques de datos previos, es un requisito obligatorio desplazar el cabezal de forma explícita al final del archivo mediante `archivoIndice.seekp(0, std::ios::end);` inmediatamente antes de calcular la dirección del nuevo nodo.
- El nodo original se divide a la mitad, las claves restantes se vuelcan en un nodo nuevo al final del archivo, y la clave del medio es promovida al nodo padre actualizando sus posiciones binarias correspondientes utilizando manipulación de bloques de tamaño fijo.
- **Persistencia Exacta de Nodos:** Queda estrictamente prohibido el cálculo relativo o matemático de posiciones de hijos basándose en el offset del padre. Cada operación de escritura sobre páginas existentes (`escribirNodo`) debe realizarse utilizando de forma explícita el desplazamiento absoluto en bytes (`uint64_t`) capturado durante su lectura original en disco.
- **Verificación de Hojas Estáticas:** Para determinar si un nodo en proceso de división debe transferir enlaces de hijos hacia la página nueva, queda estrictamente prohibido el uso del método `.empty()` sobre contenedores `std::array`. El estado estructural se valida inspeccionando si el offset del primer hijo apunta a una dirección no nula (`hijos[0] != 0`).

### 4.3 Decisiones de Implementación del Índice
- **Resultado de la búsqueda:** `buscar` devuelve `std::optional<uint64_t>`. No se usa `0` como "no encontrado", porque `0` ya significa "sin nodo" en el archivo de índices (sección 3.3).
- **Inserción proactiva:** al bajar desde la raíz, todo nodo lleno (4 claves) se divide **antes** de entrar en él, así nunca hay que volver hacia arriba. La división deja `2` claves en el nodo original, promueve la clave del medio (la tercera) y pasa la última clave (`1`) al nodo nuevo, con sus hijos `hijos[3]` e `hijos[4]`.
  - Como `MAX_CLAVES` es par, el nodo nuevo queda con 1 clave, por debajo de la ocupación mínima teórica de un árbol de orden 5 (2 claves). Es aceptable porque el índice **no borra claves** (la eliminación de usuarios es lógica, sección 11.4): la ocupación mínima solo importa al borrar. Lo que sí se garantiza y se prueba:
    1. las claves de cada nodo están en orden estricto;
    2. un nodo interno con `n` claves tiene `n + 1` hijos no nulos, y una hoja tiene todos sus hijos en `0`;
    3. todas las hojas están a la misma profundidad;
    4. cada clave de un subárbol queda dentro del rango que fijan las claves del padre;
    5. ningún nodo supera `MAX_CLAVES`.
- **Claves repetidas:** `insertar` devuelve `false` y no modifica el archivo si el id ya existe.
- **Relleno a cero:** todo `NodoBTree` se pone en ceros (`std::memset`) antes de llenarlo, porque `ParClaveValor` tiene 4 bytes de relleno y si no se escribirían bytes sin inicializar. El tamaño del nodo (112 bytes) se verifica con `static_assert`.
- **Persistencia de la raíz:** la cabecera de 8 bytes se escribe cada vez que la raíz cambia (no solo en el destructor), y cada inserción termina con `flush()`.
- **Errores de disco:** si una lectura o escritura falla (`failbit`, archivo truncado, cabecera inválida), se lanza `ErrorAlmacenamiento`; nunca se sigue con datos a medias.
- **Hilos:** `BTreeIndex` **no** es seguro entre hilos (un `std::fstream` compartido mueve su cabezal en cada lectura). Quien lo use debe serializar los accesos (en el API de usuarios, el repositorio, sección 11.7).
- **Diagnóstico:** `validarEstructura()` comprueba los cinco puntos anteriores y `contarClaves()` cuenta las claves; los usan las pruebas.

## 5. Instrucciones de Contexto para el Asistente de IA (Continue)
- Todo el código de C++ generado debe cumplir con el estándar C++17 o superior y compilarse nativamente mediante CMake.
- Se debe respetar el uso de `std::array` estáticos dentro de las estructuras para no alterar la alineación de memoria en el disco.
- Todos los nombres de las funciones principales, métodos de control de archivos y comentarios técnicos deben mantenerse estrictamente en idioma español.

## 6. Arquitectura y Contratos entre Componentes

### 6.1 Puertos y Componentes
| Componente | Puerto | Tecnología |
|---|---|---|
| Aplicación Web | 5173 | ReactJS + TypeScript (Vite) |
| API de Usuarios | 8081 | C++17, Árbol B en disco |
| API de Metadata | 8082 | C++17, MongoDB (puerto 27017) |
| API de Streaming | 8083 | C++17, FFMPEG, MPEG-DASH |
| OpenTelemetry Collector | 4317 (gRPC) / 4318 (HTTP) / 8889 (métricas para Prometheus) | otel-collector |
| Prometheus | 9090 | Prometheus |
| Aspire Dashboard | 18888 (interfaz) / 18889 (OTLP) | Visor de traces y métricas |

### 6.2 Configuración
Toda la configuración se lee de variables de entorno. Queda prohibido escribir URLs, puertos o secretos directamente en el código, porque en la V2.0 cada API tendrá dos instancias.

| Variable | Usada por | Descripción |
|---|---|---|
| `PUERTO` | los tres APIs | Puerto en el que escucha el API |
| `URL_API_USUARIOS`, `URL_API_METADATA`, `URL_API_STREAMING` | APIs y web | URL base de cada API |
| `URI_MONGO`, `BD_MONGO` | Metadata | Conexión a MongoDB (`tecflix` por defecto) |
| `TOKEN_INTERNO` | los tres APIs | Secreto compartido para las llamadas entre APIs (sección 6.5) |
| `ORIGEN_APP_WEB` | los tres APIs | Origen permitido por CORS (por ejemplo `http://localhost:5173`) |
| `OTEL_EXPORTER_OTLP_ENDPOINT` | los tres APIs | Dirección del collector |
| `DIR_VIDEOS`, `HILOS_TRANSCODIFICACION`, `MAX_BYTES_SUBIDA` | Streaming | Carpeta de videos, hilos de FFMPEG, tamaño máximo por archivo |
| `CUOTA_POR_DEFECTO_BYTES` | Usuarios | Cuota asignada al registrarse (1 GB por defecto) |
| `DIR_DATOS_USUARIOS` | Usuarios | Carpeta de `usuarios.dat` e `indice.idx` (`datos` por defecto; `/datos/usuarios` en Docker) |

Si falta una variable obligatoria (`TOKEN_INTERNO` y las URLs), el API termina al arrancar con un mensaje claro.

### 6.3 Decisiones Tecnológicas Comunes (los tres APIs)
- **Servidor HTTP:** `cpp-httplib`, la misma librería y versión fija en los tres APIs.
- **JSON:** `nlohmann/json`.
- **MongoDB:** driver oficial `mongocxx` (solo en el API de Metadata).
- **Telemetría:** `opentelemetry-cpp`, con exportador OTLP hacia el collector (sección 9).
- **Pruebas:** GoogleTest + GoogleMock; cobertura medida con `gcov`/`lcov`, con un mínimo de 90 %.
- **Compilación:** CMake ≥ 3.15, C++17; dependencias por `FetchContent` o `vcpkg`.
- **Código compartido:** CORS, formato de errores, `GET /salud`, lectura de configuración, validación de encabezados y telemetría por petición se implementan una sola vez en la biblioteca `common/`, que usan los tres APIs. Así no se duplica código.
- **CORS:** los tres APIs responden `204` a `OPTIONS` y envían:
  - `Access-Control-Allow-Origin: <ORIGEN_APP_WEB>` (nunca `*`);
  - `Access-Control-Allow-Headers: Content-Type, X-Usuario-Id, Range, traceparent`;
  - `Access-Control-Expose-Headers: Content-Length, Content-Range`.

  `X-Token-Interno` no se permite desde el navegador.

### 6.4 Formato Común de Respuestas
- **Éxito:** el JSON del recurso, con el código HTTP correspondiente (`200`, `201`, `202`, `204`).
- **Error:** `{"error": {"codigo": "CUOTA_EXCEDIDA", "mensaje": "Texto legible"}}`, con estos códigos:

| HTTP | `codigo` | Cuándo |
|---|---|---|
| 400 | `DATOS_INVALIDOS` | Campo inválido, JSON mal formado, parámetro inválido, formato de video no soportado |
| 401 | `NO_AUTENTICADO` | Falta `X-Usuario-Id` o es inválido; falta `X-Token-Interno` o no coincide; credenciales de inicio de sesión incorrectas |
| 403 | `SIN_PERMISO` | El usuario ve el recurso, pero no puede hacer esa acción (por ejemplo, editar un video público ajeno) |
| 404 | `NO_ENCONTRADO` | No existe, **o es privado de otro usuario**: así no se revela que existe |
| 409 | `CONFLICTO` | El recurso no está en el estado esperado (por ejemplo, borrar un video que se está procesando) |
| 413 | `CUOTA_EXCEDIDA` | La subida supera la cuota disponible |
| 413 | `ARCHIVO_DEMASIADO_GRANDE` | La subida supera `MAX_BYTES_SUBIDA` |
| 500 | `ERROR_INTERNO` | Error inesperado; el detalle va al log, nunca a la respuesta |
| 502 | `SERVICIO_NO_DISPONIBLE` | MongoDB u otro API no respondió |

- **Salud:** todos los APIs exponen `GET /salud` y responden `{"estado": "ok", "servicio": "<nombre>", "version": "1.0", "dependencias": {"mongodb": "ok"}}`.
  - Si una dependencia no responde, el campo `estado` vale `"degradado"` y el código HTTP es `503`.
  - El dashboard usa este endpoint.

### 6.5 Identificación y Autenticación
- **Usuarios (V1.0):** la aplicación web envía `X-Usuario-Id: <id_usuario>` en cada petición. Cada API valida que sea un entero entre 1 y 4294967295 (`uint32_t`, el mismo tipo que la clave del árbol B). Si falta o es inválido, responde `401`.
- **Entre APIs:** las llamadas de un API a otro envían `X-Token-Interno: <TOKEN_INTERNO>`. Todos los endpoints marcados como *internos* lo exigen y responden `401` si no coincide.
  - Sin este token, cualquier persona podría marcar un video como `listo`, borrar videos ajenos o cambiarse su propio uso de cuota.
  - La comparación se hace en tiempo constante.
- **Tipo del id de usuario:**
  - En C++ es `uint32_t` en los tres APIs. En `user-api`, `Usuario::id` debe pasar de `uint64_t` a `uint32_t`, para coincidir con `ParClaveValor::id_usuario`.
  - En MongoDB se guarda como `int64`, porque BSON no tiene enteros sin signo y un `uint32_t` no cabe en `int32`.

### 6.6 Flujo de Subida de Video
1. La web envía `POST /videos` al **API de Streaming**, en formato multipart con los campos `titulo`, `descripcion`, `tema`, `etiquetas` y `visibilidad`, y al final `archivo`.
   - `etiquetas` se envía como texto JSON, por ejemplo `["btree","disco"]`.
2. Antes de leer el cuerpo, Streaming hace dos verificaciones rápidas:
   - Consulta `GET /usuarios/{id}/cuota` al **API de Usuarios**.
   - Si el `Content-Length` supera `MAX_BYTES_SUBIDA` o `disponible_bytes`, responde `413` de inmediato, sin recibir el archivo.
3. Streaming escribe el archivo en disco **por bloques** mientras lo recibe (nunca entero en memoria), como `original.<ext>`.
   - La extensión debe estar en la lista blanca `mp4`, `mov`, `mkv`, `webm` y `avi`; si no, responde `400`.
   - `ffprobe` verifica después que el contenido sea realmente un video.
4. **Reserva de cuota:** Streaming envía `POST /usuarios/{id}/uso` con `{"delta_bytes": tamano_original}`.
   - El API de Usuarios verifica y suma de forma atómica. Si se supera la cuota, responde `413`; Streaming borra el archivo y le responde `413` a la web.
   - La reserva se hace **antes** de transcodificar, para no gastar CPU en un video que no cabe y para que dos subidas simultáneas no pasen juntas la verificación.
5. Streaming obtiene el nombre del autor con `GET /usuarios/{id}` y crea el registro con `POST /videos` (interno) en el **API de Metadata**, con `estado = "procesando"` y `tamano_original_bytes`. Recibe el `id_video`.
   - Si Metadata rechaza los datos (`400`) o no responde, Streaming **compensa**: libera la reserva con `delta_bytes` negativo, borra el archivo y le devuelve el error a la web.
6. Streaming responde `202 Accepted` a la web con `{"id_video": "...", "estado": "procesando"}` y encola la transcodificación en el `PoolTranscodificacion`.
7. Un hilo del pool transcodifica (sección 8.3). Al terminar bien:
   - borra `original.<ext>`;
   - envía `PATCH /videos/{id}` (interno) a Metadata con `estado = "listo"`, `duracion_seg`, `ruta_manifest` y `tamano_bytes` (tamaño total de los archivos transcodificados).
8. Si la transcodificación falla:
   - Streaming borra todos los archivos del video;
   - libera la reserva con `{"delta_bytes": -tamano_original}`;
   - envía `PATCH` con `estado = "error"` y `mensaje_error`.

**La cuota cuenta el tamaño del archivo que subió el usuario** (`tamano_original_bytes`). Es lo que el usuario entiende como "lo que subí", y permite liberar exactamente lo mismo al borrar. `tamano_bytes` (lo que ocupa en disco después de transcodificar) se guarda para las estadísticas del dashboard.

### 6.7 Flujo de Reproducción
1. La web obtiene la metadata del video desde el API de Metadata.
2. El reproductor (Shaka Player o Dash.js) carga `GET /videos/{id}/manifest.mpd` desde el API de Streaming.
   - La web configura el reproductor para que **todas** sus peticiones lleven `X-Usuario-Id`.
   - En Shaka se hace con `player.getNetworkingEngine().registerRequestFilter(...)`; en Dash.js, con un interceptor de peticiones.
3. **Antes de servir el manifiesto y cada segmento**, Streaming consulta `GET /videos/{id}` a Metadata con el `X-Usuario-Id` del solicitante. Metadata aplica la regla de visibilidad, así la regla vive en un solo lugar:
   - si responde `404` (no existe o es privado ajeno), Streaming responde `404`;
   - si el `estado` no es `"listo"`, Streaming responde `409`, porque nunca se sirve un paquete DASH a medias;
   - si no, sirve el archivo.

   Verificar solo el manifiesto no basta: los nombres de los segmentos son predecibles, y cualquiera con el `id` podría descargar un video privado.
4. El reproductor pide los segmentos `GET /videos/{id}/{segmento}` y Streaming los sirve con soporte de `Range` (`206 Partial Content`).

En V1 la consulta a Metadata se hace en cada petición. Guardarla en caché unos segundos es una de las oportunidades de optimización para la V2.0.

### 6.8 Flujo de Eliminación
1. La web envía `DELETE /videos/{id}` al API de Streaming.
2. Streaming consulta `GET /videos/{id}` a Metadata con el `X-Usuario-Id` del solicitante:
   - `404` si no existe o no es visible;
   - `403` si el solicitante no es el autor;
   - `409` si el video está en `"procesando"`, porque un hilo de FFMPEG todavía escribe en su carpeta.
3. Streaming envía `DELETE /videos/{id}` (interno) a Metadata. Se borra primero el registro, para que el video desaparezca del listado y no se pueda reproducir aunque falle un paso posterior.
4. Streaming borra la carpeta del video en disco.
5. Si el video estaba en `"listo"`, Streaming envía `POST /usuarios/{id}/uso` (interno) con `{"delta_bytes": -tamano_original_bytes}`. Si estaba en `"error"`, no se envía, porque la cuota ya se liberó cuando falló la transcodificación.

Si falla el paso 4 o el 5, Streaming lo registra en el log y en la métrica `compensaciones_fallidas_total`, y responde `204` igualmente, porque para el usuario el video ya no existe.

### 6.9 Adiciones Requeridas al API de Usuarios
El registro del usuario incluye dos campos nuevos:
- `cuota_bytes` (`uint64_t`): fija, asignada al registrarse con `CUOTA_POR_DEFECTO_BYTES`;
- `usado_bytes` (`uint64_t`).

Endpoints nuevos:
- `GET /usuarios/{id}` (`X-Usuario-Id` igual a `{id}`, o `X-Token-Interno`) incluye el campo `"nombre_usuario"`, que Streaming copia como `autor_nombre`.
- `GET /usuarios/{id}/cuota` (`X-Usuario-Id` igual a `{id}`, o `X-Token-Interno`). Responde `{"cuota_bytes": ..., "usado_bytes": ..., "disponible_bytes": ...}`.
- `POST /usuarios/{id}/uso` (**interno**, `X-Token-Interno`). Recibe `{"delta_bytes": <int64>}`.
  - La lectura, la verificación y la escritura de `usado_bytes` se hacen de forma **atómica** (bajo un `std::mutex`), para que dos subidas simultáneas no superen la cuota.
  - Si el nuevo uso superaría la cuota, responde `413` (`CUOTA_EXCEDIDA`) y no cambia nada.
  - Si quedaría negativo, se deja en `0` y se registra una advertencia en el log.
  - Si se aplica, responde `200` con `{"cuota_bytes": ..., "usado_bytes": ..., "disponible_bytes": ...}`.
  - `cuota_bytes` no se puede modificar por ningún endpoint.
  - En la V2.0, con dos instancias, esta operación debe seguir siendo atómica entre instancias (ver la sección de redundancia).

---

## 7. API de Metadata (C++ + MongoDB)

### 7.1 Modelo del Documento (colección `videos`, base de datos `tecflix`)
| Campo | Tipo | Notas |
|---|---|---|
| `_id` | ObjectId | Identificador del video |
| `titulo` | string | Obligatorio, de 1 a 200 caracteres, sin ser solo espacios |
| `descripcion` | string | Opcional, máximo 5000 caracteres |
| `autor_id` | int64 | `id_usuario` del API de Usuarios (`uint32_t` en C++) |
| `autor_nombre` | string | Copia del nombre del autor, para ordenar por autor sin consultar Usuarios |
| `duracion_seg` | double | Lo llena Streaming |
| `fecha_carga` | date | Se asigna al crear (UTC) |
| `tema` | string | Opcional, máximo 100 caracteres |
| `etiquetas` | array<string> | Máximo 20, de 1 a 50 caracteres cada una, sin repetidas |
| `visibilidad` | string | `"publico"` o `"privado"`; por defecto `"privado"` |
| `estado` | string | `"procesando"`, `"listo"` o `"error"` |
| `mensaje_error` | string | Solo si `estado = "error"` |
| `ruta_manifest` | string | Ruta relativa del `.mpd`, por ejemplo `videos/{id}/manifest.mpd` |
| `tamano_original_bytes` | int64 | Tamaño del archivo subido; es lo que cuenta para la cuota |
| `tamano_bytes` | int64 | Tamaño total de los archivos transcodificados |

**Índices:**
- `{autor_id: 1}`;
- `{visibilidad: 1, estado: 1}`;
- `{fecha_carga: -1}`;
- `{titulo: 1}` y `{autor_nombre: 1}`, con la collation `{locale: "es", strength: 1}`, para ordenar sin distinguir mayúsculas ni tildes.

**Transiciones de estado válidas:** `procesando → listo` y `procesando → error`. Cualquier otra responde `409`.

### 7.2 Endpoints
| Método | Ruta | Autenticación | Descripción |
|---|---|---|---|
| `GET` | `/videos?ordenar=titulo\|autor\|fecha&orden=asc\|desc&pagina=1&limite=20` | `X-Usuario-Id` | Lista paginada |
| `GET` | `/videos/{id}` | `X-Usuario-Id` | Detalle; `404` si no existe o es privado ajeno |
| `POST` | `/videos` | interno | Crear; lo usa Streaming. El cuerpo incluye `autor_id`, `autor_nombre` y `tamano_original_bytes` |
| `PUT` | `/videos/{id}` | `X-Usuario-Id` | Modificar `titulo`, `descripcion`, `tema`, `etiquetas` y `visibilidad`; solo el autor. Cualquier otro campo responde `400` |
| `PATCH` | `/videos/{id}` | interno | Actualizar `estado`, `duracion_seg`, `ruta_manifest`, `tamano_bytes` y `mensaje_error` |
| `DELETE` | `/videos/{id}` | interno | Eliminar; lo usa Streaming (sección 6.8) |

### 7.3 Reglas de Listado
- **Filtro:** `{ $or: [ {visibilidad: "publico", estado: "listo"}, {autor_id: <X-Usuario-Id>} ] }`. El autor ve todos sus videos en cualquier estado; los demás usuarios solo ven los públicos que ya están listos.
- **Orden y paginación:** se hacen en MongoDB (`sort`, `skip`, `limit`, con la collation de los índices), **nunca** en la aplicación web.
  - Se agrega `_id` como segundo criterio de orden, para que la paginación sea estable cuando dos videos empatan.
  - El `total` se obtiene con `count_documents` usando el mismo filtro.
- **Valores por defecto:** `ordenar=fecha`, `pagina=1`, `limite=20`. `orden` es `desc` para la fecha y `asc` para el título y el autor.
- **Límites:** `limite` va de 1 a 50. Un parámetro inválido responde `400`.
- **Respuesta:** `{"videos": [...], "pagina": 1, "limite": 20, "total": 134, "total_paginas": 7}`.

### 7.4 Diseño de Clases (espacio de nombres `tecflix::metadata`)
- `VideoMetadata`: entidad, con las conversiones `aJson()` y `desdeJson()`. Tiene las reglas `esAutor(usuario)` y `puedeVer(usuario)`, donde `puedeVer` = es el autor, o el video es público y está listo. **No conoce BSON.**
- `IRepositorioMetadata`: interfaz abstracta con `crear`, `obtenerPorId`, `listar`, `actualizarDescriptivos`, `actualizarProcesamiento` y `eliminar`.
  - Las dos actualizaciones están separadas, para que una edición del usuario y un reporte de Streaming que llegan al mismo tiempo no se pisen.
  - Cada una usa `$set` solo con sus campos.
- `RepositorioMongo`: implementación con `mongocxx`. Es la **única** clase que conoce MongoDB.
  - La conversión entre `VideoMetadata` y BSON son funciones privadas suyas.
  - Usa `mongocxx::pool`, porque `httplib` atiende peticiones en varios hilos y un `mongocxx::client` no se puede compartir entre hilos.
  - `mongocxx::instance` se crea una sola vez, en `main`.
- `ServicioMetadata`: reglas de negocio (validaciones, permisos de autor, visibilidad, transiciones de estado). Depende de `IRepositorioMetadata`, que se le inyecta por el constructor.
- `ControladorMetadata`: registra las rutas de `httplib`, traduce entre HTTP y el servicio y no contiene lógica de negocio.
- Las pruebas unitarias de `ServicioMetadata` usan un *mock* de `IRepositorioMetadata`, sin necesitar MongoDB.
- Las pruebas de `RepositorioMongo` corren contra un MongoDB real, levantado como servicio en el CI.

---

## 8. API de Streaming (C++ + FFMPEG + MPEG-DASH)

### 8.1 Formato de Streaming
Se usa **MPEG-DASH**, compatible con Shaka Player y Dash.js. Cada video se almacena así:
```
<DIR_VIDEOS>/{id_video}/
├── original.<ext>        (se borra tras transcodificar correctamente)
├── manifest.mpd
├── init-0.m4s, init-1.m4s, init-2.m4s, init-3.m4s
└── seg-0-00001.m4s, seg-1-00001.m4s, ...
```
Mientras el estado no sea `"listo"`, Streaming no sirve ningún archivo de la carpeta (sección 6.7).

### 8.2 Endpoints
| Método | Ruta | Respuesta / `Content-Type` |
|---|---|---|
| `POST` | `/videos` | `202` con `{"id_video", "estado"}`. Multipart; tamaño máximo `MAX_BYTES_SUBIDA` |
| `GET` | `/videos/{id}/manifest.mpd` | `application/dash+xml` |
| `GET` | `/videos/{id}/{segmento}.m4s` | `video/iso.segment`; soporta el encabezado `Range` |
| `DELETE` | `/videos/{id}` | `204` |

Todos exigen `X-Usuario-Id`.

### 8.3 Transcodificación
1. **Análisis:** se analiza el original con `ffprobe -v error -print_format json -show_format -show_streams original.<ext>`, que da la duración, la altura y si tiene pista de audio. Si no hay pista de video, la transcodificación falla con `estado = "error"`.
2. **Calidades:** se elige la escalera de calidades sin superar la altura original:

| Altura | Bitrate de video |
|---|---|
| 1080 | 5000k |
| 720 | 2800k |
| 360 | 800k |

   Si el original mide menos de 360 px de alto, se genera una sola calidad con su altura redondeada a par, a 500k.
3. **Comando:** para un original de 1080p con audio, el comando queda así:
```
ffmpeg -hide_banner -loglevel error -y -i original.mp4 \
  -filter_complex "[0:v]split=3[s0][s1][s2];[s0]scale=-2:1080[v0];[s1]scale=-2:720[v1];[s2]scale=-2:360[v2]" \
  -map "[v0]" -c:v:0 libx264 -b:v:0 5000k -maxrate:v:0 5350k -bufsize:v:0 10000k \
  -map "[v1]" -c:v:1 libx264 -b:v:1 2800k -maxrate:v:1 2996k -bufsize:v:1 5600k \
  -map "[v2]" -c:v:2 libx264 -b:v:2 800k  -maxrate:v:2 856k  -bufsize:v:2 1600k \
  -preset veryfast -profile:v main -pix_fmt yuv420p \
  -sc_threshold 0 -force_key_frames "expr:gte(t,n_forced*4)" \
  -map 0:a:0 -c:a aac -b:a 128k -ac 2 \
  -f dash -seg_duration 4 -use_template 1 -use_timeline 1 \
  -init_seg_name 'init-$RepresentationID$.m4s' \
  -media_seg_name 'seg-$RepresentationID$-$Number%05d$.m4s' \
  -adaptation_sets "id=0,streams=v id=1,streams=a" \
  manifest.mpd
```
   - `scale=-2:<altura>` conserva la proporción original. Un tamaño fijo como `-s 1920x1080` deformaría los videos verticales o 4:3.
   - `-force_key_frames` pone un keyframe exactamente cada 4 segundos, sin importar los fps del original. Así todas las calidades se cortan en los mismos instantes y el reproductor puede cambiar de una a otra. `-g 48` solo funciona si el video es de 24 fps.
   - Si `ffprobe` no encontró audio, se omiten `-map 0:a:0`, las opciones de audio y `streams=a` en `-adaptation_sets`.

### 8.4 Reglas de Seguridad y Buenas Prácticas (obligatorias)
- FFMPEG y `ffprobe` se ejecutan con `fork()` + `execvp()` (o `posix_spawn`), pasando los argumentos como arreglo. **Queda prohibido usar `system()` o `popen()` con cadenas concatenadas**, porque permiten inyección de comandos.
- **Validación de rutas:** el `{id}` se valida como ObjectId de 24 caracteres hexadecimales. El nombre del segmento se valida con la expresión `^(init|seg)-[0-9]+(-[0-9]{5})?\.m4s$`. Así se evita el *path traversal* (`../`).
- **Pool de transcodificación:** la transcodificación corre en un `PoolTranscodificacion` (cola + N hilos de trabajo, con N = `HILOS_TRANSCODIFICACION`). Nunca bloquea el hilo que atiende la petición HTTP.
- **Cuota:** se reserva **antes** de transcodificar (sección 6.6, paso 4) y se libera si algo falla.
- **Subidas:**
  - El archivo subido nunca se carga completo en memoria.
  - Una subida interrumpida o rechazada borra su archivo parcial (RAII).
  - Dos subidas no pueden escribir en la misma carpeta.

### 8.5 Diseño de Clases (espacio de nombres `tecflix::streaming`)
- `ITranscodificador` / `TranscodificadorFfmpeg`: construye los argumentos y ejecuta FFMPEG y `ffprobe`.
- `EjecutorProcesos`: encapsula `posix_spawn` y la lectura de la salida del proceso.
- `GestorAlmacenamiento`: crea, lee y borra carpetas y segmentos, valida ids y nombres y calcula tamaños.
- `PoolTranscodificacion`: cola de trabajos thread-safe (`std::mutex` + `std::condition_variable`).
- `IClienteUsuarios` / `ClienteUsuariosHttp`: consulta la cuota y el nombre, y reserva o libera uso.
- `IClienteMetadata` / `ClienteMetadataHttp`: crea, actualiza y borra registros, y consulta si un usuario puede ver un video.
- `ServicioStreaming`: orquesta los flujos de las secciones 6.6, 6.7 y 6.8, incluidas las compensaciones.
- `ControladorStreaming`: rutas HTTP, sin lógica de negocio.
- Las pruebas usan *mocks* de `ITranscodificador`, `IClienteUsuarios` e `IClienteMetadata`. `TranscodificadorFfmpeg` se prueba con videos sintéticos generados con `ffmpeg -f lavfi`, para no guardar videos en el repositorio.

---

## 9. Telemetría (OpenTelemetry), común a los tres APIs
- **Traces:**
  - Un *span* por petición HTTP, con la ruta normalizada (`/videos/:id`), el método y el código de respuesta.
  - El contexto se propaga con el encabezado `traceparent` (W3C) en las llamadas entre APIs, para que un trace de subida muestre Streaming → Usuarios → Metadata.
  - La transcodificación tiene su propio *span*, hijo del de la subida.
- **Métricas mínimas:**
  - `http_peticiones_total` (etiquetas: `ruta`, `metodo`, `codigo`), con la ruta normalizada para no crear una serie por video
  - `http_duracion_ms` (histograma)
  - `http_errores_total` (respuestas 5xx)
- **Métricas específicas:**
  - Metadata: `mongo_consulta_duracion_ms`
  - Streaming: `transcodificacion_duracion_seg`, `transcodificaciones_en_cola`, `segmentos_servidos_total`, `bytes_servidos_total`, `compensaciones_fallidas_total`
  - Usuarios: `btree_busqueda_duracion_ms`, `btree_lecturas_disco_total`
- **Exportación:** los APIs envían todo por OTLP al collector. El collector reenvía los traces y las métricas al Aspire Dashboard, y expone las métricas a Prometheus en el puerto 8889. Prometheus solo guarda métricas: los traces se ven en Aspire.

---

## 10. Estructura del Repositorio
```
tecflix-project/
├── SPEC.md
├── docker-compose.yml        (mongo, otel-collector, prometheus, aspire-dashboard, los tres APIs)
├── common/                   (servidor HTTP base, errores, CORS, /salud, configuración, telemetría)
├── user-api/
│   ├── CMakeLists.txt, Dockerfile
│   ├── include/   btree_index.hpp, usuario.hpp, registro_usuario.hpp, hasher_clave.hpp,
│   │              repositorio_usuarios.hpp, repositorio_archivo.hpp, servicio_usuarios.hpp,
│   │              controlador_usuarios.hpp
│   ├── src/       (un .cpp por cada .hpp) + main.cpp
│   └── tests/
├── metadata-api/
│   ├── CMakeLists.txt
│   ├── include/   video_metadata.hpp, repositorio_metadata.hpp, repositorio_mongo.hpp,
│   │              servicio_metadata.hpp, controlador_metadata.hpp
│   ├── src/       (un .cpp por cada .hpp) + main.cpp
│   └── tests/
├── streaming-api/
│   ├── CMakeLists.txt
│   ├── include/   transcodificador.hpp, ejecutor_procesos.hpp, gestor_almacenamiento.hpp,
│   │              pool_transcodificacion.hpp, cliente_usuarios.hpp, cliente_metadata.hpp,
│   │              servicio_streaming.hpp, controlador_streaming.hpp
│   ├── src/
│   └── tests/
├── web-app/
└── .github/workflows/ci.yml
```
---

## 11. API de Usuarios (C++ + Árbol B en disco)

### 11.1 Archivos y Formato Binario
Los datos viven en `DIR_DATOS_USUARIOS`. La carpeta se crea si no existe.

**`usuarios.dat`** empieza con una cabecera de 16 bytes y sigue con registros de tamaño fijo, uno detrás de otro:

| Cabecera | Tipo | Valor |
|---|---|---|
| `magia` | `char[4]` | `"TFXU"` |
| `version` | `uint32_t` | `1` |
| `tamano_registro` | `uint32_t` | `sizeof(RegistroUsuario)` |
| `reservado` | `uint32_t` | `0` |

Al abrir, si la cabecera no coincide, el API termina con un error claro: nunca interpreta un archivo ajeno. Como el primer registro empieza en el byte 16, ningún registro tiene `byte_offset = 0`.

| Campo de `RegistroUsuario` | Tipo | Bytes | Notas |
|---|---|---|---|
| `id` | `uint32_t` | 4 | Clave del árbol B |
| `activo` | `uint8_t` | 1 | `1` activo, `0` eliminado (sección 11.4) |
| `reservado` | `uint8_t[3]` | 3 | Relleno explícito, en ceros |
| `cuota_bytes` | `uint64_t` | 8 | Fija desde el registro |
| `usado_bytes` | `uint64_t` | 8 | |
| `fecha_registro` | `int64_t` | 8 | Segundos Unix (UTC) |
| `nombre_usuario` | `char[32]` | 32 | Terminado en `\0` |
| `email` | `char[64]` | 64 | Terminado en `\0` |
| `sal` | `uint8_t[16]` | 16 | Sal aleatoria de la contraseña |
| `hash_clave` | `uint8_t[32]` | 32 | PBKDF2-HMAC-SHA256 |
| **Total** | | **176** | Se verifica con `static_assert` |

- Cada registro se escribe y se lee completo con `reinterpret_cast<char*>`, desde el `byte_offset` que guarda el árbol B. Antes de llenarlo se pone en ceros (`std::memset`).
- Un registro se actualiza **en su sitio** (mismo offset): los tamaños son fijos, así que el índice no cambia.
- `indice.idx` es el árbol B de las secciones 3 y 4.

### 11.2 Reglas de Validación
| Campo | Regla |
|---|---|
| `nombre_usuario` | De 3 a 31 caracteres: letras ASCII, dígitos, `_`, `.` y `-` |
| `email` | Hasta 63 caracteres, sin espacios, con una sola `@`, parte local no vacía y dominio con al menos un punto |
| `clave` | De 8 a 128 caracteres |

- `nombre_usuario` y `email` son únicos **sin distinguir mayúsculas**. Se guardan como los escribió el usuario.
- Cualquier campo que no sea de los esperados responde `400`. En particular, no se puede enviar `id`, `cuota_bytes`, `usado_bytes` ni `activo`: la cuota no se puede modificar por ningún camino (sección 6.9).
- Un campo con el tipo equivocado (por ejemplo, un número en lugar de texto) responde `400`.

### 11.3 Endpoints
`{id}` debe ser un entero entre 1 y 4294967295; si no, `400`. El orden de las verificaciones es siempre: formato del id (`400`) → identidad (`401`) → permiso (`403`) → existencia (`404`). Así un usuario no averigua si existe otro id.

"Propio" significa que `X-Usuario-Id` es igual a `{id}`. "Interno" significa `X-Token-Interno` válido.

| Método | Ruta | Quién | Descripción |
|---|---|---|---|
| `POST` | `/usuarios` | público | Registro. Cuerpo `{"nombre_usuario", "email", "clave"}`. `201` con el usuario. `409` si el nombre o el email ya existen |
| `POST` | `/usuarios/login` | público | Cuerpo `{"nombre_usuario", "clave"}`. `200` con el usuario; `401` si las credenciales son incorrectas |
| `GET` | `/usuarios/{id}` | propio o interno | `200` con el usuario |
| `PUT` | `/usuarios/{id}` | propio | Actualiza `email` y/o `clave` (sección 11.5). `200` con el usuario |
| `DELETE` | `/usuarios/{id}` | propio | Borrado lógico (sección 11.4). `204` |
| `GET` | `/usuarios/{id}/cuota` | propio o interno | Sección 6.9 |
| `POST` | `/usuarios/{id}/uso` | interno | Sección 6.9 |

**El usuario que devuelve la API** nunca incluye la sal ni el hash:
```json
{"id": 7, "nombre_usuario": "ana", "email": "ana@correo.com", "cuota_bytes": 1073741824,
 "usado_bytes": 0, "disponible_bytes": 1073741824, "fecha_registro": 1767225600}
```

**Inicio de sesión (V1).** El `login` solo comprueba las credenciales y devuelve el `id`; la aplicación web lo guarda y lo envía como `X-Usuario-Id` (sección 6.5). No hay *tokens* de sesión en la V1.
- El mensaje de error es el mismo si el usuario no existe o la contraseña es incorrecta, para no revelar qué usuarios existen.
- Si el usuario no existe, de todos modos se calcula un hash de mentira, para que el tiempo de respuesta no lo delate.

### 11.4 Eliminación (borrado lógico)
- `DELETE /usuarios/{id}` marca `activo = 0` en el registro. No se borra nada de `usuarios.dat` ni del árbol B (por eso el índice no necesita borrar claves, sección 4.3), y el `id` **nunca se reutiliza**.
- Se rechaza con `409` (`CONFLICTO`) si `usado_bytes > 0`: el usuario todavía tiene videos. Debe borrarlos primero (sección 6.8, que libera la cuota). Así no quedan videos huérfanos en Metadata ni en Streaming.
- Al eliminar, el `nombre_usuario` y el `email` quedan libres para un registro nuevo.
- Un usuario eliminado responde `404` en todos los endpoints y no puede iniciar sesión.

### 11.5 Actualización
- Se puede cambiar `email` y `clave`. **No** se puede cambiar `nombre_usuario`, porque Metadata guarda una copia como `autor_nombre` (sección 7.1) y quedaría desactualizada.
- Para cambiar la `clave` se exige también `clave_actual`; si no coincide, `401`.
- Un cuerpo sin ningún campo a cambiar responde `400`.

### 11.6 Contraseñas
- Se guarda **solo** PBKDF2-HMAC-SHA256 con 100 000 iteraciones y una sal aleatoria de 16 bytes por usuario (`RAND_bytes`). Nunca se guarda ni se escribe en el log la contraseña.
- Se usa OpenSSL (`PKCS5_PBKDF2_HMAC`). No se implementa criptografía propia.
- La comparación del hash es de tiempo constante (`CRYPTO_memcmp`).
- Limitación de la V1: no hay límite de intentos de inicio de sesión.

### 11.7 Unicidad, Identificadores y Concurrencia
- **Búsqueda por nombre y email.** El árbol B solo indexa por `id` (sección 3). Al arrancar, el repositorio recorre `usuarios.dat` **una vez** y arma dos tablas en memoria (`nombre en minúsculas → id` y `email en minúsculas → id`) con los usuarios activos. Se mantienen al registrar, actualizar y eliminar. Los datos siguen en disco; las tablas solo se pueden reconstruir y no se guardan.
- **Identificadores.** Se asignan de forma autoincremental desde `1`. Al arrancar, el siguiente id es el mayor id de `usuarios.dat` más uno (cuenta también los eliminados), así que no se necesita un archivo de contador.
- **Orden de escritura y recuperación.** Un registro nuevo se escribe primero en `usuarios.dat` y después en el árbol B. Al arrancar, para cada registro se comprueba que el índice lo encuentre y, si falta (índice borrado o caída entre los dos pasos), se vuelve a insertar.
- **Concurrencia.** `httplib` atiende peticiones en varios hilos y un `std::fstream` no es seguro entre hilos.
  - `RepositorioArchivo` protege con un `std::mutex` todo acceso a los dos archivos y a las dos tablas.
  - `ServicioUsuarios` usa otro `std::mutex` para toda operación que **lee, decide y escribe** (registro, actualización, eliminación y `/uso`). Así la verificación de la cuota y la suma de `usado_bytes` son atómicas: dos subidas simultáneas no pueden superar la cuota, y dos registros simultáneos no pueden repetir el nombre.
  - Los mutex se toman siempre en el mismo orden (servicio, luego repositorio), por lo que no hay interbloqueo.

### 11.8 Diseño de Clases
`BTreeIndex`, `NodoBTree` y `ParClaveValor` están en el espacio de nombres `tecflix`. El resto, en `tecflix::usuarios`.
- `Usuario`: entidad (con las credenciales, sin conocer el formato binario). `aJson()` produce la respuesta pública.
- `RegistroUsuario`: el registro binario de 11.1 y sus conversiones desde y hacia `Usuario`. Es la única clase que conoce el formato del archivo.
- `IHasherClave` / `HasherPbkdf2`: genera y verifica credenciales. Las pruebas usan pocas iteraciones.
- `IRepositorioUsuarios`: interfaz con `crear`, `obtenerPorId`, `obtenerPorNombre`, `obtenerPorEmail`, `actualizar` y `disponible`.
- `RepositorioArchivo`: implementación con `usuarios.dat` + `BTreeIndex`, más las tablas en memoria.
- `ServicioUsuarios`: reglas de negocio (validaciones, permisos, cuota, unicidad, borrado lógico). Recibe por el constructor el repositorio, el hasher, la cuota por defecto y un reloj, para poder probarlo sin disco.
- `ControladorUsuarios`: rutas de `httplib`, identificación del solicitante (propio o interno) y traducción de respuestas. Sin lógica de negocio.
- Las pruebas del servicio usan un repositorio **en memoria** (seguro entre hilos) en lugar de un mock, para poder probar también la concurrencia. `RepositorioArchivo` y `BTreeIndex` se prueban contra archivos reales en una carpeta temporal.

### 11.9 Telemetría
Además de las métricas comunes (sección 9), `BTreeIndex` publica:
- `btree_busqueda_duracion_ms` (histograma, una medición por búsqueda);
- `btree_lecturas_disco_total` (contador de nodos leídos del disco, con la etiqueta `operacion` = `buscar` o `insertar`).

Como los instrumentos se crean en el constructor, `Telemetria::inicializar()` se llama en `main()` antes de crear el repositorio.

### 11.10 Pruebas (mínimo 90 % de cobertura)
- **Árbol B:**
  - inserción de 5 000 ids en orden ascendente, descendente y aleatorio (semilla fija), validando la estructura y buscando todos;
  - ids repetidos, búsqueda de ids ausentes, árbol vacío;
  - cerrar y reabrir el archivo y volver a buscar todo;
  - cabecera inválida y archivo truncado.
- **Repositorio:** persistencia entre aperturas, tablas de nombre y email reconstruidas, ids que continúan, recuperación de un índice borrado, cabecera inválida.
- **Servicio:** cada regla de 11.2 a 11.6, la cuota exacta y excedida, el uso que no baja de cero, y una prueba con varios hilos reservando cuota al mismo tiempo.
- **Controlador:** cada endpoint por HTTP real, con sus códigos `400`, `401`, `403`, `404`, `409` y `413`.

---

## 12. Aplicación Web (React + TypeScript)

### 12.1 Tecnología
- React 18 + TypeScript + Vite, puerto **5173** (sección 6.1). Rutas con `react-router-dom`.
- Reproductor: **Shaka Player** (sección 6.7). Es el reproductor de código abierto que exige el enunciado y lee MPEG-DASH.
- Pruebas: Vitest + Testing Library (jsdom), con cobertura mínima de 90 %. Análisis estático con ESLint.
- No se agrega ninguna librería de estado ni de estilos: el estado de sesión va en un contexto de React y los estilos en un solo archivo CSS.

### 12.2 Configuración en tiempo de ejecución
Las URL de los APIs no se escriben en el código (sección 6.2) ni se fijan al compilar: se leen de `window.TECFLIX_CONFIG`, que define el archivo `config.js` que carga `index.html` **antes** de la aplicación.
- Variables: `URL_API_USUARIOS`, `URL_API_METADATA` y `URL_API_STREAMING` (las mismas de la sección 6.2). Son las URL **que usa el navegador**, no las de la red interna de Docker (por ejemplo `http://localhost:8081`).
- En desarrollo, `public/config.js` trae los valores por defecto (`localhost:8081`, `8082` y `8083`).
- En Docker, el contenedor genera `config.js` al arrancar desde sus variables de entorno, así la misma imagen sirve para la V1 y la V2.
- Si falta una URL o no es `http(s)`, la aplicación muestra un mensaje de configuración en lugar de fallar en silencio.

### 12.3 Sesión (V1)
- `POST /usuarios/login` o `POST /usuarios` (sección 11.3) devuelven el usuario; la web guarda `{id, nombre_usuario, email}` en `localStorage` (`tecflix.sesion`). **Nunca** guarda la contraseña.
- Todas las peticiones a los tres APIs llevan `X-Usuario-Id: <id>` (sección 6.5), incluidas las del reproductor.
- Al abrir la aplicación se valida la sesión guardada con `GET /usuarios/{id}`: si responde `401`, `403` o `404`, se descarta y se muestra el formulario de ingreso. Si el API no responde, se conserva y se avisa.
- Cerrar sesión borra `tecflix.sesion`.
- Las rutas, salvo `/ingresar`, exigen sesión; sin ella se redirige a `/ingresar`.

### 12.4 Pantallas
| Ruta | Pantalla |
|---|---|
| `/ingresar` | Un formulario con dos pestañas: **Ingresar** y **Registrarse** |
| `/` | Lista de videos, cuota y acciones |
| `/subir` | Formulario de subida |
| `/videos/:id` | Reproductor, detalles y, para el autor, edición y eliminación |

**Ingresar / Registrarse.** Las validaciones del cliente repiten las del API (sección 11.2) para avisar antes de enviar: nombre de 3 a 31 caracteres (`A-Z a-z 0-9 _ . -`), email con formato válido y clave de 8 a 128 caracteres. El servidor sigue siendo quien decide: `409` (nombre o email repetidos) y `401` se muestran con el mensaje del API. Tras registrarse, la sesión se inicia sola.

**Lista de videos (`/`).**
- Muestra los videos del usuario y los públicos listos (lo decide Metadata, sección 7.3).
- **Orden por título, autor o fecha de carga, ascendente o descendente.** El orden y la paginación se piden al API (`ordenar`, `orden`, `pagina`, `limite`); la web nunca reordena ni pagina por su cuenta.
- Paginación con `Anterior`, `Siguiente` y `Página X de Y`; tamaño de página 10, 20 o 50. Cambiar el orden o el tamaño vuelve a la página 1.
- Cada video muestra título, autor, fecha, duración, visibilidad y estado (`procesando`, `listo` o `error`, con su mensaje).
- Si algún video **propio** está `procesando`, la lista se recarga cada 3 segundos hasta que ninguno lo esté.
- Acciones: **Ver** (solo si está `listo`); **Editar** y **Eliminar** solo para el autor.
- **Eliminar** pide confirmación y llama a `DELETE /videos/{id}` del API de Streaming (sección 6.8). `409` se explica ("el video todavía se está procesando"); `404` recarga la lista. Al terminar se refresca la cuota.

**Cuota.** Una barra con lo usado y lo disponible (`GET /usuarios/{id}/cuota`), visible en el encabezado. Se refresca al abrir, al subir y al eliminar. La cuota no se puede cambiar desde la web (sección 6.9). Con más del 90 % usado la barra cambia de color.

**Subida (`/subir`).**
- Campos: `titulo` (obligatorio, 1 a 200 caracteres, no solo espacios), `descripcion` (hasta 5000), `tema` (hasta 100), `etiquetas` (separadas por coma; hasta 20, de 1 a 50 caracteres, sin repetidas), `visibilidad` (`privado` por defecto) y `archivo`.
- Se avisa **antes de enviar** si la extensión no es `mp4`, `mov`, `mkv`, `webm` o `avi` (sección 6.6) o si el archivo es más grande que la cuota disponible.
- El formulario se envía como `multipart/form-data` con **los campos de texto primero y `archivo` al final**, porque Streaming valida lo anterior antes de recibir el video. `etiquetas` va como texto JSON. Se usa `XMLHttpRequest` para mostrar una barra de progreso real y poder cancelar.
- `202` lleva a la lista, donde el video aparece como `procesando`. `400` y `413` (`CUOTA_EXCEDIDA` o `ARCHIVO_DEMASIADO_GRANDE`) se muestran con el mensaje del API. Si el servidor corta la conexión antes de contestar (lo hace cuando rechaza un archivo demasiado grande sin leerlo), se explica que el archivo pudo superar la cuota o el máximo permitido.

**Detalle y reproducción (`/videos/:id`).**
- Pide la metadata a `GET /videos/{id}` (Metadata). `404` se muestra como "no existe o no tienes acceso".
- Si el estado es `procesando`, muestra un aviso y consulta cada 3 segundos; si pasa a `error`, muestra el mensaje; si pasa a `listo`, carga el reproductor.
- **Reproductor:** `GET {URL_API_STREAMING}/videos/{id}/manifest.mpd` con Shaka. El reproductor se configura con `getNetworkingEngine().registerRequestFilter(...)` para que **todas** sus peticiones (manifiesto y segmentos) lleven `X-Usuario-Id` (sección 6.7). Los errores de red de Shaka se traducen: `404` ("no tienes acceso"), `409` ("el video todavía se procesa") y otros. Al salir de la pantalla se destruye el reproductor.
- **Solo el autor** ve "Editar" y "Eliminar". Editar usa `PUT /videos/{id}` (Metadata) con `titulo`, `descripcion`, `tema`, `etiquetas` y `visibilidad`, y nada más (otro campo daría `400`). Cambiar la visibilidad se hace desde el mismo formulario. `403` y `404` se muestran con el mensaje del API.

### 12.5 Errores y accesibilidad
- Todos los errores de los APIs tienen el formato de la sección 6.4; la web muestra el campo `mensaje` y nunca el cuerpo crudo. Si el API no responde, muestra "No se pudo conectar con el servidor".
- Cada campo tiene su `<label>`; los errores y el progreso se anuncian con `role="alert"` o `aria-live`; los botones desactivados mientras se envía evitan doble envío.
- Se usa texto de React (nunca `dangerouslySetInnerHTML`), así el título, la descripción y las etiquetas, que escriben los usuarios, no pueden inyectar código.

### 12.6 Estructura
```
web-app/
├── package.json, package-lock.json, tsconfig*.json, vite.config.ts, eslint.config.js, index.html
├── public/config.js            (valores por defecto de desarrollo)
├── Dockerfile, nginx.conf, docker/40-config.sh
└── src/
    ├── main.tsx, App.tsx, config.ts, tipos.ts, estilos.css
    ├── api/        http.ts, usuarios.ts, metadata.ts, streaming.ts
    ├── sesion/     ContextoSesion.tsx
    ├── utilidades/ formato.ts, validaciones.ts
    ├── componentes/ Encabezado, BarraCuota, FormularioVideo, ReproductorShaka, EstadoVideo, Paginacion, RutaProtegida
    ├── paginas/    PaginaIngreso, PaginaVideos, PaginaSubida, PaginaVideo
    └── pruebas/    (un archivo de pruebas por módulo)
```
`nginx` sirve los archivos estáticos y devuelve `index.html` para cualquier ruta (la aplicación es de una sola página).

---

# PARTE II: Versión 2.0

## 13. Objetivos y Alcance de la V2.0

La V2.0 cumple los cinco requerimientos del enunciado:

| Requerimiento | Secciones |
|---|---|
| Eliminar *single points of failure* (dos máquinas) | 14 a 21 |
| Mejorar el rendimiento (al menos 5 optimizaciones medidas) | 22 |
| Pruebas de carga con usuarios concurrentes (uno vs. dos servidores) | 23 |
| Integración continua (compilar, empaquetar, 90 % de cobertura) | 24 |
| Pruebas funcionales con Playwright dentro del pipeline | 25 |

**Principios de diseño de la V2.0:**
- **Ninguna falla de una sola máquina detiene el sistema.** Se tolera la caída de cualquiera de las dos máquinas de APIs (A o B) o de la máquina de apoyo (C). No se tolera la caída simultánea de dos máquinas.
- **Seguridad de los datos antes que disponibilidad.** Si el sistema no puede garantizar que una escritura no se pierde o que la cuota no se supera, rechaza la escritura (`503`) en lugar de arriesgarse. Las lecturas y la reproducción siguen funcionando.
- **Un solo mecanismo de quórum.** El *replica set* de MongoDB (sección 16) es el único lugar donde se decide quién manda. El liderazgo del API de Usuarios se apoya en él (sección 17) en lugar de implementar un algoritmo de consenso propio.
- **Cada optimización se puede apagar.** Toda optimización de la sección 22 tiene una variable de entorno que la activa, para medir antes y después con el mismo ejecutable.
- **Los contratos de la V1.0 no cambian para la aplicación web**, salvo las listas de URL (sección 15.3). Los endpoints, códigos de error y formatos de las secciones 6 a 12 siguen igual.
- **Medir primero.** Los scripts de carga (sección 23) se escriben y se ejecutan contra el tag `v1.0` **antes** de cambiar cualquier componente, para tener la línea base con la que se comparan las optimizaciones.

**Fuera del alcance de la V2.0:** autenticación con tokens de sesión (se sigue usando `X-Usuario-Id`, sección 6.5), HTTPS dentro de la LAN, tolerar la caída de dos máquinas a la vez, y redundancia de la aplicación web (el enunciado la excluye).

## 14. Topología de Despliegue

### 14.1 Máquinas
| Máquina | Rol | Contenedores |
|---|---|---|
| **A** | Nodo de APIs | `haproxy`, `user-api`, `metadata-api`, `streaming-api`, `mongo` (miembro con datos, prioridad 1), `otel-collector`, `prometheus`, `aspire-dashboard` |
| **B** | Nodo de APIs (idéntico a A) | los mismos que A |
| **C** | Apoyo | `web-app` y `mongo` (miembro con datos, **prioridad 0**: vota y guarda copia, nunca es primario) |
| **D** (opcional) | Generador de carga | `k6` (sección 23). Si no hay una cuarta máquina, se usa C, y se documenta en los resultados |

- A y B son simétricas: ejecutan las mismas imágenes con distinto archivo de variables (`nodo-a.env`, `nodo-b.env`).
- C existe porque con dos votantes no hay mayoría cuando uno cae. Con tres miembros de MongoDB (A, B, C), cualquiera que caiga deja dos, que siguen siendo mayoría (sección 16). C no es un punto único de falla: si C cae, A y B siguen siendo mayoría y la web se puede volver a levantar en A o B con la misma imagen.
- Las cuatro máquinas están en la misma LAN, con IP fija (o reservada en el router).

### 14.2 Diagrama
```
                         Navegador (web servida desde C)
                     URL_API_* = "http://A:808x,http://B:808x"
                        │  failover en el cliente (15.3)  │
              ┌─────────▼─────────┐             ┌─────────▼─────────┐
 Máquina A    │ HAProxy :8081-8083│             │ HAProxy :8081-8083│   Máquina B
              └──┬──────┬──────┬──┘             └──┬──────┬──────┬──┘
                 │      │      │  (cada HAProxy balancea entre    │
                 │      │      │   las instancias de A y de B)    │
          user-api  metadata  streaming  ◄─────►  user-api  metadata  streaming
           :9081     :9082     :9083   replicación  :9081    :9082     :9083
             │          │         │    (17, 19)       │         │         │
        usuarios.dat    │    DIR_VIDEOS          usuarios.dat   │    DIR_VIDEOS
        indice.idx      │                        indice.idx     │
                        └──────►  MongoDB replica set  ◄────────┘
                             mongo-a (P/S) · mongo-b (P/S) · mongo-c (S, prioridad 0, en C)
```

### 14.3 Puertos
| Puerto | Dónde | Quién lo usa |
|---|---|---|
| 8081, 8082, 8083 | HAProxy en A y B | Navegador y llamadas entre APIs (mismos puertos públicos que la V1.0) |
| 9081, 9082, 9083 | Instancias de los APIs en A y B | Solo los HAProxy y la replicación entre pares. No se exponen al navegador |
| 8404 | HAProxy en A y B | Estadísticas y métricas de HAProxy para Prometheus |
| 27017 | MongoDB en A, B y C | APIs y otros miembros del replica set |
| 4317/4318, 8889, 9090, 18888 | A y B | Telemetría (sección 20) |
| 5173 | C | Aplicación web |

Todos los puertos de esta tabla deben estar abiertos en el firewall de cada máquina para las IP de las otras.

### 14.4 Variables de Entorno Nuevas (amplía la sección 6.2)
| Variable | Usada por | Descripción |
|---|---|---|
| `NODO_ID` | los tres APIs | `A` o `B`. Se publica en `/salud` y en los logs. La telemetría lo recibe como `service.instance.id` por la variable estándar `OTEL_RESOURCE_ATTRIBUTES=service.instance.id=<NODO_ID>` (la arma `nodo.compose.yml`; el SDK de OpenTelemetry la lee solo) |
| `IP_NODO_A`, `IP_NODO_B`, `IP_NODO_C`, `IP_PAR` | `nodo.compose.yml` | IP de cada máquina y de la otra máquina de APIs. Con ellas se arman `URI_MONGO`, las listas `URL_API_*` y las variables de HAProxy |
| `USUARIOS_A/B`, `METADATA_A/B`, `STREAMING_A/B` | HAProxy | `host:puerto` de cada instancia (`<ip>:908x` en máquinas reales; nombres de contenedor en `dos-nodos-local`) |
| `MAXCONN_API` | HAProxy | Peticiones simultáneas por instancia; igual a `HILOS_HTTP` (15.1, O5) |
| `MODO_ACTIVO_PASIVO` | HAProxy | Temporal, ver 15.4. `1` = Usuarios y Streaming solo en A, B de respaldo |
| `URL_PAR_USUARIOS` | Usuarios | URL **directa** de la otra instancia de Usuarios (`http://<ip-par>:9081`), sin pasar por HAProxy. Solo para replicación |
| `URL_PAR_STREAMING` | Streaming | URL directa de la otra instancia de Streaming (`http://<ip-par>:9083`). Solo para copiar paquetes DASH |
| `URI_MONGO` | Metadata y Usuarios | Ahora incluye los tres miembros: `mongodb://<ip-a>:27017,<ip-b>:27017,<ip-c>:27017/?replicaSet=rs-tecflix&w=majority&readConcernLevel=majority&retryWrites=true` |
| `LIDERAZGO_LEASE_SEG`, `LIDERAZGO_RENOVAR_SEG` | Usuarios | Duración del *lease* (10) y cada cuánto se renueva (2). Sección 17.2 |
| `HILOS_HTTP` | los tres APIs | Hilos del servidor HTTP (sección 22, O5) |
| `CACHE_AUTORIZACION_SEG`, `CONEXIONES_PERSISTENTES`, `CACHE_BTREE_NODOS`, `INDICES_LISTADO_V2`, `AFINIDAD_VIDEO`, `COMPRIMIR_RESPUESTAS` | según la optimización | Interruptores de la sección 22. `0` la apaga. Sin la variable, la optimización está activa |

**Cambio a 6.2:** `URL_API_USUARIOS`, `URL_API_METADATA` y `URL_API_STREAMING` aceptan una **lista separada por comas**. Un solo valor sigue funcionando (compatibilidad con la V1.0). Ver la sección 15.3.

**Cambio a 6.4 (`/salud`):** la respuesta agrega `"nodo"` y, en Usuarios, `"rol"` (`"primario"` o `"replica"`). `version` pasa a `"2.0"`. El código `503` se reserva para cuando la instancia **no puede cumplir su función principal** (Usuarios: sus archivos; Metadata: MongoDB; Streaming: su carpeta de videos). Una dependencia secundaria caída se informa en `dependencias`, pero responde `200`, para que HAProxy no saque de servicio una instancia que todavía puede atender.

**Códigos de error nuevos (amplía la tabla de 6.4):**
| HTTP | `codigo` | Cuándo |
|---|---|---|
| 503 | `NO_ES_PRIMARIO` | Una escritura llegó a la instancia de Usuarios que no es primaria, o el primario perdió su *lease*. **Garantía: no se aplicó nada**, así que es seguro reintentarla |
| 409 | `EPOCA_OBSOLETA` | (interno) La réplica recibió una replicación de un primario con una época vieja (sección 17.3) |

## 15. Balanceo de Carga y Failover

### 15.1 HAProxy (uno por máquina)
- Imagen `haproxy:3.0` (LTS). La configuración vive en `despliegue/haproxy/haproxy.cfg` y lee las direcciones de las instancias del entorno (`"${USUARIOS_A}"`, etc., 14.4), así que A, B y `dos-nodos-local` usan el mismo archivo. Las opciones que cambian el comportamiento (`AFINIDAD_VIDEO`, `MODO_ACTIVO_PASIVO`) se resuelven con bloques condicionales `.if streq("${VAR}",1)`.
- **`option http-server-close` hacia los APIs:** cpp-httplib dedica un hilo a cada conexión mientras está abierta. Si HAProxy dejara conexiones ociosas abiertas hacia una instancia, ocuparía sus hilos sin usarlos y las peticiones nuevas esperarían. Por eso el *keep-alive* se usa entre los clientes y HAProxy, y hacia los APIs la conexión se cierra después de cada respuesta (en la LAN abrirla cuesta menos de 1 ms).
- **Errores propios en el formato del SPEC:** las respuestas que genera HAProxy (`503` por contrapresión o sin instancias, `504`) usan `errorfile` con el cuerpo `{"error": {"codigo": "SERVICIO_NO_DISPONIBLE", ...}}` de 6.4 y llevan `Access-Control-Allow-Origin` (con `http-after-response`), para que el navegador las vea como un `503` y no como un error de red.
- Cada HAProxy balancea entre **las dos** instancias (la local y la del par). Si un HAProxy cae, el navegador usa el otro (15.3); si una instancia cae, los dos HAProxy la sacan del balanceo.
- **Health checks:** `option httpchk GET /salud` cada 1 s; una instancia sale tras 2 fallos y vuelve tras 2 éxitos. Así una caída se detecta en unos 2 a 3 segundos.
- **Contrapresión (*backpressure*):** cada servidor tiene `maxconn` y el *frontend* tiene `timeout queue 5s`. Si la cola se llena, HAProxy responde `503` de inmediato en vez de dejar que los APIs se saturen. Este es el punto de "rechazo de peticiones" que mide la sección 23. Los valores iniciales (`maxconn` = `HILOS_HTTP` de la instancia) se ajustan con la prueba de carga.
- **Tiempos de espera:** `timeout connect 2s`, `timeout client/server 30s` en general y `10m` en el backend de subidas de Streaming.
- **Reintentos de conexión:** `retries 2` y `option redispatch 1`: si no pudo conectarse con una instancia, HAProxy repite en la otra. Es seguro para cualquier método, porque la petición no llegó.
- **DNS:** `resolvers docker` con `init-addr last,libc,none`, para que HAProxy arranque aunque las instancias todavía no existan (en `dos-nodos-local` son nombres de contenedor).
- **Métricas:** `http-request use-service prometheus-exporter` en el puerto 8404 (sección 20).

### 15.2 Reglas por API
**Usuarios (8081):** las escrituras solo las puede hacer el primario (sección 17), así que hay dos backends:
```
frontend usuarios
    bind :8081
    acl escritura method POST PUT DELETE
    acl es_login  path /usuarios/login
    use_backend usuarios_escritura if escritura !es_login
    default_backend usuarios_lectura

backend usuarios_lectura                      # GET y login: cualquiera de las dos
    balance roundrobin
    option httpchk GET /salud
    server a "${IP_NODO_A}:9081" check inter 1s fall 2 rise 2
    server b "${IP_NODO_B}:9081" check inter 1s fall 2 rise 2

backend usuarios_escritura                    # solo el primario pasa el check
    option httpchk GET /salud/escritura
    option http-buffer-request
    retry-on conn-failure 503
    retries 3
    option redispatch 1
    server a "${IP_NODO_A}:9081" check inter 1s fall 1 rise 1
    server b "${IP_NODO_B}:9081" check inter 1s fall 1 rise 1
```
- `GET /salud/escritura` responde `200` solo en la instancia que tiene el *lease* vigente; en la otra, `503`.
- Reintentar una escritura es seguro solo porque `503` en un endpoint de escritura de Usuarios **siempre** significa `NO_ES_PRIMARIO` (no se aplicó nada). Los demás fallos de Usuarios usan `500` o `502`, que HAProxy no reintenta.

**Metadata (8082):** las dos instancias son iguales (no guardan estado; el estado está en MongoDB). `balance leastconn`, check a `/salud`.

**Streaming (8083):** dos backends:
- `POST /videos` (subidas) → `streaming_subidas`, `balance leastconn`, para repartir el trabajo de transcodificación entre las dos máquinas. Las subidas **no** se reintentan (el cuerpo es grande y no se guarda en HAProxy).
- Todo lo demás → `streaming_reproduccion`, `balance roundrobin` (la optimización O6 lo cambia a afinidad por video).

### 15.3 Failover en los Clientes
Los clientes conocen **los dos** HAProxy y cambian de uno a otro si el que usan no responde.

**C++ (`ClienteHttpInterno`, cambia la sección 6.3):**
- Recibe la lista de URL de `URL_API_*`. En cada máquina, el primer elemento es el HAProxy **local** (`http://haproxy:808x`) y el segundo el del par.
- Si la conexión falla (no hubo respuesta), reintenta **la misma petición** con la siguiente URL. Una respuesta HTTP, aunque sea un error, no provoca cambio de URL.
- Recuerda la última URL que funcionó y vuelve a probar la primera cada 30 s.
- Reintenta automáticamente `GET`, `PUT`, `DELETE` y las peticiones que llevan `X-Id-Operacion` (sección 17.6). Un `POST` sin ese encabezado o un `PATCH` solo se reintentan si **la conexión ni siquiera se abrió** (`httplib::Error::Connection` o `ConnectionTimeout`): en ese caso el servidor no recibió nada y repetir no puede duplicar la operación. Si la conexión se abrió y luego falló (por ejemplo, *timeout* de lectura), no se reintentan.
- Si la URL que se volvió a probar a los 30 s sigue caída, el plazo de 30 s empieza de nuevo.
- Métricas: `cliente_http_failover_total` (peticiones repetidas con otra URL) y `cliente_http_duracion_ms` (duración vista por el cliente, con la etiqueta `persistente`). Cada llamada crea un span de cliente (`SpanKind::kClient`) y el `traceparent` que se envía es el de ese span.
- ¿Por qué el HAProxy local va primero? Si la máquina entera cae, también cae el API que hace la llamada, así que el HAProxy local solo falla solo (por ejemplo, si se detiene su contenedor). En ese caso entra el del par.

**Aplicación web (cambia la sección 12.2):**
- `config.js` trae listas: `URL_API_USUARIOS: "http://<ip-a>:8081,http://<ip-b>:8081"` (igual para los otros dos). `leerConfiguracion()` valida **cada** URL de la lista.
- `pedir(api, ruta)` (`api/http.ts`) usa la URL activa (`api/failover.ts`, una por API); si `fetch` lanza un error de red, reintenta con la siguiente y la marca como activa. Se hace para `GET`, `PUT`, `DELETE` y `POST /usuarios/login`.
- Cada intento tiene un límite de 10 s (`LIMITE_INTENTO_MS`): una máquina apagada no rechaza la conexión, la deja esperando. La cancelación del usuario (`AbortSignal`) se propaga y no se reintenta.
- `POST /usuarios` (registro) también se reintenta; si el reintento responde `409`, la web intenta `login` con las mismas credenciales y, si funciona, continúa como registrada (el primer intento sí llegó).
- La subida (`XMLHttpRequest`) no se reintenta sola: si se corta, se muestra el error y el usuario la vuelve a enviar.
- **Shaka Player:** el filtro de peticiones (sección 6.7) además reemplaza `request.uris` por la lista de URL equivalentes en los dos HAProxy, con el activo primero. Shaka prueba las URI en orden en cada reintento, así que la reproducción sigue si un HAProxy cae a mitad del video. Un filtro de respuestas marca como activo el HAProxy que respondió, para que los segmentos siguientes no esperen primero al caído. `retryParameters` (manifiesto y segmentos): 4 intentos, `connectionTimeout` de 3 s.

**Por qué no una IP virtual (keepalived/VRRP):** necesita que las máquinas compartan la red de capa 2 y red de host en Docker, lo que no funciona en Docker Desktop (Windows/Mac). El failover en el cliente funciona en cualquier sistema operativo y es fácil de demostrar. Se documenta como alternativa en el paper.

### 15.4 Modo Activo/Pasivo (temporal, durante la integración; ya no se usa)
> Las secciones 17 y 19 ya están integradas: `MODO_ACTIVO_PASIVO=0` es el valor normal en `nodo-*.env` y en `dos-nodos-local`. El modo queda solo para diagnosticar.
Mientras no estén integradas la replicación de Usuarios (17) y la de paquetes de Streaming (19), cada nodo tendría datos distintos para esos dos APIs (un usuario registrado en A no existiría en B). Para que el sistema siga siendo correcto durante esa etapa, `MODO_ACTIVO_PASIVO=1` hace que HAProxy envíe todo el tráfico de Usuarios y de Streaming a la instancia de A, con la de B marcada `backup`. Metadata, MongoDB, HAProxy y el failover en los clientes ya funcionan en activo/activo. Cuando las secciones 17 y 19 estén integradas, se pone `MODO_ACTIVO_PASIVO=0` y se usa la configuración de 15.2.

## 16. MongoDB: Replica Set

- Replica set `rs-tecflix` con tres miembros con datos: `mongo-a` (prioridad 1), `mongo-b` (prioridad 1) y `mongo-c` (prioridad 0, en C).
- **Por qué tres y por qué C con datos (y no un árbitro):** con escritura `w: "majority"` hacen falta dos miembros que **guarden** el dato. Con un árbitro (que vota pero no guarda), si A o B cae solo queda un miembro con datos y las escrituras mayoritarias se quedan esperando. Con C como miembro con datos, cualquier caída deja dos copias.
- **Prioridad 0 en C:** C vota y replica, pero nunca es primario, porque está lejos de los APIs (en la red) y puede estar cargada con la web o con k6.
- **Garantías:** todos los APIs usan `w: "majority"`, `readConcern: "majority"` y `retryWrites=true` (en `URI_MONGO`). Así una escritura confirmada no se pierde en una elección y una lectura no ve datos que luego se deshacen.
- **Elección:** si cae el primario, los otros dos eligen uno nuevo en unos 10 a 12 segundos (valor por defecto de `electionTimeoutMillis`). Durante ese tiempo, Metadata responde `502` en las escrituras y el driver reintenta las que puede. Este tiempo se mide en la prueba de failover (sección 23.6).
- **Inicialización:** `despliegue/mongo/iniciar-replica.js` se ejecuta una sola vez (`rs.initiate` con las tres IP, desde A: servicio `iniciar-replica` con el perfil `iniciar`). Es idempotente: si el replica set ya existe, no hace nada. Como `rs.initiate` exige que respondan los tres miembros, reintenta durante 2 minutos y al final espera a que haya primario.
- **Índices:** `RepositorioMongo` los crea al arrancar (como en la V1.0). Crear un índice que ya existe no hace nada, así que las dos instancias de Metadata lo pueden hacer al mismo tiempo.

## 17. API de Usuarios: Primario y Réplica

El API de Usuarios guarda sus datos en archivos locales (`usuarios.dat` e `indice.idx`, sección 11). Con dos máquinas hay dos copias de esos archivos, y hay que garantizar tres cosas: que las dos copias digan lo mismo, que la cuota se siga verificando de forma atómica (sección 6.9) y que nunca haya dos instancias escribiendo a la vez (*split brain*).

**Solución:** en todo momento hay **un solo primario**, que es el único que escribe, y una **réplica**, que recibe cada escritura del primario antes de que este responda al cliente. Las dos atienden lecturas.

### 17.1 Roles
| Rol | Lecturas (`GET`, login) | Escrituras (registro, actualización, eliminación, `/uso`) |
|---|---|---|
| `primario` | Sí | Sí, y las replica (17.3) |
| `replica` | Sí | No: responde `503 NO_ES_PRIMARIO` |

Ninguna instancia reenvía escrituras a la otra: lo resuelve HAProxy con `/salud/escritura` (15.2). Esto evita reenvíos en bucle y deja la lógica en un solo lugar.

### 17.2 Liderazgo con *Lease* en MongoDB
El liderazgo es un documento en la colección `liderazgo` de la base `tecflix`:
```json
{"_id": "user-api", "lider": "A", "epoca": 7, "expira": ISODate("..."), "al_dia": ["A", "B"]}
```
- `epoca`: número que sube cada vez que cambia el líder. Es el *fencing token* (17.3).
- `expira`: hasta cuándo es válido el *lease*. Lo calcula **el servidor de MongoDB** (`$$NOW` + `LIDERAZGO_LEASE_SEG`), así no importa si los relojes de A y B están desfasados.
- `al_dia`: nodos que tienen **todas** las escrituras confirmadas. Solo un nodo de esta lista puede ser líder (17.4).

**Algoritmo (`GestorLiderazgo`, un hilo propio):**
1. Cada `LIDERAZGO_RENOVAR_SEG` (2 s), hace un único `findOneAndUpdate` atómico, con `w: "majority"`:
   - filtro: `_id = "user-api"` **y** (`lider = yo` **o** `expira < $$NOW`) **y** `al_dia` contiene `yo`;
   - actualización (pipeline): `expira = $$NOW + lease`; si `lider ≠ yo`, entonces `lider = yo` y `epoca = epoca + 1`.
2. Si la operación devuelve el documento con `lider = yo`, la instancia es primaria con esa `epoca`. Si no, es réplica.
3. **Auto-*fencing*:** antes de **cada** escritura, el primario comprueba que su última renovación exitosa empezó hace menos de `lease − 2 × renovar` (10 − 4 = 6 s), medido con `std::chrono::steady_clock`. Si no, se declara réplica y responde `NO_ES_PRIMARIO`.
   - El primario mide desde el momento en que **envió** la renovación, y MongoDB cuenta los 10 s desde que la **recibió**. Así el primario siempre cree que su *lease* vence antes de lo que realmente vence: nunca hay dos primarios con *lease* válido a la vez.
4. Si MongoDB no responde, el primario deja de serlo a los 6 s (paso 3) y las escrituras de usuarios se rechazan hasta que vuelva la mayoría. Las lecturas y los inicios de sesión siguen funcionando.
5. El documento se crea al arrancar si no existe (`insert` que ignora "clave duplicada"), con `lider = ""`, `epoca = 0`, `expira` en el pasado y `al_dia = ["A", "B"]`.

**Por qué MongoDB y no un algoritmo propio (Raft, Bully):** con dos nodos no hay mayoría posible sin un tercero; el replica set ya tiene tres votantes y ya resuelve las elecciones con garantías probadas. El enunciado pide que los usuarios se guarden en archivo binario con árbol B, y eso no cambia: MongoDB solo guarda **quién manda**, nunca los usuarios.

### 17.3 Replicación de Escrituras
Cada escritura en el primario sigue este orden, **dentro** del `std::mutex` de `ServicioUsuarios` (sección 11.7), para que la réplica reciba las escrituras en el mismo orden en que se aplicaron:
1. Verifica el *lease* (17.2, paso 3).
2. Aplica el cambio en sus archivos (como en la V1.0, terminando con `flush()`).
3. Incrementa su `secuencia` y la guarda en `replicacion.dat` (16 bytes: `epoca` y `secuencia`, `uint64_t` cada uno).
4. Si la réplica está en `al_dia`, le envía `POST /interno/replicacion` a `URL_PAR_USUARIOS` (con `X-Token-Interno`, *timeout* de 500 ms):
   ```json
   {"epoca": 7, "secuencia": 1234, "registro": "<RegistroUsuario de 176 bytes en base64>",
    "id_operacion": "6f1c...", "respuesta_operacion": {...}}
   ```
   Se envía el **registro binario completo** (sección 11.1) y no la operación, así la réplica no repite validaciones ni cálculos de PBKDF2: solo escribe el registro en su sitio (o lo anexa si el id es nuevo) y actualiza su índice y sus tablas.
5. La réplica acepta solo si `epoca ≥` la mayor que conoce **y** `secuencia` = la suya + 1. Responde `200`.
   - `epoca` menor: responde `409 EPOCA_OBSOLETA`. El primario que lo recibe se declara réplica de inmediato (alguien más tomó el liderazgo).
   - `secuencia` con un salto: responde `409 CONFLICTO` y se marca como "necesita instantánea" (17.4).
6. Si la réplica no confirma (*timeout*, error de red, `409` de secuencia), el primario la saca de `al_dia` en MongoDB (`w: "majority"`) **antes** de responder al cliente. Esa actualización es condicional a `lider = yo` y `epoca = la mía`, para que un primario viejo nunca modifique el documento del nuevo. Si tampoco puede escribir en MongoDB, se declara réplica y responde `503 NO_ES_PRIMARIO`. Esa escritura queda solo en su disco, pero se descarta cuando el nodo se resincroniza (17.4), y el cliente la puede reintentar con el mismo `X-Id-Operacion` (17.6).
7. Responde al cliente.

**Garantía:** toda escritura confirmada al cliente está en las dos copias, o la otra copia está fuera de `al_dia` y no puede ser líder. Por eso un cambio de líder nunca pierde una escritura confirmada.

Costo: cada escritura espera un viaje de ida y vuelta en la LAN (alrededor de 1 ms) con el mutex tomado. Es aceptable porque las escrituras de usuarios son poco frecuentes comparadas con las lecturas; la métrica `replicacion_usuarios_duracion_ms` lo confirma en la prueba de carga.

### 17.4 Resincronización (Instantánea)
Una instancia se resincroniza **siempre** que arranca, cuando deja de ser primaria y cuando la réplica detecta un salto de secuencia. Nunca se confía en los archivos locales de un nodo que pudo quedarse atrás o adelantarse.
1. La instancia se pone en rol `replica` y responde lecturas con lo que tiene. (Opción conservadora, configurable: no pasar el check de `/salud` hasta terminar.)
2. Pide `GET /interno/instantanea` al primario (vía `URL_PAR_USUARIOS`). El primario, con el mutex de `ServicioUsuarios` tomado, responde un flujo con `epoca`, `secuencia`, la tabla de operaciones recientes (17.6) y el contenido de `usuarios.dat`. No envía `indice.idx`: cada nodo construye su propio índice.
3. La réplica escribe todo en `usuarios.dat.nuevo`, lo renombra sobre `usuarios.dat` (operación atómica del sistema de archivos), borra `indice.idx` y reabre `RepositorioArchivo`. La recuperación de la sección 11.7 reconstruye el índice insertando cada registro.
4. Desde que el primario empieza a enviar la instantánea, guarda las replicaciones nuevas en una **bitácora** (las últimas 10 000 del mandato actual). La réplica, después de aplicar la instantánea, llama `POST /interno/instantanea/confirmar` con `{"nodo", "secuencia"}`; el primario, con su mutex tomado, le envía en orden las replicaciones posteriores a esa secuencia y la vuelve a agregar a `al_dia`. Si la bitácora ya no las tiene todas, responde `409` y la réplica pide otra instantánea. Una replicación repetida (misma época y secuencia ya aplicada) se acepta sin aplicarla de nuevo.
5. Si no hay primario (por ejemplo, arranque en frío de las dos máquinas), la instancia que está en `al_dia` toma el liderazgo con sus archivos; la otra espera y se resincroniza con ella.

Tamaño: 176 bytes por usuario; 10 000 usuarios son 1,7 MB. Una instantánea completa es más simple y más fácil de probar que enviar solo las diferencias, y a esta escala tarda menos de un segundo.

### 17.5 Casos de Falla del API de Usuarios
| Qué pasa | Qué hace el sistema | Escrituras | Lecturas |
|---|---|---|---|
| Cae la réplica | El primario la saca de `al_dia` en la primera escritura que falla | Siguen (sin copia) | Siguen en el primario |
| Cae el primario, réplica al día | Su *lease* vence (≤ 10 s); la réplica lo toma con `epoca + 1` | Se rechazan unos 10 a 12 s; HAProxy reintenta las que llegan en ese tiempo | Siguen en la réplica |
| Cae el primario, réplica fuera de `al_dia` | Nadie puede ser líder hasta que vuelva el primario | Se rechazan (`503`) | Siguen (pueden estar desactualizadas) |
| Se corta la red entre A y B, MongoDB alcanzable | El primario saca a la réplica de `al_dia` y sigue | Siguen | Siguen |
| El primario no alcanza la mayoría de MongoDB | Deja de ser primario a los 6 s | Se rechazan | Siguen |
| Vuelve un nodo caído | Se resincroniza con instantánea (17.4) | — | — |

### 17.6 Idempotencia de `/uso` y Reintentos
- Streaming genera un UUID por **cada** reserva o liberación de cuota y lo envía como `X-Id-Operacion` en `POST /usuarios/{id}/uso`. Si no recibe respuesta, reintenta hasta 3 veces (esperas de 200, 400 y 800 ms) **con el mismo id**.
- El primario guarda en memoria una tabla `id_operacion → respuesta` de los últimos 10 minutos (máximo 100 000 entradas). Si llega un id que ya aplicó, devuelve la misma respuesta sin volver a sumar.
- La tabla se replica junto con cada escritura (17.3) y viaja en la instantánea (17.4), así un nuevo primario también reconoce las operaciones que aplicó el anterior.
- Sin esta regla, un reintento después de un *timeout* podría reservar la cuota dos veces, o liberar dos veces la de un video borrado.

### 17.7 Endpoints Internos Nuevos
| Método | Ruta | Descripción |
|---|---|---|
| `GET` | `/salud/escritura` | `200` si es primario con *lease* vigente; `503` si no. Solo para HAProxy, sin autenticación, sin datos |
| `POST` | `/interno/replicacion` | Sección 17.3. `X-Token-Interno` |
| `GET` | `/interno/instantanea` | Sección 17.4. `X-Token-Interno`. Solo responde el primario: `{"epoca", "secuencia", "operaciones", "datos"}` con `usuarios.dat` en base64 |
| `POST` | `/interno/instantanea/confirmar` | Sección 17.4, paso 4. `X-Token-Interno`. `{"nodo", "secuencia"}` → `204` |

### 17.8 Diseño de Clases (`tecflix::usuarios`)
- `IAlmacenLiderazgo` / `AlmacenLiderazgoMongo`: lee y renueva el documento de 17.2. Es la única clase de Usuarios que conoce MongoDB (`mongocxx`).
- `GestorLiderazgo`: hilo de renovación, rol actual, `epoca`, `puedeEscribir()` (auto-*fencing*) y quitar o agregar nodos a `al_dia`. Recibe el almacén y un reloj monotónico inyectados, para probar los tiempos sin esperar.
- `IClientePar` / `ClienteParHttp`: envía replicaciones y pide instantáneas al par.
- `Replicador`: secuencia, `replicacion.dat`, cola de replicaciones durante una instantánea y la aplicación de replicaciones en la réplica (validación de época y secuencia).
- `TablaOperaciones`: `id_operacion → respuesta`, con vencimiento a los 10 minutos. Segura entre hilos.
- `ServicioUsuarios` (cambia): recibe el `GestorLiderazgo` y el `Replicador` por el constructor y los usa en cada escritura (17.3). Sus reglas de negocio no cambian.
- `RepositorioArchivo` (cambia): agrega `aplicarRegistro(const RegistroUsuario&)` (para la réplica), `exportar(std::ostream&)` y `reemplazarCon(const std::filesystem::path&)` (para las instantáneas).
- `ControladorUsuarios` (cambia): rutas de 17.7 y el código `503 NO_ES_PRIMARIO`.
- **Pruebas:** `GestorLiderazgo` con un almacén falso y un reloj manual (adquirir, renovar, perder el *lease*, auto-*fencing*, cambio de época); `Replicador` con un par falso (orden, salto de secuencia, época obsoleta, *timeout* → sale de `al_dia`); prueba con dos `ServicioUsuarios` reales en carpetas temporales conectados por HTTP real (escribir en uno, leer en otro, matar el primario, cambio de líder, resincronización); muchos hilos reservando cuota con reintentos y el mismo `id_operacion` (nunca se cuenta dos veces); `AlmacenLiderazgoMongo` contra el MongoDB del CI.

## 18. API de Metadata en la V2.0

Metadata no guarda estado propio: todo está en MongoDB. Para tener redundancia basta con dos instancias detrás de HAProxy (15.2) y el replica set (16). El driver `mongocxx` sigue al primario solo cuando hay una elección.

**Cambios al modelo (amplía la sección 7.1):**
| Campo | Tipo | Notas |
|---|---|---|
| `nodos` | array<string> | Máquinas que tienen el paquete DASH completo (`["A"]`, `["A", "B"]`). Se actualiza con `$addToSet` y `$pull` |
| `nodo_procesando` | string | Máquina que está transcodificando el video (solo con `estado = "procesando"`) |
| `latido_procesamiento` | date | Última señal de vida de esa transcodificación (sección 19.4). Se asigna con la hora del servidor de MongoDB |

Ninguno de estos campos se devuelve en el listado público ni se puede cambiar con `PUT` (sigue la regla de 7.2).

**Cambios a los endpoints (amplía la sección 7.2):**
| Método | Ruta | Autenticación | Descripción |
|---|---|---|---|
| `PATCH` | `/videos/{id}` | interno | Acepta además `agregar_nodo`, `quitar_nodo`, `nodo_procesando` y `latido: true` |
| `GET` | `/interno/videos?estado=&falta_nodo=&latido_antes=&pagina=&limite=` | interno | Listado para la reconciliación de Streaming (19.4). Sin filtro de visibilidad |

**Transición nueva:** `procesando → error` también la puede hacer la reconciliación, con un `PATCH` condicional (`estado = "procesando"` **y** `latido_procesamiento < límite`): `{"estado": "error", "mensaje_error": "...", "solo_si_latido_antes_seg": 300}`. El límite se calcula con la hora del servidor de MongoDB (`$$NOW`); un documento sin latido usa `fecha_carga`. Al crearse, el video recibe `latido_procesamiento = fecha_carga` y el `nodo_procesando` que envía Streaming. `GET /videos/{id}` con `X-Token-Interno` y sin `X-Usuario-Id` es la consulta interna (sin visibilidad, con `nodos`); el `PATCH` interno responde también con los campos internos. Si otra instancia ya lo hizo, responde `409` y la segunda no hace nada; así nunca se libera la cuota dos veces.

## 19. API de Streaming en la V2.0

Las instancias de Streaming no comparten disco. Cada máquina tiene su propio `DIR_VIDEOS` y los paquetes DASH se copian entre ellas.

### 19.1 Copia de Paquetes entre Nodos (replicación por *pull*)
1. Al terminar de transcodificar bien (sección 6.6, paso 7), el nodo X envía a Metadata `PATCH` con `estado = "listo"` y `agregar_nodo = X` (junto con los campos de la V1.0). El video ya se puede reproducir.
2. Luego avisa al par: `POST /interno/videos/{id}/replicar` (a `URL_PAR_STREAMING`, sin esperar a que termine).
3. El par descarga el paquete de X:
   - `GET /interno/videos/{id}/paquete` devuelve la lista de archivos con sus tamaños;
   - `GET /interno/videos/{id}/archivos/{nombre}` para cada uno, en flujo (nunca entero en memoria).
   - Escribe en `<DIR_VIDEOS>/.replicando/{id}/`, verifica que estén todos con su tamaño y luego **renombra** la carpeta a `<DIR_VIDEOS>/{id}/`. Así nunca se sirve un paquete a medias.
4. Al terminar, el par envía `PATCH` con `agregar_nodo = <par>`.
5. Si el aviso del paso 2 se pierde (el par estaba caído), la reconciliación (19.4) lo recupera.

**Por qué *pull* y no *push*:** el mismo mecanismo sirve para la copia normal y para ponerse al día cuando un nodo vuelve: el que no tiene el video lo pide. Solo hay un camino de código que probar.

**Costo:** el doble de disco (cada video está en las dos máquinas) y tráfico de LAN después de cada transcodificación. Es el precio de que la reproducción siga si cae una máquina.

### 19.2 Reproducción en un Nodo sin el Video
Puede pasar en los segundos entre el paso 1 y el 4 de 19.1. Si la verificación de la sección 6.7 dice que el video está `listo` pero la carpeta no existe en el disco local:
- si el par está en `nodos`, el nodo pide el archivo al par (`GET /interno/videos/{id}/archivos/{nombre}`) y lo sirve en flujo (*proxy* de lectura). No lo guarda: la copia completa la hace 19.1;
- si no, responde `502` (`SERVICIO_NO_DISPONIBLE`, el código de la tabla 6.4) y el reproductor reintenta (con la otra URL, 15.3).
- Si este nodo ya tiene el paquete completo y el archivo no está, el archivo no existe: `404`.

### 19.3 Eliminación (cambia la sección 6.8)
Igual que en la V1.0, y además, después de borrar su carpeta, el nodo envía `DELETE /interno/videos/{id}` al par para que borre la suya. Si el par no responde, no es un error: la reconciliación del par borra después las carpetas que ya no existen en Metadata (19.4). Como el registro de Metadata se borra primero, el video deja de ser visible en los dos nodos de inmediato.

### 19.4 Reconciliación (`Reconciliador`)
Un hilo que corre al arrancar y luego cada 60 s. Todas sus acciones son idempotentes, así que pueden correr en los dos nodos a la vez sin coordinarse:
1. **Paquetes faltantes:** pide a Metadata los videos `listo` cuyo `nodos` no incluye este nodo (`falta_nodo`) y los copia del par (19.1, paso 3).
2. **Carpetas huérfanas:** para cada carpeta de `DIR_VIDEOS` con más de 10 minutos de antigüedad, si Metadata responde `404` para ese id, la borra. (La antigüedad evita borrar una subida que todavía no tiene registro.)
3. **Transcodificaciones interrumpidas:** mientras transcodifica, el nodo envía `PATCH` con `latido: true` cada 30 s. La reconciliación busca videos `procesando` con `latido_procesamiento` de hace más de 5 minutos (su nodo murió a la mitad), los pasa a `error` con `mensaje_error = "El servidor que procesaba el video se detuvo; vuelva a subirlo"` mediante el `PATCH` condicional de la sección 18 y, **solo si ese `PATCH` tuvo éxito**, libera la cuota con un `X-Id-Operacion` derivado del id del video (así, aunque se repita, se libera una sola vez).
   - El original no se replica (pesa mucho y solo sirve mientras se transcodifica), por eso el usuario tiene que volver a subir el video. Se acepta como limitación documentada.
4. **Archivos temporales:** borra `.subidas/*.part` y `.replicando/*` con más de 1 hora.

Métrica: `reconciliacion_acciones_total` con la etiqueta `accion` (`copia`, `huerfano`, `interrumpido`, `temporal`).

### 19.5 Endpoints Internos Nuevos (todos con `X-Token-Interno`)
| Método | Ruta | Descripción |
|---|---|---|
| `POST` | `/interno/videos/{id}/replicar` | Encola la copia del paquete desde el par. `202` |
| `GET` | `/interno/videos/{id}/paquete` | `{"archivos": [{"nombre", "bytes"}]}`. `404` si no lo tiene completo |
| `GET` | `/interno/videos/{id}/archivos/{nombre}` | El archivo, en flujo. Mismas validaciones de nombre que 8.4 |
| `DELETE` | `/interno/videos/{id}` | Borra la carpeta local. `204` aunque no existiera |

### 19.6 Diseño de Clases (`tecflix::streaming`)
- `IClientePar` / `ClienteParHttp`: los endpoints de 19.5 hacia el par.
- `ReplicadorPaquetes`: cola propia con un hilo (distinta del `PoolTranscodificacion`, para que copiar no espere detrás de una transcodificación), descarga, verificación y renombrado atómico.
- `Reconciliador`: los cuatro pasos de 19.4. Recibe los clientes, el `GestorAlmacenamiento` y un reloj inyectados.
- `IClienteMetadata` (cambia): agrega `listarInternos(filtro)`, `agregarNodo`, `quitarNodo`, `latido` y `marcarInterrumpido` (el `PATCH` condicional).
- `ClienteUsuariosHttp` (cambia): `X-Id-Operacion` y los reintentos de 17.6.
- `ServicioStreaming` (cambia): latido durante la transcodificación, aviso al par, lectura desde el par (19.2) y eliminación en el par (19.3).
- **Pruebas:** `ReplicadorPaquetes` con dos carpetas temporales y un par HTTP real (copia completa, archivo truncado, par caído a la mitad: no queda carpeta a medias); `Reconciliador` con *mocks* (cada uno de los cuatro casos y su idempotencia); lectura desde el par.

## 20. Telemetría y Dashboard en la V2.0

- **Collector por máquina:** cada API envía a su `otel-collector` local. Cada collector reenvía los traces y las métricas a los **dos** Aspire (A y B) y expone sus métricas en el puerto 8889. Si un Aspire no responde, el collector descarta esos datos y sigue con el otro.
- **Prometheus en A y en B:** cada uno lee los **dos** collectors y los **dos** HAProxy (puerto 8404). Así el dashboard sigue funcionando si cae una máquina; los datos de la máquina caída simplemente dejan de llegar (y eso se ve en el dashboard).
- **Etiqueta de nodo:** los APIs publican `service.instance.id = NODO_ID`; en Prometheus aparece como etiqueta, para comparar A con B en cualquier métrica.
- **Prometheus con escritura remota** (`--web.enable-remote-write-receiver`) para que k6 envíe sus resultados (sección 23.5) y se vean junto a las métricas del sistema.

**Métricas nuevas:**
| Métrica | API | Qué muestra |
|---|---|---|
| `liderazgo_es_primario` (gauge 0/1) | Usuarios | Quién es primario en cada momento |
| `liderazgo_cambios_total`, `liderazgo_epoca` | Usuarios | Cambios de líder |
| `replicacion_usuarios_duracion_ms` (histograma) | Usuarios | Costo de replicar cada escritura |
| `replicacion_usuarios_fallos_total` | Usuarios | Réplicas que salieron de `al_dia` |
| `operaciones_repetidas_total` | Usuarios | Reintentos detectados por `X-Id-Operacion` |
| `paquetes_replicados_total`, `replicacion_paquetes_duracion_seg`, `replicaciones_paquetes_pendientes` | Streaming | Copia de videos entre nodos |
| `lecturas_desde_par_total` | Streaming | Segmentos servidos con *proxy* desde el par (19.2) |
| `reconciliacion_acciones_total` (`accion`) | Streaming | Sección 19.4 |
| `cache_autorizacion_total` (`resultado` = `acierto`/`fallo`) | Streaming | Optimización O1 |
| `btree_cache_total` (`resultado`) | Usuarios | Optimización O3 |
| `haproxy_backend_*`, `haproxy_server_status` | HAProxy | Instancias activas, cola, `503` por contrapresión |

`docs/dashboard.md` agrega consultas para: estado de cada instancia según HAProxy, peticiones por nodo, quién es primario, tasa de `503` de HAProxy y tasa de aciertos de cada caché.

## 21. Tabla de Modos de Falla

Resumen para la defensa: qué pasa si se cae cada pieza, con el resto funcionando.

| Cae | Detección | Efecto para el usuario | Recuperación |
|---|---|---|---|
| Máquina A completa | HAProxy de B en ~2 s; navegador al primer error de red | Las escrituras de usuarios se rechazan hasta ~12 s si A era primario; las de Metadata, ~10 a 12 s (elección de MongoDB). Subidas en curso hacia A fallan; videos que A estaba transcodificando pasan a `error` a los 5 min (19.4). Reproducción sigue | Automática. Al volver, A se resincroniza (17.4) y copia los videos que le faltan (19.4) |
| Máquina B completa | Igual que A | Igual que A | Igual que A |
| Máquina C | — | La web no carga hasta levantarla en A o B (fuera del alcance: el enunciado excluye la web). Los APIs siguen (A y B son mayoría en MongoDB) | Manual: `docker compose up web-app` en otra máquina |
| Un HAProxy | El navegador y `ClienteHttpInterno` al primer error de conexión | Ninguno visible (un reintento) | Automática |
| Una instancia de un API | Health check de los dos HAProxy, ~2 s | Peticiones en vuelo a esa instancia fallan; las siguientes van a la otra | Automática |
| El primario de MongoDB | Driver de MongoDB | Escrituras de Metadata y renovación de *lease* esperan la elección (~10 a 12 s) | Automática |
| La red entre A y B (MongoDB alcanzable desde ambos) | Replicación falla | Ninguno; la réplica sale de `al_dia` y las copias de videos esperan | Automática al volver la red |
| Disco lleno en un nodo de Streaming | `/salud` → `503` | HAProxy deja de enviarle tráfico | Manual |

## 22. Optimizaciones de Rendimiento

### 22.1 Método
1. Ejecutar los escenarios de la sección 23 contra el tag `v1.0` (una máquina) y guardar los resultados como **línea base**.
2. Para cada optimización, confirmar en el dashboard el síntoma indicado. Si no aparece, se documenta y se reemplaza por otra (la lista tiene 7 para tener margen; se exigen 5).
3. Implementar con su interruptor, medir **con el interruptor en `0` y en `1`** con el mismo ejecutable, el mismo escenario y la misma máquina (tres repeticiones, se reporta la mediana).
4. Guardar los resultados en `docs/rendimiento/` (sección 23.7).

### 22.2 Lista
| # | Optimización | Síntoma esperado en el dashboard V1.0 | Cambio | Interruptor | Cómo se compara |
|---|---|---|---|---|---|
| O1 | **Caché de autorización en Streaming** (ya prevista en 6.7) | Cada segmento genera un `GET /videos/{id}` a Metadata; en Aspire, el span de Metadata domina la latencia de cada segmento | `CacheAutorizacion`: LRU de `(id_video, id_usuario) → InfoVideo`, máximo 10 000 entradas, vigencia `CACHE_AUTORIZACION_SEG` (5 s). Solo se guardan respuestas `listo` y `404`. Se aplica con el decorador `ClienteMetadataConCache : IClienteMetadata` (`ServicioStreaming` no cambia); `eliminar` y `actualizarProcesamiento` borran las entradas del video. Ventana aceptada: un cambio de visibilidad o un borrado hecho en el otro nodo tarda hasta 5 s en verse (tras un borrado los archivos ya no existen, así que responde `404` igual) | `CACHE_AUTORIZACION_SEG=0` | Latencia p95 de segmentos, peticiones por segundo a Metadata, `cache_autorizacion_total` |
| O2 | **Conexiones persistentes entre APIs** | `ClienteHttpInterno` crea un `httplib::Client` (una conexión TCP nueva) por llamada | Un `httplib::Client` con *keep-alive* por hilo y por URL (`thread_local`), reutilizado entre llamadas. Si una llamada falla, esa conexión se descarta. Se usa **solo detrás de HAProxy** (que cierra hacia los APIs, 15.1): sin HAProxy, cada conexión ociosa ocuparía un hilo del API de destino; por eso `docker-compose.yml` (desarrollo, sin HAProxy) la apaga | `CONEXIONES_PERSISTENTES=0` | `cliente_http_duracion_ms` por `persistente`, spans de cliente en Aspire; latencia de subida y de segmentos |
| O3 | **Caché de nodos del árbol B** | `btree_lecturas_disco_total / búsquedas` ≈ altura del árbol en cada búsqueda | LRU de `CACHE_BTREE_NODOS` nodos (por defecto 256) en `BTreeIndex`, indexado por offset; escritura directa (*write-through*), así nunca queda desactualizado y el archivo es idéntico byte a byte con o sin caché. `btree_lecturas_disco_total` sigue contando solo lecturas reales del disco. Ya está protegido por el mutex del repositorio. Al reemplazar los archivos (instantánea, 17.4) se crea un `BTreeIndex` nuevo, con la caché vacía | `CACHE_BTREE_NODOS=0` | `btree_lecturas_disco_total`, `btree_cache_total`, `btree_busqueda_duracion_ms`, latencia de `GET /usuarios/{id}` |
| O4 | **Índices compuestos para el listado** | `mongo_consulta_duracion_ms` del listado crece con el número de videos; `explain()` muestra `SORT` en memoria y `totalDocsExamined` ≫ `nReturned`. Causa probable: la consulta usa la collation `es` y MongoDB no puede usar para comparar textos un índice con otra collation, así que el `{visibilidad, estado}` de la V1.0 (collation simple) no le sirve a la rama pública del `$or` | Seis índices con nombre (`listado_<publico\|autor>_<campo>`), **todos con la collation `es`**: `{visibilidad, estado, <campo>, _id}` y `{autor_id, <campo>, _id}` para `fecha_carga`, `titulo` y `autor_nombre`. Cada rama del `$or` se recorre ya ordenada y MongoDB las mezcla (`SORT_MERGE`). Con el interruptor en `0`, `asegurarIndices()` los **borra**, para medir la V1.0 con los mismos datos | `INDICES_LISTADO_V2=0` | `docs/rendimiento/explain-listado.js` (`explain("executionStats")`: etapas, `totalDocsExamined`, `nReturned`) antes y después, `mongo_consulta_duracion_ms` con 10 000 videos sembrados |
| O5 | **Hilos HTTP y contrapresión** | Con carga, `http_duracion_ms` sube mucho más que el tiempo real de trabajo (las peticiones esperan un hilo libre de `httplib`) | `HILOS_HTTP` configurable (`new_task_queue`) y `maxconn` de HAProxy alineado, para que el exceso espere en HAProxy y no en el API | `HILOS_HTTP` = valor por defecto de `httplib` | Curva latencia vs. usuarios concurrentes; punto de rechazo |
| O6 | **Afinidad por video en HAProxy** | Con dos nodos, la tasa de aciertos de O1 baja a la mitad, porque los segmentos de un mismo video alternan entre nodos | Backend `streaming_reproduccion` con `balance uri depth 2` y `hash-type consistent`: todos los segmentos de un video van al mismo nodo (si cae, se reparten en el otro) | `AFINIDAD_VIDEO=0` (bloque `.if` del mismo `haproxy.cfg`) | `cache_autorizacion_total`, latencia p95 de segmentos con dos nodos |
| O7 | **Compresión del listado** (opcional) | Respuestas grandes de `GET /videos` con `limite=50` | `gzip` (zlib) en respuestas `application/json` de 1 KB o más si el cliente envía `Accept-Encoding: gzip`, en el *post-routing* de `ServidorHttp`. No se usa `CPPHTTPLIB_ZLIB_SUPPORT`: httplib compara el `Content-Type` completo y no reconoce `application/json; charset=utf-8`, y además no se podría apagar en tiempo de ejecución | `COMPRIMIR_RESPUESTAS=0` | Bytes transferidos y latencia del listado |

**No se optimiza:** las 100 000 iteraciones de PBKDF2 del inicio de sesión (sección 11.6). Es lento a propósito, por seguridad. La prueba de carga lo mide y lo reporta como límite conocido (el inicio de sesión es la operación más cara por CPU), pero no se reduce.

### 22.3 Pruebas
Cada caché tiene pruebas de: acierto, fallo, vencimiento (con reloj inyectado), expulsión LRU al llenarse, invalidación, y que con el interruptor en `0` el comportamiento es exactamente el de la V1.0. Para O3 se repiten las pruebas del árbol B de la sección 11.10 con la caché activa (deben dar la misma estructura y los mismos resultados).

## 23. Pruebas de Carga

### 23.1 Herramienta
**k6** (Grafana), scripts en JavaScript dentro de `pruebas-carga/`. Se eligió porque simula usuarios concurrentes (VUs) con escenarios, tiene umbrales (*thresholds*) que marcan una prueba como fallida y puede enviar sus resultados a Prometheus. k6 **siempre** se ejecuta desde una máquina distinta a A y B (D, o C si no hay D), para no competir por CPU con los APIs.

### 23.2 Datos de Prueba
`pruebas-carga/sembrar.js` (se ejecuta una vez antes de cada serie) crea:
- 500 usuarios (`carga_0001` … `carga_0500`, misma clave). Se crean antes porque registrar cuesta un PBKDF2 por usuario;
- 50 videos públicos `listo`, de 60 s a 720p, subidos por el flujo normal. El video se genera con `ffmpeg -f lavfi -i testsrc2` (no se guardan videos en el repositorio, igual que en 8.5);
- para O4, `sembrar-metadata.js` inserta además 10 000 documentos directamente en MongoDB.

Cada serie empieza con los mismos datos (`docker compose down -v` y volver a sembrar), para que los resultados se puedan comparar.

### 23.3 Escenarios
| Script | Simula | Cada VU hace |
|---|---|---|
| `navegacion.js` | Usuario que mira el catálogo | `login` una vez; luego, en ciclo: listado (orden y página al azar), detalle, cuota; pausa de 1 a 3 s |
| `reproduccion.js` | Espectador | Elige un video, pide el manifiesto y luego los segmentos **a ritmo real** (uno cada 4 s, la duración del segmento). Variante `SIN_PAUSA=1` para estrés |
| `subidas.js` | Usuarios subiendo videos | Sube un video de 5 MB, mide el `202` y espera hasta `listo` (consultando cada 3 s); al final lo borra |
| `cuota-concurrente.js` | Prueba de corrección | 20 VUs del **mismo** usuario suben a la vez, repartidos entre A y B, con la cuota casi llena. Al final, `usado_bytes ≤ cuota_bytes` y coincide con la suma de los videos que quedaron |
| `mixto.js` | Uso real | 70 % navegación, 25 % reproducción, 5 % subidas (escenarios de k6 en paralelo) |

### 23.4 Perfiles de Carga
- **Escalonado** (para encontrar límites): `ramping-vus` con escalones de 10, 25, 50, 100, 200, 400 y 800 VUs, de 2 minutos cada uno. Se detiene solo si los errores superan el 10 % (`abortOnFail`).
- **Sostenido:** 10 minutos al 80 % del límite encontrado, para ver si se degrada con el tiempo (memoria, cola de transcodificación, disco).
- **Pico:** de 10 a 400 VUs en 10 s y de vuelta, para ver cómo se recupera.

### 23.5 Criterios y Configuraciones
**Umbrales** (en cada script):
- navegación: `p(95) < 500 ms`;
- segmentos: `p(95) < 1000 ms` (bastante menos que los 4 s de un segmento, para que el reproductor no se quede sin datos);
- errores (`http_req_failed`) `< 1 %`.

**Definiciones que se reportan:**
- **Límite de capacidad:** el mayor escalón que cumple todos los umbrales.
- **Punto de degradación:** el primer escalón en que la p95 supera el doble de la p95 del escalón de 10 VUs.
- **Punto de rechazo:** el primer escalón con más de 1 % de respuestas `503` de HAProxy (contrapresión, 15.1) o de errores de conexión.
- Para cada escalón: peticiones por segundo, p50/p95/p99, tasa de error y CPU y memoria de cada máquina (desde Prometheus o `docker stats`).

**Configuraciones** (mismo hardware, mismos datos, mismo ejecutable):
| Config. | Descripción |
|---|---|
| **V1** | Tag `v1.0`, una máquina, sin HAProxy. Línea base |
| **C1** | V2.0 con un solo nodo: B apagado y HAProxy de A con los servidores de B en `disabled` |
| **C2** | V2.0 con los dos nodos |

Comparar C1 con C2 da el beneficio de la segunda máquina; comparar V1 con C1 da el costo de la redundancia (replicación, HAProxy) y el efecto de las optimizaciones.

Los resultados de k6 se envían a Prometheus (`k6 run --out experimental-prometheus-rw`) para ver en la misma gráfica la carga y la reacción de cada componente.

### 23.6 Prueba de Failover bajo Carga
1. `mixto.js` al 50 % del límite de C2, durante 10 minutos.
2. Al minuto 3, apagar A por completo (`docker compose stop` o desconectar el cable de red, que es más realista).
3. Al minuto 7, encender A de nuevo.
4. Medir: errores durante la transición, segundos hasta que la tasa de error vuelve a 0, tiempo de elección de MongoDB, tiempo hasta el nuevo primario de Usuarios (`liderazgo_cambios_total`), tiempo de resincronización de A y videos copiados por la reconciliación.
5. Repetir apagando B, y apagando el primario de MongoDB.

### 23.7 Documentación de Resultados
- `pruebas-carga/README.md`: cómo instalar k6, cómo sembrar y cómo ejecutar cada escenario y configuración (comandos exactos).
- `docs/rendimiento/<fecha>-<escenario>-<config>.json`: salida de `k6 --summary-export`.
- `docs/rendimiento/maquinas.md`: CPU, RAM, disco, sistema operativo y red de cada máquina.
- `docs/rendimiento/resultados.md`: tablas con los números de 23.5 y 23.6 y capturas del dashboard. **El análisis y las conclusiones los escribe el equipo en el paper**, sin ayuda de AI (lo exige el enunciado); este archivo solo guarda los datos.

## 24. Integración Continua y Entrega (amplía la sección 10)

Se mantiene `.github/workflows/ci.yml` con un *job* por componente. La V2.0 agrega:

| Job | Qué hace |
|---|---|
| `user-api` (cambia) | Instala `libmongoc-dev` y levanta `mongo:7` como servicio (para `AlmacenLiderazgoMongo`). Sigue exigiendo 90 % de cobertura, ahora incluyendo las clases de la sección 17 |
| `metadata-api`, `streaming-api`, `web-app` | Igual que la V1.0, con las clases nuevas dentro de la cobertura |
| `funcionales` | `needs` los cuatro anteriores. `despliegue/ci-levantar.sh` construye las imágenes **a partir de los ejecutables que acaban de pasar las pruebas** (`Dockerfile.release`: imagen de ejecución mínima + el binario descargado del *artifact*), levanta `despliegue/dos-nodos-local.compose.yml` (sección 25.1) con ellas y espera a que haya primario de Usuarios. Ejecuta Playwright (con Google Chrome, que trae H.264) incluida la prueba de failover. Publica el reporte HTML y los *traces* como *artifact* |
| `carga-humo` | Igual que `funcionales`, pero ejecuta cada script de k6 con 5 VUs durante 30 s. **No** mide rendimiento (el runner de GitHub no es representativo); solo verifica que los scripts siguen funcionando |
| `imagenes` | `needs: [funcionales, carga-humo]`, solo en `push`. Construye las mismas imágenes y las publica en `ghcr.io/<dueño>/tecflix-<componente>` con la etiqueta del commit y, en `main` y `v2`, `latest` (con un tag, también el nombre del tag) |
| `release` | Solo con tags `v2.*`. Crea un *GitHub Release* con los ejecutables (`.tar.gz` por API), `despliegue/` completo y la versión de las imágenes. Es lo que se descarga en la revisión |

**Ejecución en la revisión:** en A, B y C se descarga `despliegue/` del Release, se completa `nodo-a.env`, `nodo-b.env` o `web.env` y se ejecuta `docker compose -f nodo.compose.yml --env-file nodo-a.env up -d`. Las imágenes vienen de GHCR, así que no se compila nada en la revisión y lo que corre es exactamente lo que pasó el CI.

## 25. Pruebas Funcionales (Playwright)

### 25.1 Entorno
- Proyecto aparte en `pruebas-funcionales/` (TypeScript, `@playwright/test`), con su propio `package.json`.
- `despliegue/dos-nodos-local.compose.yml` simula A y B en una sola máquina (dos redes de Docker, dos de cada API, dos HAProxy y un replica set de tres miembros). **Solo para el CI y para desarrollo**; la revisión usa máquinas reales (sección 14).
- `CUOTA_POR_DEFECTO_BYTES` pequeña (20 MB) en ese entorno, para probar la cuota excedida sin archivos enormes.
- Los videos de prueba se generan en `globalSetup` con `ffmpeg -f lavfi` (5 s, 360p).
- Selectores por rol y etiqueta (`getByRole`, `getByLabel`), que ya existen por la sección 12.5. No se agregan `data-testid` salvo donde no haya otra forma.
- Navegador: Chromium. Cada prueba crea sus propios usuarios (nombres aleatorios) para que se puedan ejecutar en paralelo.

### 25.2 Casos
| Archivo | Casos |
|---|---|
| `ingreso.spec.ts` | Registro e inicio automático de sesión; inicio de sesión con clave incorrecta (mensaje del API); nombre repetido (`409`); validaciones del cliente; cerrar sesión; ruta protegida redirige a `/ingresar` |
| `videos.spec.ts` | Subir un video → aparece `procesando` → pasa a `listo`; reproducir (el `<video>` avanza: `currentTime > 1`); editar título y etiquetas; eliminar con confirmación; la cuota baja al subir y sube al eliminar |
| `visibilidad.spec.ts` | Video privado: otro usuario no lo ve en la lista ni en `/videos/:id` (mensaje de "no existe o no tienes acceso"); al hacerlo público, sí lo ve; no ve "Editar" ni "Eliminar" |
| `listado.spec.ts` | Orden por título, autor y fecha en los dos sentidos; paginación y cambio de tamaño de página (vuelve a la página 1) |
| `cuota.spec.ts` | Archivo más grande que la cuota: aviso antes de enviar; dos subidas que juntas superan la cuota: una es rechazada con el mensaje del API |
| `failover.spec.ts` | Con la sesión iniciada, se detiene el HAProxy de A (`docker compose stop`): la lista y la reproducción siguen; se detiene el `user-api` primario: después de unos segundos se puede iniciar sesión y subir. Solo corre si `TECFLIX_PRUEBAS_FAILOVER=1` (en el CI sí) |

## 26. Estructura del Repositorio en la V2.0 (amplía la sección 10)
```
tecflix-project/
├── SPEC.md
├── docker-compose.yml                 (V1.0: una máquina, se conserva para desarrollo)
├── despliegue/
│   ├── nodo.compose.yml               (A y B)
│   ├── web.compose.yml                (C: web-app + mongo-c)
│   ├── dos-nodos-local.compose.yml    (CI y desarrollo)
│   ├── nodo-a.env.ejemplo, nodo-b.env.ejemplo, web.env.ejemplo
│   ├── haproxy/haproxy.cfg            (O6 y 15.4 con bloques .if), haproxy/errores/503.http, 504.http
│   ├── mongo/iniciar-replica.js
│   ├── otel/otel-collector.yaml       (envía a los dos Aspire, 20)
│   ├── prometheus/prometheus.plantilla.yml, prometheus/prometheus-local.yml
│   └── README.md                      (paso a paso para montar las tres máquinas)
├── common/          (+ failover en ClienteHttpInterno, conexiones persistentes, HILOS_HTTP)
├── user-api/        (+ liderazgo, replicación, instantáneas, tabla de operaciones, caché del árbol B)
├── metadata-api/    (+ campos de nodos, endpoints internos, índices V2)
├── streaming-api/   (+ caché de autorización, replicación de paquetes, reconciliación)
├── web-app/         (+ listas de URL y failover)
├── pruebas-funcionales/   (Playwright)
├── pruebas-carga/         (k6: sembrar, escenarios, README)
└── docs/
    ├── redundancia.md     (secciones 14 a 21 explicadas con ejemplos y cómo demostrar cada falla)
    ├── rendimiento/       (datos de las secciones 22 y 23; explain-listado.js para O4)
    └── dashboard.md       (+ consultas de la sección 20)
```

### 26.1 Orden de Implementación Sugerido
Cada fase deja el sistema funcionando y termina con su PR revisado.
1. **Scripts de carga y línea base** (23): primero, contra `v1.0`, porque sin la línea base no hay "antes" para el paper.
2. **Infraestructura:** replica set de MongoDB, HAProxy, `nodo.compose.yml`, dos instancias de Metadata. Es la parte más fácil de hacer redundante y valida la red entre máquinas.
3. **Failover en los clientes** (15.3): `ClienteHttpInterno` y la web.
4. **Usuarios primario/réplica** (17): la parte más delicada; empezar por `GestorLiderazgo` y sus pruebas.
5. **Streaming** (19): replicación de paquetes y luego reconciliación.
6. **Optimizaciones** (22), una por PR, cada una con su medición.
7. **Playwright** (25) y los *jobs* nuevos del CI (24). Las pruebas de `ingreso` y `videos` se pueden escribir desde la fase 2.
8. **Pruebas de carga finales** (C1, C2 y failover) y `docs/rendimiento/`.

Las fases 4 y 5 son independientes y las pueden hacer dos personas en paralelo después de la fase 3.

### 26.2 Instrucciones para el Asistente de IA (V2.0)
- Siguen vigentes las reglas de la sección 5 (C++17, CMake, nombres y comentarios en español).
- Ningún cambio de la V2.0 puede romper un contrato de las secciones 6 a 12 que no esté marcado como "cambia" en esta parte.
- Toda clase nueva lleva su interfaz cuando tiene una dependencia externa (red, MongoDB, reloj, disco), para poder probarla con *mocks* o implementaciones falsas, igual que en la V1.0.
- Los tiempos (*leases*, latidos, vencimientos de caché) se prueban con relojes inyectados, nunca con `sleep`.
- El paper de la V2.0 no se genera con AI (lo exige el enunciado). El asistente solo produce código, configuración, scripts y los datos de `docs/rendimiento/`.

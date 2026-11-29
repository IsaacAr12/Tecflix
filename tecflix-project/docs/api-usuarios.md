# API de Usuarios

Guía práctica del API de Usuarios. El contrato oficial está en `SPEC.md` (secciones 3, 4, 6.9 y 11); este documento explica cómo usarlo, compilarlo y probarlo.

## Estructura

```
user-api/
├── include/ src/
│   ├── btree_index         Árbol B en disco (orden 5): NodoBTree, ParClaveValor, BTreeIndex
│   ├── usuario             Entidad Usuario y su JSON público (sin credenciales)
│   ├── registro_usuario    Formato binario de usuarios.dat (176 bytes por usuario)
│   ├── hasher_clave        IHasherClave / HasherPbkdf2 (OpenSSL)
│   ├── repositorio_usuarios  Interfaz IRepositorioUsuarios
│   ├── repositorio_archivo   RepositorioArchivo: usuarios.dat + indice.idx
│   ├── servicio_usuarios   Reglas de negocio, cuota atómica, borrado lógico
│   └── controlador_usuarios  Rutas HTTP
└── tests/                  GoogleTest; archivos reales en carpetas temporales
```

## Configuración

| Variable | Obligatoria | Por defecto |
|---|---|---|
| `TOKEN_INTERNO` | sí | |
| `PUERTO` | no | `8081` |
| `ORIGEN_APP_WEB` | no | `http://localhost:5173` |
| `DIR_DATOS_USUARIOS` | no | `datos` |
| `CUOTA_POR_DEFECTO_BYTES` | no | `1073741824` (1 GB) |
| `OTEL_EXPORTER_OTLP_ENDPOINT` | no | sin ella no se exporta telemetría |

## Endpoints

| Método | Ruta | Quién | Respuesta |
|---|---|---|---|
| `POST` | `/usuarios` | público | `201` con el usuario |
| `POST` | `/usuarios/login` | público | `200` con el usuario, o `401` |
| `GET` | `/usuarios/{id}` | propio o interno | `200` |
| `PUT` | `/usuarios/{id}` | propio | `200` |
| `DELETE` | `/usuarios/{id}` | propio | `204` (`409` si todavía tiene videos) |
| `GET` | `/usuarios/{id}/cuota` | propio o interno | `200` |
| `POST` | `/usuarios/{id}/uso` | interno | `200`, o `413` si no cabe |
| `GET` | `/salud` | público | `200` o `503` |

"Propio" es `X-Usuario-Id` igual a `{id}`; "interno" es `X-Token-Interno`.

### Ejemplos

```bash
# Registrar
curl -s -X POST localhost:8081/usuarios -H 'Content-Type: application/json' \
  -d '{"nombre_usuario":"ana","email":"ana@correo.com","clave":"clave-segura-1"}'
# {"id":1,"nombre_usuario":"ana","email":"ana@correo.com","cuota_bytes":1073741824,
#  "usado_bytes":0,"disponible_bytes":1073741824,"fecha_registro":1767225600}

# Iniciar sesión: devuelve el id, que la web envía después como X-Usuario-Id
curl -s -X POST localhost:8081/usuarios/login -H 'Content-Type: application/json' \
  -d '{"nombre_usuario":"ana","clave":"clave-segura-1"}'

# Consultar la cuota
curl -s localhost:8081/usuarios/1/cuota -H 'X-Usuario-Id: 1'

# Reservar 500 MB (lo hace Streaming; un usuario no puede llamarlo)
curl -s -X POST localhost:8081/usuarios/1/uso -H "X-Token-Interno: $TOKEN_INTERNO" \
  -H 'Content-Type: application/json' -d '{"delta_bytes": 524288000}'
```

Los errores tienen el formato común `{"error": {"codigo": "...", "mensaje": "..."}}` (SPEC 6.4).

## Cómo funciona el almacenamiento

- `usuarios.dat`: cabecera de 16 bytes + un registro de 176 bytes por usuario. Un registro se actualiza en su sitio.
- `indice.idx`: árbol B (cabecera de 8 bytes con la raíz + nodos de 112 bytes). Guarda `id → posición del registro`.
- Al arrancar se recorre `usuarios.dat` una vez para armar las tablas `nombre → id` y `email → id` (el árbol solo busca por id), calcular el siguiente id y **reparar el índice** si falta algún registro.
- Si el índice y los datos se contradicen (por ejemplo, se borró solo `usuarios.dat`), el API **no arranca** en vez de devolver usuarios equivocados.
- Los datos están en `DIR_DATOS_USUARIOS`; en Docker, en el volumen `usuarios_datos`. Para empezar de cero se borra ese volumen (o los dos archivos juntos).

## Telemetría

Además de las métricas comunes (`http_*`), el árbol B publica:
- `btree_busqueda_duracion_ms` (histograma);
- `btree_lecturas_disco_total` (etiqueta `operacion`: `buscar` o `insertar`).

## Compilar y probar

Del sistema (Ubuntu 24.04): `libssl-dev libprotobuf-dev protobuf-compiler libcurl4-openssl-dev` (y `gcovr` para la cobertura).

```bash
cd tecflix-project
cmake -S user-api -B build-usuarios -DTECFLIX_COBERTURA=ON
cmake --build build-usuarios -j"$(nproc)"
ctest --test-dir build-usuarios --output-on-failure
gcovr -r . --filter 'user-api/src/' --filter 'common/src/' --exclude '.*main\.cpp' \
  --gcov-ignore-parse-errors negative_hits.warn_once_per_file --fail-under-line 90 --print-summary build-usuarios
```

Con Docker: `docker compose up --build user-api`.

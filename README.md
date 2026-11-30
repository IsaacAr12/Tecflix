# Tecflix

Plataforma de streaming de video. Proyecto del curso Algoritmos y Estructuras de Datos II, TEC.

La especificación completa está en [`tecflix-project/SPEC.md`](tecflix-project/SPEC.md). Este proyecto sigue desarrollo guiado por la especificación.

## Componentes

| Componente | Puerto | Tecnología | Función |
|---|---|---|---|
| `web-app` | 5173 | React + TypeScript | Interfaz: registro, lista, subida, reproducción (Shaka Player) |
| `user-api` | 8081 | C++17, árbol B en disco | Usuarios, inicio de sesión y cuota de almacenamiento |
| `metadata-api` | 8082 | C++17, MongoDB | Metadata de los videos |
| `streaming-api` | 8083 | C++17, ffmpeg | Recibe videos, los transcodifica (DASH) y sirve los segmentos |
| `mongo` | | MongoDB 7 | Base de datos de Metadata |
| `otel-collector`, `prometheus`, `aspire-dashboard` | 4317/4318, 9090, 18888 | | Traces y métricas |

## Cómo ejecutarlo

Requisito: Docker (Docker Desktop en Windows y Mac).

```bash
cd tecflix-project
docker compose up --build
```

La primera vez tarda varios minutos, porque compila los APIs en C++. Luego abrir:

- Aplicación: <http://localhost:5173>
- Aspire (traces y métricas): <http://localhost:18888>
- Prometheus: <http://localhost:9090>

Para detener todo: `Ctrl + C`. Para borrar también los datos (usuarios, videos, base de datos): `docker compose down -v`.

El token que usan los APIs entre sí se cambia con un archivo `.env` junto a `docker-compose.yml`:

```
TOKEN_INTERNO=mi-token-secreto
```

## Cómo usar la aplicación

1. Crear una cuenta (**Registrarse**) o iniciar sesión.
2. **Subir video**: título, descripción, tema, etiquetas, visibilidad y archivo (mp4, mov, mkv, webm o avi). Cada usuario tiene una cuota de 1 GB que no se puede cambiar.
3. En **Videos** aparece "Procesando" hasta que termina la transcodificación. Luego se puede reproducir.
4. El autor puede editar el video, cambiar su visibilidad (público o privado) y eliminarlo. Un video privado solo lo ve su autor.

## Pruebas

Cada componente tiene pruebas unitarias con cobertura mínima de 90 %, que se ejecutan en la integración continua (`.github/workflows/ci.yml`).

```bash
# APIs en C++ (ejemplo con Usuarios)
cd tecflix-project
cmake -S user-api -B build-usuarios -DTECFLIX_COBERTURA=ON
cmake --build build-usuarios -j && ctest --test-dir build-usuarios --output-on-failure

# Aplicación web
cd tecflix-project/web-app
npm ci && npm run lint && npm run build && npm run test:cobertura
```

## Documentación

- [`docs/api-usuarios.md`](tecflix-project/docs/api-usuarios.md): API de Usuarios y árbol B
- [`docs/apis-metadata-streaming.md`](tecflix-project/docs/apis-metadata-streaming.md): APIs de Metadata y Streaming
- [`docs/dashboard.md`](tecflix-project/docs/dashboard.md): métricas, consultas y cómo leerlas
- [`web-app/README.md`](tecflix-project/web-app/README.md): aplicación web
- [`docs/redundancia.md`](tecflix-project/docs/redundancia.md): V2.0, cómo se eliminó cada punto único de falla y cómo demostrarlo
- [`despliegue/README.md`](tecflix-project/despliegue/README.md): V2.0 en tres máquinas (A, B y C)
- [`pruebas-carga/README.md`](tecflix-project/pruebas-carga/README.md): pruebas de carga con k6 (V1, C1, C2 y failover)
- [`pruebas-funcionales/README.md`](tecflix-project/pruebas-funcionales/README.md): pruebas funcionales con Playwright
- [`docs/rendimiento/`](tecflix-project/docs/rendimiento/): datos de las mediciones (el análisis va en el paper)

## Versiones

- **V1.0**: todo en una sola máquina con `docker compose`.
- **V2.0**: redundancia (dos máquinas), optimizaciones, pruebas de carga y pruebas funcionales.
  En la integración continua, además de las pruebas unitarias, se levantan los dos nodos con los
  ejecutables probados y se corren Playwright y el humo de k6; con un tag `v2.*` se publica un
  Release con los ejecutables y `despliegue/`.

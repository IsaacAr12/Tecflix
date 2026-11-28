# Aplicación Web de Tecflix

React 18 + TypeScript + Vite. Contrato en `SPEC.md`, sección 12.

## Ejecutar

Con todo el sistema: `docker compose up --build` (desde `tecflix-project`) y abrir <http://localhost:5173>.

Solo la web, en desarrollo (con los tres APIs ya corriendo):

```bash
cd web-app
npm ci
npm run dev        # http://localhost:5173
```

## Configuración

Las URL de los APIs **no se compilan**: las lee `config.js` al cargar la página.
En Docker se genera al arrancar con estas variables (URL que usa el navegador):

| Variable | Por defecto |
|---|---|
| `URL_API_USUARIOS` | `http://localhost:8081` |
| `URL_API_METADATA` | `http://localhost:8082` |
| `URL_API_STREAMING` | `http://localhost:8083` |

En desarrollo se edita `public/config.js`.

## Pantallas

| Ruta | Qué hace |
|---|---|
| `/ingresar` | Iniciar sesión o crear cuenta |
| `/` | Lista de videos: orden y paginación los hace el API de Metadata; se actualiza sola mientras haya videos procesándose |
| `/subir` | Subir video con barra de progreso y verificación de cuota |
| `/videos/:id` | Reproducir (Shaka Player, envía `X-Usuario-Id`), editar y eliminar (solo el autor) |

La sesión se guarda en `localStorage` (`tecflix.sesion`: id, nombre y email; nunca la clave).

## Pruebas

```bash
npm run lint
npm run build
npm run test:cobertura   # falla si las líneas bajan de 90 %
```

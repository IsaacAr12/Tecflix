# Pruebas funcionales (SPEC 25)

Playwright (TypeScript) contra la web y los APIs de `despliegue/dos-nodos-local.compose.yml`
(dos HAProxy, dos instancias de cada API y el replica set, en una sola máquina). Corren en el
job `funcionales` del CI con cada push.

| Archivo | Casos |
|---|---|
| `ingreso.spec.ts` | Registro con inicio automático, clave incorrecta, nombre repetido (409), validaciones del cliente, cerrar sesión, ruta protegida |
| `videos.spec.ts` | Subir → procesando → listo, reproducir (el `<video>` avanza), editar, eliminar con confirmación, la cuota baja y se libera |
| `visibilidad.spec.ts` | Un privado no lo ve otro usuario; al hacerlo público sí, sin "Editar" ni "Eliminar" |
| `listado.spec.ts` | Orden por título, autor y fecha en los dos sentidos; paginación; cambiar el orden vuelve a la página 1 |
| `cuota.spec.ts` | Aviso antes de enviar un archivo más grande que la cuota; dos subidas que juntas la superan |
| `failover.spec.ts` | Cae el HAProxy de A y la lista y la reproducción siguen; cae una instancia de Usuarios y se puede ingresar y subir |

## Ejecutar en una máquina de desarrollo

```sh
cd tecflix-project
docker compose -f despliegue/dos-nodos-local.compose.yml up -d --build
cd pruebas-funcionales
npm ci
npx playwright install --with-deps chrome   # Google Chrome: Chromium no trae H.264/AAC
npm test                                    # sin la de failover
npm run test:failover                       # todas (detiene y vuelve a levantar contenedores)
npm run reporte                             # reporte HTML con trazas de las que fallaron
```

Requiere `ffmpeg` (los videos de prueba se generan al empezar, en `.videos/`). Cada prueba
crea sus propios usuarios con nombres aleatorios, así que se pueden repetir sin limpiar datos.

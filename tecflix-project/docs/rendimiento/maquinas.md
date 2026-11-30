# Máquinas de las pruebas de carga (SPEC 23.7)

Completar antes de la primera serie. Si una máquina cambia, se repiten las series que dependan de ella.

| Máquina | Rol | CPU (modelo, núcleos/hilos) | RAM | Disco (tipo, libre) | Sistema operativo | Docker | Red (cable/Wi-Fi, velocidad) | IP |
|---|---|---|---|---|---|---|---|---|
| A | Nodo de APIs | AMD Ryzen 5 3600, 6/12 | 15,9 GB | —, 9,9 GB libres en C: | Windows 11 Pro | 29.9.3 (Docker Desktop) | VPN Radmin | 26.124.193.234 |
| B | Nodo de APIs | AMD Ryzen 5 5500, 6/12 | 15,9 GB | —, 11,2 GB libres en C: | Windows 10 Pro | 29.9.3 (Docker Desktop) | VPN Radmin | 26.120.104.52 |
| C | Web + mongo-c | AMD Ryzen 5 PRO 4650U, 6/12 | 15,2 GB | —, 208,4 GB libres en C: | Windows 11 Pro | 29.9.3 (Docker Desktop) | VPN Radmin | 26.121.108.250 |
| D | k6 | Misma máquina que C (no hubo una cuarta máquina) | | | | | | |

- Las tres máquinas se comunican por la VPN Radmin (IP 26.x.x.x), no por una LAN directa.
- RAM disponible para Docker en A y B: 7,7 GiB (según `docker stats`).
- Router o switch: — (VPN Radmin)
- Versión de k6 (`k6 version`): v2.4.0 (commit dd9395906d, go1.26.11, windows/amd64)
- Commit probado (`git rev-parse --short HEAD`): V2: `2476dde` (tag `v2.1`, clonado en A el 2026-11-30); V1: tag `v1.0`.
- Fecha de las series: 2026-11-30, de 03:27 a 05:13 (hora de Costa Rica).

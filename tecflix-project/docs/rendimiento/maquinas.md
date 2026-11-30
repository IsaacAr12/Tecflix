# Máquinas de las pruebas (SPEC 23.7)

Complete una fila por máquina **antes** de la primera serie. Use los mismos equipos para V1, C1
y C2; si algo cambia, anótelo aquí con la fecha.

| Máquina | Rol | CPU (modelo, núcleos/hilos) | RAM | Disco (tipo, libre) | Sistema operativo | Docker | Red (velocidad, IP) |
|---|---|---|---|---|---|---|---|
| A | Nodo de APIs | | | | | | |
| B | Nodo de APIs | | | | | | |
| C | Web + mongo-c | | | | | | |
| D | k6 (o "C" si no hay D) | | | | | | |

Comandos útiles: `lscpu`, `free -h`, `df -h`, `lsblk -d -o name,rota,size`, `docker version`,
`ip -br addr`, `ethtool <interfaz> | grep Speed`.

Versión del sistema medida: commit `________` (V2.0) y tag `v1.0` (V1).

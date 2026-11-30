#!/usr/bin/env bash
# Espera a que dos-nodos-local.compose.yml esté listo para las pruebas (CI, SPEC 24 y 25):
# los dos HAProxy responden /salud de los tres APIs, la web carga y hay un primario de Usuarios
# (un registro de prueba responde 201). Termina con error si no lo logra en LIMITE segundos.
set -uo pipefail
LIMITE=${LIMITE:-240}
inicio=$(date +%s)

esperar() {
  local descripcion=$1
  shift
  until "$@" > /dev/null 2>&1; do
    if (( $(date +%s) - inicio > LIMITE )); then
      echo "No se cumplió a tiempo: $descripcion" >&2
      docker compose -f "$(dirname "$0")/dos-nodos-local.compose.yml" ps >&2
      exit 1
    fi
    sleep 2
  done
  echo "listo: $descripcion"
}

for puerto in 8081 8082 8083 18081 18082 18083; do
  esperar "GET :$puerto/salud" curl -fsS "http://localhost:$puerto/salud"
done
esperar "web en :5173" curl -fsS http://localhost:5173/
# Un nombre nuevo en cada intento: un intento que llegó pero cuya respuesta se perdió no debe
# hacer que los siguientes respondan 409.
registrar_prueba() {
  local nombre="espera_$(date +%s%N)"
  curl -fsS -o /dev/null -X POST http://localhost:8081/usuarios -H 'Content-Type: application/json' \
    -d "{\"nombre_usuario\":\"${nombre:0:31}\",\"email\":\"${nombre:0:20}@ci.tecflix\",\"clave\":\"clave-de-espera\"}"
}
esperar "primario de Usuarios" registrar_prueba
echo "Sistema listo en $(( $(date +%s) - inicio )) s"

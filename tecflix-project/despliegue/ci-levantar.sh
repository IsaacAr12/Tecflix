#!/usr/bin/env bash
# Levanta dos-nodos-local.compose.yml en el CI (SPEC 24 y 25.1) con imágenes construidas a
# partir de los ejecutables que ya pasaron las pruebas (Dockerfile.release): no se compila C++
# dentro de Docker. Espera a que los dos HAProxy, la web y el primario de Usuarios respondan.
#   Requiere los ejecutables en tecflix-project/binarios/ (user_api, metadata_api, streaming_api).
set -euo pipefail
cd "$(dirname "$0")/.."   # tecflix-project
COMPOSE="docker compose -f despliegue/dos-nodos-local.compose.yml"

# Compose llama a las imágenes de cada servicio <proyecto>-<servicio>; con --no-build usa estas.
for api in user-api metadata-api streaming-api; do
  docker build -q -f "$api/Dockerfile.release" -t "tecflix-local-$api-a" -t "tecflix-local-$api-b" .
done
docker build -q -t tecflix-local-web-app web-app
$COMPOSE up -d --no-build

fallar() {
  echo "::error::$1"
  $COMPOSE ps
  $COMPOSE logs --tail 80
  exit 1
}

esperar() {
  for _ in $(seq 1 90); do
    curl -fsS -o /dev/null "$1" && return 0
    sleep 2
  done
  fallar "No respondió $1"
}

for puerto in 8081 8082 8083 18081 18082 18083; do esperar "http://localhost:$puerto/salud"; done
esperar "http://localhost:5173/"

# Una escritura en Usuarios: confirma que ya hay primario (SPEC 17.2).
for intento in $(seq 1 60); do
  nombre="ci_${intento}_${RANDOM}"
  codigo=$(curl -s -o /dev/null -w '%{http_code}' -X POST -H 'Content-Type: application/json' \
    -d "{\"nombre_usuario\":\"$nombre\",\"email\":\"$nombre@ci.tecflix\",\"clave\":\"clave-de-ci-123\"}" \
    http://localhost:8081/usuarios || true)
  if [ "$codigo" = "201" ]; then
    echo "Entorno listo (primario de Usuarios elegido)."
    exit 0
  fi
  sleep 2
done
fallar "Usuarios no aceptó escrituras (¿hay primario?)"

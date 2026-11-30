#!/bin/sh
# Genera config.js con las URL que el NAVEGADOR usa para llegar a cada API (SPEC 12.2).
# Son URL públicas (localhost:8081...), no los nombres internos de Docker.
set -eu

validarUrl() {
  # Solo se permiten URL http(s) sin comillas, barras invertidas ni espacios.
  case "$1" in
    http://*|https://*) ;;
    *) echo "config.js: '$1' no es una URL http(s)" >&2; exit 1 ;;
  esac
  case "$1" in
    *[\"\\\ \`\$\<\>]*) echo "config.js: la URL tiene caracteres no permitidos" >&2; exit 1 ;;
  esac
}

escapar() {
  # V2.0 (SPEC 15.3): una URL o una lista separada por comas; se valida cada una.
  lista=$1
  restante=$lista
  while [ -n "$restante" ]; do
    actual=${restante%%,*}
    validarUrl "$actual"
    case "$restante" in
      *,*) restante=${restante#*,} ;;
      *) restante="" ;;
    esac
  done
  printf '%s' "$lista"
}

USUARIOS=$(escapar "${URL_API_USUARIOS:-http://localhost:8081}")
METADATA=$(escapar "${URL_API_METADATA:-http://localhost:8082}")
STREAMING=$(escapar "${URL_API_STREAMING:-http://localhost:8083}")

cat > /usr/share/nginx/html/config.js <<CONFIG
window.TECFLIX_CONFIG = {
  URL_API_USUARIOS: "$USUARIOS",
  URL_API_METADATA: "$METADATA",
  URL_API_STREAMING: "$STREAMING",
};
CONFIG

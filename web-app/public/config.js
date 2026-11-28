// Configuración en tiempo de ejecución (SPEC 12.2). Son las URL que usa el NAVEGADOR.
// En Docker, docker/40-config.sh regenera este archivo con las variables de entorno.
window.TECFLIX_CONFIG = {
  URL_API_USUARIOS: "http://localhost:8081",
  URL_API_METADATA: "http://localhost:8082",
  URL_API_STREAMING: "http://localhost:8083",
};

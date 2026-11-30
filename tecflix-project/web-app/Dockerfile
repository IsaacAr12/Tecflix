# Se construye desde la carpeta web-app:
#   docker build -t tecflix/web-app web-app
FROM node:22-alpine AS compilacion
WORKDIR /app
COPY package.json package-lock.json ./
RUN npm ci
COPY . .
RUN npm run build
# Por si el repositorio se clonó en Windows con finales de línea CRLF: el script corre en Linux.
RUN sed -i 's/\r$//' docker/40-config.sh

# nginx sin privilegios: escucha en 5173 y corre como usuario "nginx".
FROM nginxinc/nginx-unprivileged:1.27-alpine
COPY nginx.conf /etc/nginx/conf.d/default.conf
# El usuario nginx (101) debe poder reescribir config.js al arrancar.
COPY --from=compilacion --chown=101:101 /app/dist /usr/share/nginx/html
# Los scripts de /docker-entrypoint.d se ejecutan antes de arrancar nginx.
COPY --from=compilacion --chmod=755 /app/docker/40-config.sh /docker-entrypoint.d/40-config.sh
EXPOSE 5173
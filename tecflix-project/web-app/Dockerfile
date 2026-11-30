# Se construye desde la carpeta web-app:
#   docker build -t tecflix/web-app web-app
FROM node:22-alpine AS compilacion
WORKDIR /app
COPY package.json package-lock.json ./
RUN npm ci
COPY . .
RUN npm run build

# nginx sin privilegios: escucha en 5173 y corre como usuario "nginx".
FROM nginxinc/nginx-unprivileged:1.27-alpine
COPY nginx.conf /etc/nginx/conf.d/default.conf
# El usuario nginx (101) debe poder reescribir config.js al arrancar.
COPY --from=compilacion --chown=101:101 /app/dist /usr/share/nginx/html
# Los scripts de /docker-entrypoint.d se ejecutan antes de arrancar nginx.
# --chmod: nginx solo ejecuta los scripts de /docker-entrypoint.d que tienen permiso de ejecución;
# sin él, config.js se queda con las URL por defecto (localhost) y no hay failover.
COPY --chmod=755 docker/40-config.sh /docker-entrypoint.d/40-config.sh
EXPOSE 5173

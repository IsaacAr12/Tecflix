# Se construye desde la carpeta tecflix-project (necesita common/):
#   docker build -f user-api/Dockerfile -t tecflix/user-api .
FROM ubuntu:24.04 AS compilacion
RUN apt-get update && apt-get install -y --no-install-recommends \
        g++ cmake make git ca-certificates pkg-config \
        libmongoc-dev libssl-dev libprotobuf-dev protobuf-compiler libcurl4-openssl-dev zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY common common
COPY user-api user-api
RUN cmake -S user-api -B build -DTECFLIX_PRUEBAS=OFF -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build -j"$(nproc)" --target user_api

FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends \
        libmongoc-1.0-0t64 libssl3t64 libprotobuf32t64 libcurl4t64 ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && mkdir -p /datos/usuarios && chown nobody /datos/usuarios
COPY --from=compilacion /src/build/user_api /usr/local/bin/user_api
USER nobody
ENV DIR_DATOS_USUARIOS=/datos/usuarios
VOLUME /datos/usuarios
EXPOSE 8081
CMD ["user_api"]

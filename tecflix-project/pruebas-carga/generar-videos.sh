#!/usr/bin/env bash
# Genera los videos de prueba con ffmpeg (SPEC 23.2): no se guardan videos en el repositorio.
#   datos/sembrado-60s-720p.mp4   para sembrar.js (60 s a 720p)
#   datos/subida-5mb.mp4          para subidas.js, mixto.js y cuota-concurrente.js (~5 MB)
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p datos
ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=1280x720:rate=30 -f lavfi -i sine=frequency=440 \
    -t 60 -c:v libx264 -preset veryfast -b:v 1200k -maxrate 1200k -bufsize 2400k -pix_fmt yuv420p \
    -c:a aac -b:a 64k -shortest datos/sembrado-60s-720p.mp4
# 20 s a ~2 Mb/s ≈ 5 MB.
ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=1280x720:rate=30 -f lavfi -i sine=frequency=880 \
    -t 20 -c:v libx264 -preset veryfast -b:v 2000k -maxrate 2000k -bufsize 4000k -pix_fmt yuv420p \
    -c:a aac -b:a 64k -shortest datos/subida-5mb.mp4
ls -lh datos

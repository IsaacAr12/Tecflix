#!/usr/bin/env bash
# Genera los videos de prueba con FFMPEG (SPEC 23.2). No se guardan videos en el repositorio.
#   videos/video-60s-720p.mp4   para sembrar.js (60 s, 1280x720, con audio)
#   videos/video-5mb.mp4        para subidas.js y cuota-concurrente.js (unos 5 MB)
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p videos
ffmpeg -y -loglevel error -f lavfi -i "testsrc2=size=1280x720:rate=30" -f lavfi -i "sine=frequency=440:sample_rate=44100" \
  -t 60 -c:v libx264 -preset veryfast -pix_fmt yuv420p -c:a aac -shortest videos/video-60s-720p.mp4
ffmpeg -y -loglevel error -f lavfi -i "testsrc2=size=1280x720:rate=30" \
  -t 10 -c:v libx264 -preset veryfast -b:v 4M -maxrate 4M -bufsize 8M -pix_fmt yuv420p videos/video-5mb.mp4
ls -lh videos/

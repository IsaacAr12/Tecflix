// Genera los videos de prueba con FFMPEG (SPEC 25.1): no se guardan videos en el repositorio.
import { execFileSync } from "node:child_process";
import { existsSync, mkdirSync } from "node:fs";
import { CARPETA_VIDEOS, VIDEO_CORTO, VIDEO_GRANDE } from "./ayudas";

function generar(destino: string, argumentos: string[]) {
  if (existsSync(destino)) return;
  execFileSync("ffmpeg", ["-y", "-loglevel", "error", ...argumentos, destino], { stdio: "inherit" });
}

export default function preparacionGlobal() {
  mkdirSync(CARPETA_VIDEOS, { recursive: true });
  // 5 s a 360p: se transcodifica en pocos segundos.
  generar(VIDEO_CORTO, ["-f", "lavfi", "-i", "testsrc2=size=640x360:rate=25", "-t", "5", "-c:v", "libx264",
    "-preset", "veryfast", "-pix_fmt", "yuv420p"]);
  // Unos 12 MB: dos juntos superan la cuota de 20 MB del entorno de pruebas.
  generar(VIDEO_GRANDE, ["-f", "lavfi", "-i", "testsrc2=size=1280x720:rate=25", "-t", "8", "-c:v", "libx264",
    "-preset", "ultrafast", "-b:v", "12M", "-maxrate", "12M", "-bufsize", "24M", "-pix_fmt", "yuv420p"]);
}

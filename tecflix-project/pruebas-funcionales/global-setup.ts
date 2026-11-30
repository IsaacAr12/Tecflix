// Genera los videos de prueba con ffmpeg (SPEC 25.1): no se guardan videos en el repositorio.
import { execFileSync } from "node:child_process";
import { existsSync, mkdirSync, openSync, closeSync, ftruncateSync } from "node:fs";
import { VIDEOS } from "./pruebas/apoyo";

function ffmpeg(argumentos: string[]) {
  execFileSync("ffmpeg", ["-loglevel", "error", "-y", ...argumentos], { stdio: "inherit" });
}

export default async function globalSetup() {
  mkdirSync(VIDEOS.carpeta, { recursive: true });
  if (!existsSync(VIDEOS.corto)) {
    // 5 s a 360p.
    ffmpeg(["-f", "lavfi", "-i", "testsrc2=size=640x360:rate=25", "-f", "lavfi", "-i", "sine=frequency=440",
      "-t", "5", "-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", VIDEOS.corto]);
  }
  if (!existsSync(VIDEOS.mediano)) {
    // ~12 MB: dos juntos superan la cuota de 20 MB del entorno local (25.1).
    // Con ruido, para que el codificador no lo pueda comprimir por debajo del bitrate pedido.
    ffmpeg(["-f", "lavfi", "-i", "testsrc2=size=1280x720:rate=25,noise=alls=80:allf=t", "-t", "8", "-c:v", "libx264",
      "-preset", "ultrafast", "-b:v", "12M", "-minrate", "12M", "-maxrate", "12M", "-bufsize", "24M", "-x264-params",
      "nal-hrd=cbr", "-pix_fmt", "yuv420p", VIDEOS.mediano]);
  }
  if (!existsSync(VIDEOS.grande)) {
    // Más grande que la cuota. No necesita ser un video válido: la web lo rechaza antes de enviarlo.
    const archivo = openSync(VIDEOS.grande, "w");
    ftruncateSync(archivo, 25 * 1024 * 1024);
    closeSync(archivo);
  }
}

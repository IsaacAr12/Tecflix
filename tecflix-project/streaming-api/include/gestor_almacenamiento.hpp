#ifndef STREAMING_GESTOR_ALMACENAMIENTO_HPP
#define STREAMING_GESTOR_ALMACENAMIENTO_HPP

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace tecflix::streaming {

// Archivos en disco (SPEC 8.1):
//   <DIR_VIDEOS>/.subidas/<aleatorio>.part   archivo mientras se recibe (aún no tiene id)
//   <DIR_VIDEOS>/{id}/original.<ext>          se borra tras transcodificar correctamente
//   <DIR_VIDEOS>/{id}/manifest.mpd, init-N.m4s, seg-N-00001.m4s ...
//   <DIR_VIDEOS>/.replicando/{id}/            copia desde el par en curso (V2.0, SPEC 19.1)
class GestorAlmacenamiento {
public:
    explicit GestorAlmacenamiento(std::filesystem::path base);

    // {id}: ObjectId de 24 caracteres hexadecimales.
    static bool idValido(const std::string& id);
    // ^(init|seg)-[0-9]+(-[0-9]{5})?\.m4s$  (SPEC 8.4). Evita el path traversal.
    static bool nombreSegmentoValido(const std::string& nombre);
    // Extensión en minúsculas si está en la lista blanca (mp4, mov, mkv, webm, avi).
    static std::optional<std::string> extensionPermitida(const std::string& nombreArchivo);

    // Ruta nueva y única para recibir una subida.
    std::filesystem::path nuevoArchivoTemporal() const;
    // Mueve la subida a <id>/original.<ext> y devuelve la ruta final.
    std::filesystem::path moverOriginal(const std::filesystem::path& temporal, const std::string& id,
                                        const std::string& extension) const;

    std::filesystem::path carpetaVideo(const std::string& id) const;
    // manifest.mpd o un segmento válido; lanza ErrorApi(NoEncontrado) si el nombre no es válido.
    std::filesystem::path rutaArchivo(const std::string& id, const std::string& nombre) const;

    void eliminarVideo(const std::string& id) const;
    int64_t tamanoCarpeta(const std::string& id) const;
    // --- V2.0 (SPEC 19) ---
    struct ArchivoPaquete {
        std::string nombre;
        uint64_t bytes = 0;
    };
    // Archivos del paquete DASH si está completo (tiene manifest.mpd y ya no tiene el original).
    std::optional<std::vector<ArchivoPaquete>> paqueteCompleto(const std::string& id) const;
    bool existeCarpeta(const std::string& id) const;
    // <DIR_VIDEOS>/.replicando/{id}, vacía (si existía se borra).
    std::filesystem::path prepararReplica(const std::string& id) const;
    // Renombra .replicando/{id} a {id} (atómico). Si {id} ya existía, se reemplaza.
    void publicarReplica(const std::string& id) const;
    void descartarReplica(const std::string& id) const;
    // Carpetas de videos (con id válido) modificadas hace al menos `antiguedad`.
    std::vector<std::string> carpetasDeVideos(std::chrono::seconds antiguedad) const;
    // Borra .subidas/*.part y .replicando/* con más de `antiguedad`. Devuelve cuántos borró.
    size_t limpiarTemporales(std::chrono::seconds antiguedad) const;

    // true si la carpeta base existe y se puede escribir (para GET /salud).
    bool disponible() const;

private:
    std::filesystem::path base_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_GESTOR_ALMACENAMIENTO_HPP

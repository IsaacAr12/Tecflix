#include "gestor_almacenamiento.hpp"

#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <random>
#include <regex>
#include <set>
#include <sstream>

#include "tecflix/errores.hpp"

namespace tecflix::streaming {

namespace fs = std::filesystem;

namespace {

constexpr const char* kCarpetaSubidas = ".subidas";
constexpr const char* kCarpetaReplicando = ".replicando";

// Antigüedad de un archivo o carpeta según su última modificación.
bool esMasViejo(const fs::path& ruta, std::chrono::seconds antiguedad) {
    std::error_code error;
    const auto modificado = fs::last_write_time(ruta, error);
    if (error) return false;
    return fs::file_time_type::clock::now() - modificado >= antiguedad;
}

std::string identificadorAleatorio() {
    static thread_local std::mt19937_64 generador{std::random_device{}()};
    std::ostringstream texto;
    texto << std::hex << generador() << generador();
    return texto.str();
}

}  // namespace

GestorAlmacenamiento::GestorAlmacenamiento(fs::path base) : base_(std::move(base)) {
    fs::create_directories(base_ / kCarpetaSubidas);
    fs::create_directories(base_ / kCarpetaReplicando);
}

bool GestorAlmacenamiento::idValido(const std::string& id) {
    return id.size() == 24 &&
           std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
}

bool GestorAlmacenamiento::nombreSegmentoValido(const std::string& nombre) {
    static const std::regex patron(R"(^(init|seg)-[0-9]+(-[0-9]{5})?\.m4s$)");
    return std::regex_match(nombre, patron);
}

std::optional<std::string> GestorAlmacenamiento::extensionPermitida(const std::string& nombreArchivo) {
    static const std::set<std::string> permitidas = {"mp4", "mov", "mkv", "webm", "avi"};
    const size_t punto = nombreArchivo.rfind('.');
    if (punto == std::string::npos) return std::nullopt;
    std::string extension = nombreArchivo.substr(punto + 1);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (permitidas.count(extension) == 0) return std::nullopt;
    return extension;
}

fs::path GestorAlmacenamiento::nuevoArchivoTemporal() const {
    return base_ / kCarpetaSubidas / (identificadorAleatorio() + ".part");
}

fs::path GestorAlmacenamiento::carpetaVideo(const std::string& id) const {
    if (!idValido(id)) throw ErrorApi(TipoError::NoEncontrado, "El video no existe");
    return base_ / id;
}

fs::path GestorAlmacenamiento::moverOriginal(const fs::path& temporal, const std::string& id,
                                             const std::string& extension) const {
    const fs::path carpeta = carpetaVideo(id);
    fs::create_directories(carpeta);
    const fs::path destino = carpeta / ("original." + extension);
    fs::rename(temporal, destino);
    return destino;
}

fs::path GestorAlmacenamiento::rutaArchivo(const std::string& id, const std::string& nombre) const {
    if (nombre != "manifest.mpd" && !nombreSegmentoValido(nombre)) {
        throw ErrorApi(TipoError::NoEncontrado, "Archivo no encontrado");
    }
    return carpetaVideo(id) / nombre;
}

void GestorAlmacenamiento::eliminarVideo(const std::string& id) const { fs::remove_all(carpetaVideo(id)); }

int64_t GestorAlmacenamiento::tamanoCarpeta(const std::string& id) const {
    int64_t total = 0;
    std::error_code error;
    for (const auto& entrada : fs::recursive_directory_iterator(carpetaVideo(id), error)) {
        if (entrada.is_regular_file(error)) total += static_cast<int64_t>(entrada.file_size(error));
    }
    return total;
}

bool GestorAlmacenamiento::existeCarpeta(const std::string& id) const { return fs::is_directory(carpetaVideo(id)); }

std::optional<std::vector<GestorAlmacenamiento::ArchivoPaquete>> GestorAlmacenamiento::paqueteCompleto(
    const std::string& id) const {
    const fs::path carpeta = carpetaVideo(id);
    std::error_code error;
    if (!fs::is_regular_file(carpeta / "manifest.mpd", error)) return std::nullopt;
    std::vector<ArchivoPaquete> archivos;
    for (const auto& entrada : fs::directory_iterator(carpeta, error)) {
        if (!entrada.is_regular_file(error)) continue;
        const std::string nombre = entrada.path().filename().string();
        // Mientras exista el original, la transcodificación no terminó.
        if (nombre.rfind("original.", 0) == 0) return std::nullopt;
        if (nombre != "manifest.mpd" && !nombreSegmentoValido(nombre)) continue;
        archivos.push_back({nombre, static_cast<uint64_t>(entrada.file_size(error))});
    }
    if (error) return std::nullopt;
    std::sort(archivos.begin(), archivos.end(),
              [](const ArchivoPaquete& a, const ArchivoPaquete& b) { return a.nombre < b.nombre; });
    return archivos;
}

fs::path GestorAlmacenamiento::prepararReplica(const std::string& id) const {
    if (!idValido(id)) throw ErrorApi(TipoError::NoEncontrado, "El video no existe");
    const fs::path carpeta = base_ / kCarpetaReplicando / id;
    fs::remove_all(carpeta);
    fs::create_directories(carpeta);
    return carpeta;
}

void GestorAlmacenamiento::publicarReplica(const std::string& id) const {
    const fs::path destino = carpetaVideo(id);
    fs::remove_all(destino);
    fs::rename(base_ / kCarpetaReplicando / id, destino);
}

void GestorAlmacenamiento::descartarReplica(const std::string& id) const {
    if (!idValido(id)) return;
    std::error_code ignorado;
    fs::remove_all(base_ / kCarpetaReplicando / id, ignorado);
}

std::vector<std::string> GestorAlmacenamiento::carpetasDeVideos(std::chrono::seconds antiguedad) const {
    std::vector<std::string> ids;
    std::error_code error;
    for (const auto& entrada : fs::directory_iterator(base_, error)) {
        const std::string nombre = entrada.path().filename().string();
        if (entrada.is_directory(error) && idValido(nombre) && esMasViejo(entrada.path(), antiguedad)) {
            ids.push_back(nombre);
        }
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

size_t GestorAlmacenamiento::limpiarTemporales(std::chrono::seconds antiguedad) const {
    size_t borrados = 0;
    std::error_code error;
    for (const char* carpeta : {kCarpetaSubidas, kCarpetaReplicando}) {
        for (const auto& entrada : fs::directory_iterator(base_ / carpeta, error)) {
            if (!esMasViejo(entrada.path(), antiguedad)) continue;
            std::error_code ignorado;
            if (fs::remove_all(entrada.path(), ignorado) > 0) ++borrados;
        }
        error.clear();
    }
    return borrados;
}

bool GestorAlmacenamiento::disponible() const {
    return fs::is_directory(base_) && access(base_.c_str(), W_OK) == 0;
}

}  // namespace tecflix::streaming

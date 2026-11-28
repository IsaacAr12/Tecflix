#ifndef USUARIOS_TESTS_CARPETA_TEMPORAL_HPP
#define USUARIOS_TESTS_CARPETA_TEMPORAL_HPP

#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <string>
#include <system_error>

namespace tecflix::usuarios::pruebas {

// Carpeta única en el directorio temporal que se borra al destruir el objeto (RAII).
// Cada prueba trabaja con archivos reales aquí, nunca con rutas fijas.
class CarpetaTemporal {
public:
    CarpetaTemporal() {
        static std::atomic<int> contador{0};
        ruta_ = std::filesystem::temp_directory_path() /
                ("tecflix-usuarios-" + std::to_string(::getpid()) + "-" + std::to_string(contador++));
        std::filesystem::create_directories(ruta_);
    }

    ~CarpetaTemporal() {
        std::error_code ignorado;
        std::filesystem::remove_all(ruta_, ignorado);
    }

    CarpetaTemporal(const CarpetaTemporal&) = delete;
    CarpetaTemporal& operator=(const CarpetaTemporal&) = delete;

    const std::filesystem::path& ruta() const { return ruta_; }
    std::string archivo(const std::string& nombre) const { return (ruta_ / nombre).string(); }

private:
    std::filesystem::path ruta_;
};

}  // namespace tecflix::usuarios::pruebas

#endif  // USUARIOS_TESTS_CARPETA_TEMPORAL_HPP

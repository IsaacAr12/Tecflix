#ifndef USUARIOS_TABLA_OPERACIONES_HPP
#define USUARIOS_TABLA_OPERACIONES_HPP

#include <chrono>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <unordered_map>

namespace tecflix::usuarios {

// Tabla id_operacion -> respuesta (SPEC 17.6). Hace idempotentes los reintentos de
// POST /usuarios/{id}/uso: si llega un X-Id-Operacion que ya se aplicó, se devuelve la misma
// respuesta sin volver a sumar ni restar.
//
// Cada entrada vence a los 10 minutos y la tabla guarda como máximo 100 000; al llenarse se
// descarta la más antigua. Viaja con cada replicación (17.3) y en la instantánea (17.4), para
// que un nuevo primario también reconozca lo que aplicó el anterior. Segura entre hilos.
class TablaOperaciones {
public:
    using Reloj = std::function<std::chrono::steady_clock::time_point()>;

    struct Opciones {
        std::chrono::seconds vigencia{600};
        size_t maximo = 100000;
        Reloj reloj;  // vacío = steady_clock (las pruebas inyectan uno)
    };

    TablaOperaciones();
    explicit TablaOperaciones(Opciones opciones);

    // Respuesta guardada para esa operación, si existe y no venció.
    std::optional<nlohmann::json> buscar(const std::string& idOperacion);
    void guardar(const std::string& idOperacion, const nlohmann::json& respuesta);

    // {"<id>": <respuesta>, ...} con las entradas vigentes, para la instantánea.
    nlohmann::json exportar();
    // Reemplaza todo el contenido. Las entradas importadas vencen a la vigencia contada desde ahora.
    void importar(const nlohmann::json& entradas);

    size_t tamano();

private:
    struct Entrada {
        nlohmann::json respuesta;
        std::chrono::steady_clock::time_point guardada;
    };

    std::chrono::steady_clock::time_point ahora() const;
    // Asumen que el mutex está tomado.
    void purgarVencidas(std::chrono::steady_clock::time_point momento);
    void guardarSinCandado(const std::string& idOperacion, const nlohmann::json& respuesta,
                           std::chrono::steady_clock::time_point momento);

    Opciones opciones_;
    std::mutex mutex_;
    std::unordered_map<std::string, Entrada> entradas_;
    std::deque<std::string> orden_;  // ids en orden de llegada, para vencer y expulsar
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_TABLA_OPERACIONES_HPP

#ifndef USUARIOS_CLIENTE_PAR_HPP
#define USUARIOS_CLIENTE_PAR_HPP

#include <chrono>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace tecflix::usuarios {

// Cómo respondió la réplica a POST /interno/replicacion (SPEC 17.3, paso 5).
enum class ResultadoReplicacion {
    Aceptada,       // 200
    EpocaObsoleta,  // 409 EPOCA_OBSOLETA: alguien más tomó el liderazgo
    Conflicto,      // 409 CONFLICTO: salto de secuencia, la réplica necesita una instantánea
    Fallo           // sin respuesta, timeout u otro código
};

// Llamadas directas a la otra instancia de Usuarios (URL_PAR_USUARIOS), sin pasar por HAProxy
// (SPEC 17.7). Solo para la replicación.
class IClientePar {
public:
    virtual ~IClientePar() = default;

    virtual ResultadoReplicacion enviarReplicacion(const nlohmann::json& mensaje) = 0;
    // GET /interno/instantanea. nullopt si el par no respondió 200 (por ejemplo, no es primario).
    virtual std::optional<nlohmann::json> pedirInstantanea() = 0;
    // POST /interno/instantanea/confirmar. true si el primario volvió a agregar este nodo a al_dia.
    virtual bool confirmarInstantanea(const std::string& nodo, uint64_t secuencia) = 0;
};

class ClienteParHttp : public IClientePar {
public:
    struct Opciones {
        std::chrono::milliseconds timeoutReplicacion{500};   // SPEC 17.3, paso 4
        std::chrono::milliseconds timeoutInstantanea{30000};
    };

    ClienteParHttp(std::string url, std::string tokenInterno, Opciones opciones);
    ClienteParHttp(std::string url, std::string tokenInterno) : ClienteParHttp(std::move(url), std::move(tokenInterno), Opciones{}) {}

    ResultadoReplicacion enviarReplicacion(const nlohmann::json& mensaje) override;
    std::optional<nlohmann::json> pedirInstantanea() override;
    bool confirmarInstantanea(const std::string& nodo, uint64_t secuencia) override;

private:
    std::string url_;
    std::string tokenInterno_;
    Opciones opciones_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_CLIENTE_PAR_HPP

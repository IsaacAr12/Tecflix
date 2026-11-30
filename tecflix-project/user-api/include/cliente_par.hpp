#ifndef USUARIOS_CLIENTE_PAR_HPP
#define USUARIOS_CLIENTE_PAR_HPP

#include <chrono>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace tecflix::usuarios {

// Comunicación directa con la otra instancia del API de Usuarios (SPEC 17.3, 17.4 y 17.8).
// Va directo al puerto del API del par (URL_PAR_USUARIOS), no por HAProxy: la réplica tiene que
// recibir la escritura aunque HAProxy la considere fuera de servicio.
class IClientePar {
public:
    enum class Respuesta { Aceptada, EpocaObsoleta, Conflicto, SinRespuesta };

    virtual ~IClientePar() = default;

    // POST /interno/replicacion.
    virtual Respuesta enviarReplicacion(const nlohmann::json& mensaje, std::chrono::milliseconds limite) = 0;

    // GET /interno/instantanea. std::nullopt si el par no es primario o no responde.
    virtual std::optional<std::string> pedirInstantanea() = 0;
};

class ClienteParHttp : public IClientePar {
public:
    ClienteParHttp(std::string url, std::string tokenInterno,
                   std::chrono::milliseconds limiteInstantanea = std::chrono::seconds(30));

    Respuesta enviarReplicacion(const nlohmann::json& mensaje, std::chrono::milliseconds limite) override;
    std::optional<std::string> pedirInstantanea() override;

private:
    std::string url_;
    std::string tokenInterno_;
    std::chrono::milliseconds limiteInstantanea_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_CLIENTE_PAR_HPP

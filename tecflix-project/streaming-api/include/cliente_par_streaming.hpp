#ifndef STREAMING_CLIENTE_PAR_STREAMING_HPP
#define STREAMING_CLIENTE_PAR_STREAMING_HPP

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace tecflix::streaming {

struct ArchivoPaquete {
    std::string nombre;
    uint64_t bytes = 0;
};

// Llamadas directas a la otra instancia de Streaming (URL_PAR_STREAMING), sin pasar por HAProxy
// (SPEC 19.5). Todas con X-Token-Interno.
class IClienteParStreaming {
public:
    virtual ~IClienteParStreaming() = default;

    // POST /interno/videos/{id}/replicar: "tengo un paquete nuevo, cópialo". No espera la copia.
    virtual void avisarReplicar(const std::string& id) = 0;
    // GET /interno/videos/{id}/paquete. nullopt si el par no lo tiene completo o no responde.
    virtual std::optional<std::vector<ArchivoPaquete>> listarPaquete(const std::string& id) = 0;
    // GET /interno/videos/{id}/archivos/{nombre}, escrito en `destino` por bloques (nunca entero
    // en memoria). false si no se pudo.
    virtual bool descargar(const std::string& id, const std::string& nombre, const std::filesystem::path& destino) = 0;
    // El mismo archivo en memoria, para servir un segmento que todavía no se copió (SPEC 19.2).
    virtual std::optional<std::string> leer(const std::string& id, const std::string& nombre) = 0;
    // DELETE /interno/videos/{id}. Si el par no responde no es un error: lo limpia su reconciliación.
    virtual void eliminar(const std::string& id) = 0;
};

class ClienteParStreamingHttp : public IClienteParStreaming {
public:
    ClienteParStreamingHttp(std::string url, std::string tokenInterno,
                            std::chrono::seconds timeout = std::chrono::seconds(30));

    void avisarReplicar(const std::string& id) override;
    std::optional<std::vector<ArchivoPaquete>> listarPaquete(const std::string& id) override;
    bool descargar(const std::string& id, const std::string& nombre, const std::filesystem::path& destino) override;
    std::optional<std::string> leer(const std::string& id, const std::string& nombre) override;
    void eliminar(const std::string& id) override;

private:
    std::string url_;
    std::string tokenInterno_;
    std::chrono::seconds timeout_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_CLIENTE_PAR_STREAMING_HPP

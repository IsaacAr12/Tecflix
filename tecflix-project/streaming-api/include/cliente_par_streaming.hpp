#ifndef STREAMING_CLIENTE_PAR_STREAMING_HPP
#define STREAMING_CLIENTE_PAR_STREAMING_HPP

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "gestor_almacenamiento.hpp"

namespace tecflix::streaming {

// Endpoints internos del otro API de Streaming (SPEC 19.5 y 19.6). Va directo al puerto de la
// instancia del par (URL_PAR_STREAMING), no por HAProxy.
class IClientePar {
public:
    virtual ~IClientePar() = default;

    // POST /interno/videos/{id}/replicar. No espera la copia; devuelve false si no respondió.
    virtual bool avisarReplicar(const std::string& id) = 0;
    // GET /interno/videos/{id}/paquete. std::nullopt si el par no lo tiene completo o no responde.
    virtual std::optional<std::vector<GestorAlmacenamiento::ArchivoPaquete>> listarPaquete(const std::string& id) = 0;
    // GET /interno/videos/{id}/archivos/{nombre}, escrito en `destino` por bloques (nunca entero
    // en memoria). false si no se completó.
    virtual bool descargarArchivo(const std::string& id, const std::string& nombre,
                                  const std::filesystem::path& destino) = 0;
    // El mismo archivo en memoria, para servirlo como proxy de lectura (19.2). Los segmentos
    // son de pocos segundos de video, así que caben en memoria.
    virtual std::optional<std::string> leerArchivo(const std::string& id, const std::string& nombre) = 0;
    // DELETE /interno/videos/{id}. false si no respondió.
    virtual bool eliminar(const std::string& id) = 0;
};

class ClienteParHttp : public IClientePar {
public:
    ClienteParHttp(std::string url, std::string tokenInterno, int timeoutSegundos = 30);

    bool avisarReplicar(const std::string& id) override;
    std::optional<std::vector<GestorAlmacenamiento::ArchivoPaquete>> listarPaquete(const std::string& id) override;
    bool descargarArchivo(const std::string& id, const std::string& nombre,
                          const std::filesystem::path& destino) override;
    std::optional<std::string> leerArchivo(const std::string& id, const std::string& nombre) override;
    bool eliminar(const std::string& id) override;

private:
    std::string url_;
    std::string tokenInterno_;
    int timeoutSegundos_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_CLIENTE_PAR_STREAMING_HPP

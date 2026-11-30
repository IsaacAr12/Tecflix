#ifndef STREAMING_CLIENTE_METADATA_HPP
#define STREAMING_CLIENTE_METADATA_HPP

#include <cstdint>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

#include "tecflix/cliente_http_interno.hpp"

namespace tecflix::streaming {

// Lo que el API de streaming necesita saber de un video.
struct InfoVideo {
    std::string id;
    uint32_t autorId = 0;
    std::string estado;  // procesando | listo | error
    int64_t tamanoOriginalBytes = 0;
    std::vector<std::string> nodos;  // V2.0 (SPEC 18): máquinas con el paquete completo

    bool estaEn(const std::string& nodo) const;
};

// Filtro de GET /interno/videos (SPEC 18), para la reconciliación (19.4).
struct FiltroVideos {
    std::string estado;                    // vacío = cualquiera
    std::string faltaNodo;                 // vacío = sin filtro
    std::optional<int64_t> latidoAntesMs;  // milisegundos Unix
    int pagina = 1;
    int limite = 50;
};

// Comunicación con el API de metadata (SPEC 7.2). Interfaz para poder simularla en las pruebas.
class IClienteMetadata {
public:
    virtual ~IClienteMetadata() = default;

    // POST /videos (interno). Devuelve el id del video creado.
    virtual std::string crear(const nlohmann::json& datos) = 0;

    // GET /videos/{id} con el X-Usuario-Id del solicitante. Metadata aplica la regla de
    // visibilidad: nullopt si no existe o el usuario no lo puede ver (SPEC 6.7).
    virtual std::optional<InfoVideo> obtener(const std::string& id, uint32_t usuarioId) = 0;

    // PATCH /videos/{id} (interno).
    virtual void actualizarProcesamiento(const std::string& id, const nlohmann::json& cambios) = 0;

    // DELETE /videos/{id} (interno). Si ya no existía no es un error.
    virtual void eliminar(const std::string& id) = 0;

    // --- V2.0 (SPEC 18 y 19) ---
    // GET /videos/{id} sin usuario: existe o no, sin la regla de visibilidad.
    virtual std::optional<InfoVideo> obtenerInterno(const std::string& id) = 0;
    virtual std::vector<InfoVideo> listarInternos(const FiltroVideos& filtro) = 0;
    // PATCH con agregar_nodo / quitar_nodo.
    virtual void cambiarNodo(const std::string& id, const std::string& nodo, bool agregar) = 0;
    // PATCH con latido: true y nodo_procesando.
    virtual void latido(const std::string& id, const std::string& nodo) = 0;
    // PATCH condicional procesando -> error. false si otra instancia ya lo hizo (409).
    virtual bool marcarInterrumpido(const std::string& id, int64_t latidoAntesMs, const std::string& mensaje) = 0;
};

class ClienteMetadataHttp : public IClienteMetadata {
public:
    // url: una URL o una lista separada por comas (SPEC 15.3).
    ClienteMetadataHttp(const std::string& url, std::string tokenInterno, ClienteHttpInterno::Opciones opciones = {});

    std::string crear(const nlohmann::json& datos) override;
    std::optional<InfoVideo> obtener(const std::string& id, uint32_t usuarioId) override;
    void actualizarProcesamiento(const std::string& id, const nlohmann::json& cambios) override;
    void eliminar(const std::string& id) override;
    std::optional<InfoVideo> obtenerInterno(const std::string& id) override;
    std::vector<InfoVideo> listarInternos(const FiltroVideos& filtro) override;
    void cambiarNodo(const std::string& id, const std::string& nodo, bool agregar) override;
    void latido(const std::string& id, const std::string& nodo) override;
    bool marcarInterrumpido(const std::string& id, int64_t latidoAntesMs, const std::string& mensaje) override;

private:
    ClienteHttpInterno http_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_CLIENTE_METADATA_HPP

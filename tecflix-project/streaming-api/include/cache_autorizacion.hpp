#ifndef STREAMING_CACHE_AUTORIZACION_HPP
#define STREAMING_CACHE_AUTORIZACION_HPP

#include <chrono>
#include <cstdint>
#include <functional>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

#include "cliente_metadata.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix::streaming {

// Optimización O1 (SPEC 22): caché LRU de la respuesta de Metadata a GET /videos/{id}
// por (video, usuario). En la V1.0 cada segmento de video (uno cada 4 s por espectador)
// costaba una llamada a Metadata y una consulta a MongoDB.
//
// Solo se guardan las respuestas "listo" y "no existe / sin acceso" (404): un video que
// se está procesando cambia de estado pronto y la eliminación necesita el estado real.
// Ventana aceptada: un cambio de visibilidad hecho en el otro nodo tarda hasta la
// vigencia (5 s) en verse aquí.
//
// Segura entre hilos (un mutex). Una vigencia de 0 apaga la caché (CACHE_AUTORIZACION_SEG=0).
class CacheAutorizacion {
public:
    using Reloj = std::function<std::chrono::steady_clock::time_point()>;
    static constexpr size_t kMaximoEntradas = 10000;

    explicit CacheAutorizacion(std::chrono::seconds vigencia, size_t maximoEntradas = kMaximoEntradas,
                               Reloj reloj = {});

    bool activa() const { return vigencia_.count() > 0 && maximo_ > 0; }

    // true si hay una entrada vigente; `resultado` queda con lo guardado (nullopt = 404).
    bool buscar(const std::string& id, uint32_t usuarioId, std::optional<InfoVideo>& resultado);
    void guardar(const std::string& id, uint32_t usuarioId, const std::optional<InfoVideo>& resultado);
    // Borra las entradas de un video para todos los usuarios (al eliminarlo o cambiarlo).
    void invalidarVideo(const std::string& id);

    size_t tamano() const;

private:
    struct Entrada {
        std::string clave;
        std::string id;
        std::optional<InfoVideo> resultado;
        std::chrono::steady_clock::time_point vence;
    };

    static std::string clave(const std::string& id, uint32_t usuarioId);
    std::chrono::steady_clock::time_point ahora() const;

    std::chrono::seconds vigencia_;
    size_t maximo_;
    Reloj reloj_;
    mutable std::mutex mutex_;
    std::list<Entrada> entradas_;  // la más usada al frente
    std::unordered_map<std::string, std::list<Entrada>::iterator> indice_;
};

// Decorador de IClienteMetadata que consulta la caché antes de llamar a Metadata.
// ServicioStreaming no cambia: recibe este objeto en lugar del ClienteMetadataHttp.
class ClienteMetadataConCache : public IClienteMetadata {
public:
    ClienteMetadataConCache(IClienteMetadata& interno, CacheAutorizacion& cache);

    std::string crear(const nlohmann::json& datos) override;
    std::optional<InfoVideo> obtener(const std::string& id, uint32_t usuarioId) override;
    void actualizarProcesamiento(const std::string& id, const nlohmann::json& cambios) override;
    void eliminar(const std::string& id) override;
    // V2.0: las consultas internas no pasan por la caché (la reconciliación necesita el dato actual).
    std::optional<InfoVideo> obtenerInterno(const std::string& id) override { return interno_.obtenerInterno(id); }
    std::vector<InfoVideo> listarInternos(const std::string& estado, const std::string& faltaNodo,
                                          int64_t latidoAntesSeg, int pagina) override {
        return interno_.listarInternos(estado, faltaNodo, latidoAntesSeg, pagina);
    }
    bool marcarInterrumpido(const std::string& id, const std::string& mensaje, int64_t antiguedadSeg) override {
        cache_.invalidarVideo(id);
        return interno_.marcarInterrumpido(id, mensaje, antiguedadSeg);
    }

private:
    IClienteMetadata& interno_;
    CacheAutorizacion& cache_;
    Contador consultas_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_CACHE_AUTORIZACION_HPP

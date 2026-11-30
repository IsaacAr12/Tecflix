#ifndef STREAMING_CONTROLADOR_STREAMING_HPP
#define STREAMING_CONTROLADOR_STREAMING_HPP

#include <httplib.h>

#include <cstdint>
#include <string>

#include "replicador_paquetes.hpp"
#include "servicio_streaming.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix::streaming {

// Rutas REST del API de streaming (SPEC 8.2). Traduce entre HTTP y ServicioStreaming;
// no contiene lógica de negocio. Todas exigen X-Usuario-Id.
//
//   POST   /videos                        multipart: titulo, descripcion, tema, etiquetas, visibilidad y al final archivo
//   GET    /videos/{id}/manifest.mpd      application/dash+xml
//   GET    /videos/{id}/{segmento}.m4s    video/iso.segment, con soporte de Range
//   DELETE /videos/{id}
//
// V2.0 (SPEC 19.5), con X-Token-Interno, solo si se llamó a configurarInternos():
//   POST   /interno/videos/{id}/replicar          encola la copia desde el par; 202
//   GET    /interno/videos/{id}/paquete           {"archivos": [{"nombre", "bytes"}]}; 404 si no está completo
//   GET    /interno/videos/{id}/archivos/{nombre} el archivo, en flujo
//   DELETE /interno/videos/{id}                   borra la carpeta local; 204 aunque no existiera
class ControladorStreaming {
public:
    static constexpr size_t kLargoMaximoCampoTexto = 10 * 1024;

    ControladorStreaming(ServicioStreaming& servicio, uint64_t maximoBytesSubida);

    // Activa las rutas internas de la V2.0. Llamar antes de registrarRutas().
    void configurarInternos(std::string tokenInterno, ReplicadorPaquetes* replicador);

    void registrarRutas(httplib::Server& servidor);

    // "etiquetas" llega como texto JSON, por ejemplo ["btree","disco"].
    static std::vector<std::string> parsearEtiquetas(const std::string& texto);

    // Bytes que realmente se envían, considerando el encabezado Range.
    static uint64_t bytesEnviados(const httplib::Request& req, uint64_t tamanoArchivo);

private:
    void subir(const httplib::Request& req, httplib::Response& res, const httplib::ContentReader& lector);
    void servirArchivo(const httplib::Request& req, httplib::Response& res);
    void registrarRutasInternas(httplib::Server& servidor);

    ServicioStreaming& servicio_;
    uint64_t maximoBytesSubida_;
    std::string tokenInterno_;
    ReplicadorPaquetes* replicador_ = nullptr;
    Contador segmentosServidos_;
    Contador bytesServidos_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_CONTROLADOR_STREAMING_HPP

#include "controlador_interno.hpp"

#include <filesystem>

#include "tecflix/errores.hpp"
#include "tecflix/utilidades_http.hpp"

namespace tecflix::streaming {

namespace {

std::string idValidado(const httplib::Request& req) {
    const std::string id = req.matches[1];
    if (!GestorAlmacenamiento::idValido(id)) throw ErrorApi(TipoError::NoEncontrado, "El video no existe");
    return id;
}

}  // namespace

ControladorInterno::ControladorInterno(GestorAlmacenamiento& almacenamiento, ReplicadorPaquetes& replicador,
                                       std::string tokenInterno)
    : almacenamiento_(almacenamiento), replicador_(replicador), tokenInterno_(std::move(tokenInterno)) {}

void ControladorInterno::registrarRutas(httplib::Server& servidor) {
    servidor.Post(R"(/interno/videos/([^/]+)/replicar)", [this](const httplib::Request& req, httplib::Response& res) {
        http::verificarTokenInterno(req, tokenInterno_);
        replicador_.encolar(idValidado(req));
        http::responderJson(res, 202, {{"encolado", true}});
    });

    servidor.Get(R"(/interno/videos/([^/]+)/paquete)", [this](const httplib::Request& req, httplib::Response& res) {
        http::verificarTokenInterno(req, tokenInterno_);
        const auto archivos = almacenamiento_.paqueteCompleto(idValidado(req));
        if (!archivos) throw ErrorApi(TipoError::NoEncontrado, "Este nodo no tiene el paquete completo");
        nlohmann::json lista = nlohmann::json::array();
        for (const auto& archivo : *archivos) lista.push_back({{"nombre", archivo.nombre}, {"bytes", archivo.bytes}});
        http::responderJson(res, 200, {{"archivos", lista}});
    });

    servidor.Get(R"(/interno/videos/([^/]+)/archivos/([^/]+))",
                 [this](const httplib::Request& req, httplib::Response& res) {
                     http::verificarTokenInterno(req, tokenInterno_);
                     // Mismas validaciones de nombre que la reproducción (SPEC 8.4).
                     const std::filesystem::path ruta = almacenamiento_.rutaArchivo(idValidado(req), req.matches[2]);
                     if (!std::filesystem::is_regular_file(ruta)) {
                         throw ErrorApi(TipoError::NoEncontrado, "Archivo no encontrado");
                     }
                     res.set_file_content(ruta.string(), "application/octet-stream");
                 });

    servidor.Delete(R"(/interno/videos/([^/]+))", [this](const httplib::Request& req, httplib::Response& res) {
        http::verificarTokenInterno(req, tokenInterno_);
        almacenamiento_.eliminarVideo(idValidado(req));
        res.status = 204;
    });
}

}  // namespace tecflix::streaming

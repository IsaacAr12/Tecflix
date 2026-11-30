#include "cliente_metadata.hpp"

#include "gestor_almacenamiento.hpp"

namespace tecflix::streaming {

namespace {

// Los ids se validan antes de armar la URL.
void exigirIdValido(const std::string& id) {
    if (!GestorAlmacenamiento::idValido(id)) throw ErrorApi(TipoError::NoEncontrado, "El video no existe");
}

InfoVideo infoDesdeJson(const nlohmann::json& cuerpo, const std::string& id) {
    InfoVideo info;
    info.id = cuerpo.value("id", id);
    info.autorId = cuerpo.value("autor_id", 0u);
    info.estado = cuerpo.value("estado", "");
    info.tamanoOriginalBytes = cuerpo.value("tamano_original_bytes", int64_t{0});
    if (cuerpo.contains("nodos") && cuerpo["nodos"].is_array()) {
        for (const auto& nodo : cuerpo["nodos"]) {
            if (nodo.is_string()) info.nodos.push_back(nodo.get<std::string>());
        }
    }
    return info;
}

std::optional<InfoVideo> leerVideo(const ClienteHttpInterno& http, const httplib::Response& res, const std::string& id) {
    if (res.status == 404) return std::nullopt;
    if (res.status != 200) throw http.errorDeRespuesta(res, "obtener video");
    const nlohmann::json cuerpo = nlohmann::json::parse(res.body, nullptr, false);
    if (!cuerpo.is_object()) throw ErrorApi(TipoError::ServicioNoDisponible, "Respuesta ilegible del API de metadata");
    return infoDesdeJson(cuerpo, id);
}

}  // namespace

bool InfoVideo::estaEn(const std::string& nodo) const {
    for (const auto& n : nodos) {
        if (n == nodo) return true;
    }
    return false;
}

ClienteMetadataHttp::ClienteMetadataHttp(const std::string& url, std::string tokenInterno,
                                         ClienteHttpInterno::Opciones opciones)
    : http_(url, std::move(tokenInterno), "API de metadata", std::move(opciones)) {}

std::string ClienteMetadataHttp::crear(const nlohmann::json& datos) {
    const httplib::Response res = http_.post("/videos", datos);
    if (res.status != 201) throw http_.errorDeRespuesta(res, "crear video");
    const nlohmann::json cuerpo = nlohmann::json::parse(res.body, nullptr, false);
    if (!cuerpo.is_object() || !cuerpo.contains("id") || !cuerpo["id"].is_string()) {
        throw ErrorApi(TipoError::ServicioNoDisponible, "El API de metadata no devolvió el id del video");
    }
    return cuerpo["id"].get<std::string>();
}

std::optional<InfoVideo> ClienteMetadataHttp::obtener(const std::string& id, uint32_t usuarioId) {
    exigirIdValido(id);
    return leerVideo(http_, http_.get("/videos/" + id, {{"X-Usuario-Id", std::to_string(usuarioId)}}), id);
}

void ClienteMetadataHttp::actualizarProcesamiento(const std::string& id, const nlohmann::json& cambios) {
    exigirIdValido(id);
    const httplib::Response res = http_.patch("/videos/" + id, cambios);
    if (res.status != 200) throw http_.errorDeRespuesta(res, "actualizar procesamiento");
}

void ClienteMetadataHttp::eliminar(const std::string& id) {
    exigirIdValido(id);
    const httplib::Response res = http_.eliminar("/videos/" + id);
    if (res.status != 204 && res.status != 404) throw http_.errorDeRespuesta(res, "eliminar video");
}

std::optional<InfoVideo> ClienteMetadataHttp::obtenerInterno(const std::string& id) {
    exigirIdValido(id);
    return leerVideo(http_, http_.get("/videos/" + id), id);
}

std::vector<InfoVideo> ClienteMetadataHttp::listarInternos(const FiltroVideos& filtro) {
    httplib::Params parametros{{"pagina", std::to_string(filtro.pagina)}, {"limite", std::to_string(filtro.limite)}};
    if (!filtro.estado.empty()) parametros.emplace("estado", filtro.estado);
    if (!filtro.faltaNodo.empty()) parametros.emplace("falta_nodo", filtro.faltaNodo);
    if (filtro.latidoAntesMs) parametros.emplace("latido_antes", std::to_string(*filtro.latidoAntesMs));
    const httplib::Response res = http_.get(httplib::append_query_params("/interno/videos", parametros));
    if (res.status != 200) throw http_.errorDeRespuesta(res, "listar videos internos");
    const nlohmann::json cuerpo = nlohmann::json::parse(res.body, nullptr, false);
    if (!cuerpo.is_object() || !cuerpo.contains("videos") || !cuerpo["videos"].is_array()) {
        throw ErrorApi(TipoError::ServicioNoDisponible, "Respuesta ilegible del API de metadata");
    }
    std::vector<InfoVideo> videos;
    for (const auto& video : cuerpo["videos"]) {
        if (video.is_object()) videos.push_back(infoDesdeJson(video, ""));
    }
    return videos;
}

void ClienteMetadataHttp::cambiarNodo(const std::string& id, const std::string& nodo, bool agregar) {
    actualizarProcesamiento(id, {{agregar ? "agregar_nodo" : "quitar_nodo", nodo}});
}

void ClienteMetadataHttp::latido(const std::string& id, const std::string& nodo) {
    actualizarProcesamiento(id, {{"latido", true}, {"nodo_procesando", nodo}});
}

bool ClienteMetadataHttp::marcarInterrumpido(const std::string& id, int64_t latidoAntesMs, const std::string& mensaje) {
    exigirIdValido(id);
    const httplib::Response res =
        http_.patch("/videos/" + id, {{"estado", "error"}, {"mensaje_error", mensaje}, {"latido_antes", latidoAntesMs}});
    if (res.status == 200) return true;
    if (res.status == 409 || res.status == 404) return false;
    throw http_.errorDeRespuesta(res, "marcar transcodificación interrumpida");
}

}  // namespace tecflix::streaming

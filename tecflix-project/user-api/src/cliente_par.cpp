#include "cliente_par.hpp"

#include <httplib.h>

#include "tecflix/telemetria.hpp"

namespace tecflix::usuarios {

namespace {

void configurar(httplib::Client& cliente, std::chrono::milliseconds timeout) {
    const auto segundos = std::chrono::duration_cast<std::chrono::seconds>(timeout);
    const auto microsegundos = std::chrono::duration_cast<std::chrono::microseconds>(timeout - segundos);
    cliente.set_connection_timeout(segundos.count(), microsegundos.count());
    cliente.set_read_timeout(segundos.count(), microsegundos.count());
    cliente.set_write_timeout(segundos.count(), microsegundos.count());
}

std::string codigoDeError(const std::string& cuerpo) {
    const auto json = nlohmann::json::parse(cuerpo, nullptr, false);
    if (json.is_object() && json.contains("error") && json["error"].is_object()) {
        return json["error"].value("codigo", "");
    }
    return "";
}

}  // namespace

ClienteParHttp::ClienteParHttp(std::string url, std::string tokenInterno, Opciones opciones)
    : url_(std::move(url)), tokenInterno_(std::move(tokenInterno)), opciones_(opciones) {}

ResultadoReplicacion ClienteParHttp::enviarReplicacion(const nlohmann::json& mensaje) {
    httplib::Client cliente(url_);
    configurar(cliente, opciones_.timeoutReplicacion);
    httplib::Headers encabezados{{"X-Token-Interno", tokenInterno_}};
    Telemetria::inyectarContexto(encabezados);
    const auto respuesta = cliente.Post("/interno/replicacion", encabezados, mensaje.dump(), "application/json");
    if (!respuesta) return ResultadoReplicacion::Fallo;
    if (respuesta->status == 200) return ResultadoReplicacion::Aceptada;
    if (respuesta->status == 409) {
        return codigoDeError(respuesta->body) == "EPOCA_OBSOLETA" ? ResultadoReplicacion::EpocaObsoleta
                                                                   : ResultadoReplicacion::Conflicto;
    }
    return ResultadoReplicacion::Fallo;
}

std::optional<nlohmann::json> ClienteParHttp::pedirInstantanea() {
    httplib::Client cliente(url_);
    configurar(cliente, opciones_.timeoutInstantanea);
    const auto respuesta = cliente.Get("/interno/instantanea", {{"X-Token-Interno", tokenInterno_}});
    if (!respuesta || respuesta->status != 200) return std::nullopt;
    auto cuerpo = nlohmann::json::parse(respuesta->body, nullptr, false);
    if (!cuerpo.is_object()) return std::nullopt;
    return cuerpo;
}

bool ClienteParHttp::confirmarInstantanea(const std::string& nodo, uint64_t secuencia) {
    httplib::Client cliente(url_);
    configurar(cliente, opciones_.timeoutInstantanea);
    const nlohmann::json cuerpo = {{"nodo", nodo}, {"secuencia", secuencia}};
    const auto respuesta = cliente.Post("/interno/instantanea/confirmar", {{"X-Token-Interno", tokenInterno_}},
                                        cuerpo.dump(), "application/json");
    return respuesta && respuesta->status == 204;
}

}  // namespace tecflix::usuarios

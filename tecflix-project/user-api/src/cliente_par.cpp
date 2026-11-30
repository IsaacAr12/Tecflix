#include "cliente_par.hpp"

#include <httplib.h>

#include "tecflix/telemetria.hpp"

namespace tecflix::usuarios {

namespace {

void aplicarLimite(httplib::Client& cliente, std::chrono::milliseconds limite) {
    const auto segundos = std::chrono::duration_cast<std::chrono::seconds>(limite);
    const auto micro = std::chrono::duration_cast<std::chrono::microseconds>(limite - segundos);
    cliente.set_connection_timeout(segundos.count(), micro.count());
    cliente.set_read_timeout(segundos.count(), micro.count());
    cliente.set_write_timeout(segundos.count(), micro.count());
}

std::string codigoDeError(const std::string& cuerpo) {
    const auto json = nlohmann::json::parse(cuerpo, nullptr, false);
    if (json.is_object() && json.contains("error") && json["error"].is_object() && json["error"].contains("codigo") &&
        json["error"]["codigo"].is_string()) {
        return json["error"]["codigo"].get<std::string>();
    }
    return "";
}

}  // namespace

ClienteParHttp::ClienteParHttp(std::string url, std::string tokenInterno, std::chrono::milliseconds limiteInstantanea)
    : url_(std::move(url)), tokenInterno_(std::move(tokenInterno)), limiteInstantanea_(limiteInstantanea) {}

IClientePar::Respuesta ClienteParHttp::enviarReplicacion(const nlohmann::json& mensaje,
                                                         std::chrono::milliseconds limite) {
    httplib::Client cliente(url_);
    aplicarLimite(cliente, limite);
    httplib::Headers encabezados{{"X-Token-Interno", tokenInterno_}};
    Telemetria::inyectarContexto(encabezados);
    const auto resultado = cliente.Post("/interno/replicacion", encabezados, mensaje.dump(), "application/json");
    if (!resultado) return Respuesta::SinRespuesta;
    if (resultado->status == 200) return Respuesta::Aceptada;
    if (resultado->status == 409) {
        return codigoDeError(resultado->body) == "EPOCA_OBSOLETA" ? Respuesta::EpocaObsoleta : Respuesta::Conflicto;
    }
    return Respuesta::SinRespuesta;
}

std::optional<std::string> ClienteParHttp::pedirInstantanea() {
    httplib::Client cliente(url_);
    aplicarLimite(cliente, limiteInstantanea_);
    // Si el par está apagado, no se espera todo el límite para saberlo.
    cliente.set_connection_timeout(2, 0);
    httplib::Headers encabezados{{"X-Token-Interno", tokenInterno_}};
    const auto resultado = cliente.Get("/interno/instantanea", encabezados);
    if (!resultado || resultado->status != 200) return std::nullopt;
    return resultado->body;
}

}  // namespace tecflix::usuarios

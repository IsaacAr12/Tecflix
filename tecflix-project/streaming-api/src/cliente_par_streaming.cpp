#include "cliente_par_streaming.hpp"

#include <httplib.h>

#include <fstream>
#include <nlohmann/json.hpp>

#include "tecflix/telemetria.hpp"

namespace tecflix::streaming {

namespace {

constexpr int kTimeoutAviso = 2;

}  // namespace

ClienteParHttp::ClienteParHttp(std::string url, std::string tokenInterno, int timeoutSegundos)
    : url_(std::move(url)), tokenInterno_(std::move(tokenInterno)), timeoutSegundos_(timeoutSegundos) {}

bool ClienteParHttp::avisarReplicar(const std::string& id) {
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(kTimeoutAviso, 0);
    cliente.set_read_timeout(kTimeoutAviso, 0);
    httplib::Headers encabezados{{"X-Token-Interno", tokenInterno_}};
    Telemetria::inyectarContexto(encabezados);
    const auto res = cliente.Post("/interno/videos/" + id + "/replicar", encabezados, "", "application/json");
    return res && res->status == 202;
}

std::optional<std::vector<GestorAlmacenamiento::ArchivoPaquete>> ClienteParHttp::listarPaquete(const std::string& id) {
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(kTimeoutAviso, 0);
    cliente.set_read_timeout(timeoutSegundos_, 0);
    const auto res = cliente.Get("/interno/videos/" + id + "/paquete", {{"X-Token-Interno", tokenInterno_}});
    if (!res || res->status != 200) return std::nullopt;
    const auto cuerpo = nlohmann::json::parse(res->body, nullptr, false);
    if (!cuerpo.is_object() || !cuerpo.contains("archivos") || !cuerpo["archivos"].is_array()) return std::nullopt;
    std::vector<GestorAlmacenamiento::ArchivoPaquete> archivos;
    for (const auto& archivo : cuerpo["archivos"]) {
        if (!archivo.is_object() || !archivo.contains("nombre") || !archivo["nombre"].is_string() ||
            !archivo.contains("bytes") || !archivo["bytes"].is_number_unsigned()) {
            return std::nullopt;
        }
        archivos.push_back({archivo["nombre"].get<std::string>(), archivo["bytes"].get<uint64_t>()});
    }
    return archivos;
}

bool ClienteParHttp::descargarArchivo(const std::string& id, const std::string& nombre,
                                      const std::filesystem::path& destino) {
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(kTimeoutAviso, 0);
    cliente.set_read_timeout(timeoutSegundos_, 0);
    std::ofstream archivo(destino, std::ios::binary | std::ios::trunc);
    if (!archivo) return false;
    int estado = 0;
    const auto res = cliente.Get(
        "/interno/videos/" + id + "/archivos/" + nombre, {{"X-Token-Interno", tokenInterno_}},
        [&estado](const httplib::Response& respuesta) {
            estado = respuesta.status;
            return estado == 200;
        },
        [&archivo](const char* datos, size_t largo) {
            archivo.write(datos, static_cast<std::streamsize>(largo));
            return static_cast<bool>(archivo);
        });
    archivo.flush();
    return res && estado == 200 && static_cast<bool>(archivo);
}

std::optional<std::string> ClienteParHttp::leerArchivo(const std::string& id, const std::string& nombre) {
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(kTimeoutAviso, 0);
    cliente.set_read_timeout(timeoutSegundos_, 0);
    const auto res = cliente.Get("/interno/videos/" + id + "/archivos/" + nombre, {{"X-Token-Interno", tokenInterno_}});
    if (!res || res->status != 200) return std::nullopt;
    return res->body;
}

bool ClienteParHttp::eliminar(const std::string& id) {
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(kTimeoutAviso, 0);
    cliente.set_read_timeout(kTimeoutAviso, 0);
    const auto res = cliente.Delete("/interno/videos/" + id, {{"X-Token-Interno", tokenInterno_}});
    return res && res->status == 204;
}

}  // namespace tecflix::streaming

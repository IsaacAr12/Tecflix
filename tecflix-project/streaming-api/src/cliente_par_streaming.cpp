#include "cliente_par_streaming.hpp"

#include <httplib.h>

#include <fstream>
#include <nlohmann/json.hpp>

#include "gestor_almacenamiento.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix::streaming {

namespace {

// Los ids y nombres se validan antes de armar la URL (igual que en 8.4).
bool rutaValida(const std::string& id, const std::string& nombre) {
    return GestorAlmacenamiento::idValido(id) &&
           (nombre.empty() || nombre == "manifest.mpd" || GestorAlmacenamiento::nombreSegmentoValido(nombre));
}

}  // namespace

ClienteParStreamingHttp::ClienteParStreamingHttp(std::string url, std::string tokenInterno, std::chrono::seconds timeout)
    : url_(std::move(url)), tokenInterno_(std::move(tokenInterno)), timeout_(timeout) {}

void ClienteParStreamingHttp::avisarReplicar(const std::string& id) {
    if (!rutaValida(id, "")) return;
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(2);
    cliente.set_read_timeout(2);
    httplib::Headers encabezados{{"X-Token-Interno", tokenInterno_}};
    Telemetria::inyectarContexto(encabezados);
    cliente.Post("/interno/videos/" + id + "/replicar", encabezados, "", "application/json");
}

std::optional<std::vector<ArchivoPaquete>> ClienteParStreamingHttp::listarPaquete(const std::string& id) {
    if (!rutaValida(id, "")) return std::nullopt;
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(timeout_.count());
    cliente.set_read_timeout(timeout_.count());
    const auto respuesta = cliente.Get("/interno/videos/" + id + "/paquete", {{"X-Token-Interno", tokenInterno_}});
    if (!respuesta || respuesta->status != 200) return std::nullopt;
    const auto cuerpo = nlohmann::json::parse(respuesta->body, nullptr, false);
    if (!cuerpo.is_object() || !cuerpo.contains("archivos") || !cuerpo["archivos"].is_array()) return std::nullopt;
    std::vector<ArchivoPaquete> archivos;
    for (const auto& archivo : cuerpo["archivos"]) {
        if (!archivo.is_object() || !archivo.contains("nombre") || !archivo["nombre"].is_string() ||
            !archivo.contains("bytes") || !archivo["bytes"].is_number_unsigned()) {
            return std::nullopt;
        }
        archivos.push_back({archivo["nombre"].get<std::string>(), archivo["bytes"].get<uint64_t>()});
    }
    return archivos;
}

bool ClienteParStreamingHttp::descargar(const std::string& id, const std::string& nombre,
                                        const std::filesystem::path& destino) {
    if (!rutaValida(id, nombre)) return false;
    std::ofstream archivo(destino, std::ios::binary | std::ios::trunc);
    if (!archivo) return false;
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(timeout_.count());
    cliente.set_read_timeout(timeout_.count());
    int estado = 0;
    const auto respuesta = cliente.Get(
        "/interno/videos/" + id + "/archivos/" + nombre, {{"X-Token-Interno", tokenInterno_}},
        [&estado](const httplib::Response& res) {
            estado = res.status;
            return res.status == 200;
        },
        [&archivo](const char* datos, size_t largo) {
            archivo.write(datos, static_cast<std::streamsize>(largo));
            return static_cast<bool>(archivo);
        });
    archivo.close();
    return respuesta && estado == 200 && archivo;
}

std::optional<std::string> ClienteParStreamingHttp::leer(const std::string& id, const std::string& nombre) {
    if (!rutaValida(id, nombre)) return std::nullopt;
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(2);
    cliente.set_read_timeout(timeout_.count());
    const auto respuesta =
        cliente.Get("/interno/videos/" + id + "/archivos/" + nombre, {{"X-Token-Interno", tokenInterno_}});
    if (!respuesta || respuesta->status != 200) return std::nullopt;
    return respuesta->body;
}

void ClienteParStreamingHttp::eliminar(const std::string& id) {
    if (!rutaValida(id, "")) return;
    httplib::Client cliente(url_);
    cliente.set_connection_timeout(2);
    cliente.set_read_timeout(timeout_.count());
    cliente.Delete("/interno/videos/" + id, {{"X-Token-Interno", tokenInterno_}});
}

}  // namespace tecflix::streaming

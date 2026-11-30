#include "cliente_usuarios.hpp"

#include <nlohmann/json.hpp>
#include <random>
#include <sstream>
#include <thread>

namespace tecflix::streaming {

namespace {

nlohmann::json cuerpoObjeto(const httplib::Response& res) {
    nlohmann::json cuerpo = nlohmann::json::parse(res.body, nullptr, false);
    if (!cuerpo.is_object()) throw ErrorApi(TipoError::ServicioNoDisponible, "Respuesta ilegible del API de usuarios");
    return cuerpo;
}

uint64_t leerBytes(const nlohmann::json& cuerpo, const char* campo) {
    if (!cuerpo.contains(campo) || !cuerpo[campo].is_number_integer()) {
        throw ErrorApi(TipoError::ServicioNoDisponible, std::string("El API de usuarios no devolvió '") + campo + "'");
    }
    return cuerpo[campo].get<uint64_t>();
}

httplib::Headers comoUsuario(uint32_t usuarioId) { return {{"X-Usuario-Id", std::to_string(usuarioId)}}; }

}  // namespace

ClienteUsuariosHttp::ClienteUsuariosHttp(const std::string& url, std::string tokenInterno,
                                         ClienteHttpInterno::Opciones opciones)
    : http_(url, std::move(tokenInterno), "API de usuarios", std::move(opciones)) {}

InfoCuota ClienteUsuariosHttp::obtenerCuota(uint32_t usuarioId) {
    const std::string ruta = "/usuarios/" + std::to_string(usuarioId) + "/cuota";
    const httplib::Response res = http_.get(ruta, comoUsuario(usuarioId));
    if (res.status != 200) throw http_.errorDeRespuesta(res, "consultar cuota");
    const nlohmann::json cuerpo = cuerpoObjeto(res);
    return {leerBytes(cuerpo, "cuota_bytes"), leerBytes(cuerpo, "usado_bytes"), leerBytes(cuerpo, "disponible_bytes")};
}

std::string ClienteUsuariosHttp::obtenerNombre(uint32_t usuarioId) {
    const httplib::Response res = http_.get("/usuarios/" + std::to_string(usuarioId), comoUsuario(usuarioId));
    if (res.status != 200) throw http_.errorDeRespuesta(res, "consultar usuario");
    const nlohmann::json cuerpo = cuerpoObjeto(res);
    if (!cuerpo.contains("nombre_usuario") || !cuerpo["nombre_usuario"].is_string()) {
        throw ErrorApi(TipoError::ServicioNoDisponible, "El API de usuarios no devolvió 'nombre_usuario'");
    }
    return cuerpo["nombre_usuario"].get<std::string>();
}

std::string ClienteUsuariosHttp::nuevoIdOperacion() {
    // UUID versión 4 (aleatorio).
    static thread_local std::mt19937_64 generador{std::random_device{}()};
    uint64_t alto = generador();
    uint64_t bajo = generador();
    alto = (alto & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
    bajo = (bajo & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
    std::ostringstream texto;
    texto << std::hex;
    texto.fill('0');
    texto.width(8);
    texto << (alto >> 32) << '-';
    texto.width(4);
    texto << ((alto >> 16) & 0xFFFF) << '-';
    texto.width(4);
    texto << (alto & 0xFFFF) << '-';
    texto.width(4);
    texto << (bajo >> 48) << '-';
    texto.width(12);
    texto << (bajo & 0xFFFFFFFFFFFFULL);
    return texto.str();
}

void ClienteUsuariosHttp::registrarUso(uint32_t usuarioId, int64_t deltaBytes) {
    registrarUso(usuarioId, deltaBytes, nuevoIdOperacion());
}

void ClienteUsuariosHttp::registrarUso(uint32_t usuarioId, int64_t deltaBytes, const std::string& idOperacion) {
    const std::string ruta = "/usuarios/" + std::to_string(usuarioId) + "/uso";
    const std::chrono::milliseconds esperas[] = {std::chrono::milliseconds(200), std::chrono::milliseconds(400),
                                                 std::chrono::milliseconds(800)};
    for (size_t intento = 0;; ++intento) {
        try {
            const httplib::Response res =
                http_.post(ruta, {{"delta_bytes", deltaBytes}}, {{"X-Id-Operacion", idOperacion}});
            if (res.status == 200 || res.status == 204) return;
            // 503 (NO_ES_PRIMARIO mientras cambia el líder) o 5xx: no se aplicó o se puede repetir.
            if (res.status < 500 || intento == 3) throw http_.errorDeRespuesta(res, "registrar uso");
        } catch (const ErrorApi& e) {
            if (e.tipo() != TipoError::ServicioNoDisponible || intento == 3) throw;
        }
        if (esperar) {
            esperar(esperas[intento]);
        } else {
            std::this_thread::sleep_for(esperas[intento]);
        }
    }
}

}  // namespace tecflix::streaming

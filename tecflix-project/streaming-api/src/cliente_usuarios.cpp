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
                                         ClienteHttpInterno::Opciones opciones, std::chrono::milliseconds esperaReintento)
    : http_(url, std::move(tokenInterno), "API de usuarios", std::move(opciones)), esperaReintento_(esperaReintento) {}

std::string ClienteUsuariosHttp::nuevoIdOperacion() {
    static thread_local std::mt19937_64 generador{std::random_device{}()};
    std::ostringstream texto;
    texto << std::hex;
    for (int i = 0; i < 2; ++i) {
        const uint64_t parte = generador();
        for (int corrimiento = 60; corrimiento >= 0; corrimiento -= 4) texto << ((parte >> corrimiento) & 0xF);
    }
    return texto.str();
}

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

void ClienteUsuariosHttp::registrarUso(uint32_t usuarioId, int64_t deltaBytes) {
    registrarUsoConId(usuarioId, deltaBytes, nuevoIdOperacion());
}

void ClienteUsuariosHttp::registrarUsoConId(uint32_t usuarioId, int64_t deltaBytes, const std::string& idOperacion) {
    const std::string ruta = "/usuarios/" + std::to_string(usuarioId) + "/uso";
    for (int intento = 0;; ++intento) {
        try {
            const httplib::Response res =
                http_.post(ruta, {{"delta_bytes", deltaBytes}}, {{"X-Id-Operacion", idOperacion}});
            if (res.status == 200 || res.status == 204) return;
            // 503 en una escritura de Usuarios: no hay primario en este momento (elección en curso).
            if (res.status != 503 || intento == kReintentos) throw http_.errorDeRespuesta(res, "registrar uso");
        } catch (const ErrorApi& e) {
            // Sin respuesta: no se sabe si se aplicó; repetir con el mismo id es seguro.
            if (e.tipo() != TipoError::ServicioNoDisponible || intento == kReintentos) throw;
        }
        std::this_thread::sleep_for(esperaReintento_ * (1 << intento));
    }
}

}  // namespace tecflix::streaming

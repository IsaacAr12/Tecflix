#include "controlador_usuarios.hpp"

#include <limits>

#include "tecflix/errores.hpp"
#include "tecflix/utilidades_http.hpp"

namespace tecflix::usuarios {

namespace {

// delta_bytes debe ser un entero que quepa en int64_t.
int64_t leerDelta(const nlohmann::json& cuerpo) {
    for (const auto& [nombre, valor] : cuerpo.items()) {
        if (nombre != "delta_bytes") throw ErrorApi(TipoError::DatosInvalidos, "Campo no permitido: '" + nombre + "'");
        (void)valor;
    }
    const auto delta = cuerpo.find("delta_bytes");
    if (delta == cuerpo.end() || !delta->is_number_integer()) {
        throw ErrorApi(TipoError::DatosInvalidos, "delta_bytes debe ser un entero");
    }
    if (delta->is_number_unsigned() &&
        delta->get<uint64_t>() > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        throw ErrorApi(TipoError::DatosInvalidos, "delta_bytes es demasiado grande");
    }
    return delta->get<int64_t>();
}

}  // namespace

ControladorUsuarios::ControladorUsuarios(ServicioUsuarios& servicio, std::string tokenInterno, Replicador* replicador)
    : servicio_(servicio), tokenInterno_(std::move(tokenInterno)), replicador_(replicador) {}

uint32_t ControladorUsuarios::idDeLaRuta(const httplib::Request& req) {
    uint32_t id = 0;
    if (!http::parsearIdUsuario(req.matches[1], id)) {
        throw ErrorApi(TipoError::DatosInvalidos, "El id de usuario debe ser un entero entre 1 y 4294967295");
    }
    return id;
}

Solicitante ControladorUsuarios::identificar(const httplib::Request& req) const {
    if (http::tieneTokenInterno(req, tokenInterno_)) return Solicitante::deApiInterno();
    return Solicitante::deUsuario(http::usuarioSolicitante(req));
}

void ControladorUsuarios::registrarRutas(httplib::Server& servidor) {
    servidor.Post("/usuarios", [this](const httplib::Request& req, httplib::Response& res) {
        http::responderJson(res, 201, servicio_.registrar(http::parsearObjetoJson(req.body)).aJson());
    });

    servidor.Post("/usuarios/login", [this](const httplib::Request& req, httplib::Response& res) {
        http::responderJson(res, 200, servicio_.iniciarSesion(http::parsearObjetoJson(req.body)).aJson());
    });

    servidor.Get(R"(/usuarios/([^/]+)/cuota)", [this](const httplib::Request& req, httplib::Response& res) {
        const uint32_t id = idDeLaRuta(req);
        const Solicitante solicitante = identificar(req);
        http::responderJson(res, 200, servicio_.obtener(id, solicitante).cuotaAJson());
    });

    servidor.Post(R"(/usuarios/([^/]+)/uso)", [this](const httplib::Request& req, httplib::Response& res) {
        const uint32_t id = idDeLaRuta(req);
        http::verificarTokenInterno(req, tokenInterno_);
        const int64_t delta = leerDelta(http::parsearObjetoJson(req.body));
        http::responderJson(res, 200, servicio_.registrarUso(id, delta, req.get_header_value("X-Id-Operacion")));
    });

    servidor.Get(R"(/usuarios/([^/]+))", [this](const httplib::Request& req, httplib::Response& res) {
        const uint32_t id = idDeLaRuta(req);
        const Solicitante solicitante = identificar(req);
        http::responderJson(res, 200, servicio_.obtener(id, solicitante).aJson());
    });

    servidor.Put(R"(/usuarios/([^/]+))", [this](const httplib::Request& req, httplib::Response& res) {
        const uint32_t id = idDeLaRuta(req);
        const Solicitante solicitante = identificar(req);
        http::responderJson(res, 200,
                            servicio_.actualizar(id, solicitante, http::parsearObjetoJson(req.body)).aJson());
    });

    servidor.Delete(R"(/usuarios/([^/]+))", [this](const httplib::Request& req, httplib::Response& res) {
        const uint32_t id = idDeLaRuta(req);
        const Solicitante solicitante = identificar(req);
        servicio_.eliminar(id, solicitante);
        res.status = 204;
    });

    registrarRutasReplicacion(servidor);
}

void ControladorUsuarios::registrarRutasReplicacion(httplib::Server& servidor) {
    // Solo para el health check de HAProxy (SPEC 15.2): sin autenticación y sin datos.
    servidor.Get("/salud/escritura", [this](const httplib::Request&, httplib::Response& res) {
        if (replicador_ != nullptr && !replicador_->puedeEscribir()) {
            throw ErrorApi(TipoError::NoEsPrimario, "Esta instancia no es la primaria");
        }
        http::responderJson(res, 200, {{"rol", "primario"}});
    });

    servidor.Post("/interno/replicacion", [this](const httplib::Request& req, httplib::Response& res) {
        http::verificarTokenInterno(req, tokenInterno_);
        if (replicador_ == nullptr) throw ErrorApi(TipoError::NoEncontrado, "La replicación no está activa");
        switch (replicador_->aplicarReplicacion(http::parsearObjetoJson(req.body))) {
            case ResultadoReplicacion::Aceptada:
                http::responderJson(res, 200, {{"secuencia", replicador_->secuencia()}});
                return;
            case ResultadoReplicacion::EpocaObsoleta:
                throw ErrorApi(TipoError::EpocaObsoleta, "La replicación viene de un primario con una época vieja");
            default:
                throw ErrorApi(TipoError::Conflicto, "La réplica necesita una instantánea");
        }
    });

    servidor.Get("/interno/instantanea", [this](const httplib::Request& req, httplib::Response& res) {
        http::verificarTokenInterno(req, tokenInterno_);
        if (replicador_ == nullptr) throw ErrorApi(TipoError::NoEncontrado, "La replicación no está activa");
        http::responderJson(res, 200, replicador_->crearInstantanea());
    });

    servidor.Post("/interno/instantanea/confirmar", [this](const httplib::Request& req, httplib::Response& res) {
        http::verificarTokenInterno(req, tokenInterno_);
        if (replicador_ == nullptr) throw ErrorApi(TipoError::NoEncontrado, "La replicación no está activa");
        const nlohmann::json cuerpo = http::parsearObjetoJson(req.body);
        if (!cuerpo.contains("nodo") || !cuerpo["nodo"].is_string() || !cuerpo.contains("secuencia") ||
            !cuerpo["secuencia"].is_number_unsigned()) {
            throw ErrorApi(TipoError::DatosInvalidos, "Se esperan 'nodo' (texto) y 'secuencia' (entero)");
        }
        replicador_->confirmarInstantanea(cuerpo["nodo"].get<std::string>(), cuerpo["secuencia"].get<uint64_t>());
        res.status = 204;
    });
}

}  // namespace tecflix::usuarios

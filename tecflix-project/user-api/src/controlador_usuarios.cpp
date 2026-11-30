#include "controlador_usuarios.hpp"

#include <algorithm>
#include <limits>
#include <memory>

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

ControladorUsuarios::ControladorUsuarios(ServicioUsuarios& servicio, std::string tokenInterno,
                                         std::function<bool()> puedeEscribir,
                                         std::function<void(bool)> alTerminarInstantanea)
    : servicio_(servicio),
      tokenInterno_(std::move(tokenInterno)),
      puedeEscribir_(std::move(puedeEscribir)),
      alTerminarInstantanea_(std::move(alTerminarInstantanea)) {}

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
        http::responderJson(res, 200, servicio_.registrarUsoIdempotente(id, delta, req.get_header_value("X-Id-Operacion")));
    });

    servidor.Get("/salud/escritura", [this](const httplib::Request&, httplib::Response& res) {
        res.status = (!puedeEscribir_ || puedeEscribir_()) ? 200 : 503;
    });

    servidor.Post("/interno/replicacion", [this](const httplib::Request& req, httplib::Response& res) {
        http::verificarTokenInterno(req, tokenInterno_);
        const nlohmann::json mensaje = http::parsearObjetoJson(req.body);
        switch (servicio_.aplicarReplicacion(mensaje)) {
            case Replicador::Resultado::Aceptada:
                http::responderJson(res, 200, {{"secuencia", mensaje["secuencia"]}});
                return;
            case Replicador::Resultado::EpocaObsoleta:
                http::responderJson(res, 409, {{"error", {{"codigo", "EPOCA_OBSOLETA"},
                                                         {"mensaje", "La época de la replicación es vieja"}}}});
                return;
            case Replicador::Resultado::Conflicto:
                http::responderJson(res, 409, {{"error", {{"codigo", "CONFLICTO"},
                                                         {"mensaje", "La réplica necesita una instantánea"}}}});
                return;
        }
    });

    servidor.Get("/interno/instantanea", [this](const httplib::Request& req, httplib::Response& res) {
        http::verificarTokenInterno(req, tokenInterno_);
        auto contenido = std::make_shared<std::string>(servicio_.generarInstantanea());
        auto avisar = alTerminarInstantanea_;
        res.status = 200;
        // Con un proveedor de contenido, httplib avisa cuando terminó de enviar (17.4, paso 4).
        res.set_content_provider(
            contenido->size(), "application/octet-stream",
            [contenido](size_t desde, size_t largo, httplib::DataSink& sink) {
                return sink.write(contenido->data() + desde, std::min(largo, contenido->size() - desde));
            },
            [avisar](bool exito) {
                if (avisar) avisar(exito);
            });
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
}

}  // namespace tecflix::usuarios

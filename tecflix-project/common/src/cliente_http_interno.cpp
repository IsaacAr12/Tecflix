#include "tecflix/cliente_http_interno.hpp"

#include <map>
#include <mutex>
#include <unordered_map>

#include "opentelemetry/trace/scope.h"
#include "opentelemetry/trace/span.h"
#include "tecflix/configuracion.hpp"

namespace tecflix {

namespace api_trace = opentelemetry::trace;

namespace {

const std::map<std::string, TipoError>& tiposPorCodigo() {
    static const std::map<std::string, TipoError> tipos = {
        {"DATOS_INVALIDOS", TipoError::DatosInvalidos},
        {"SIN_PERMISO", TipoError::SinPermiso},
        {"NO_ENCONTRADO", TipoError::NoEncontrado},
        {"CONFLICTO", TipoError::Conflicto},
        {"CUOTA_EXCEDIDA", TipoError::CuotaExcedida},
        {"ARCHIVO_DEMASIADO_GRANDE", TipoError::ArchivoDemasiadoGrande},
    };
    return tipos;
}

TipoError tipoPorEstado(int estado) {
    switch (estado) {
        case 400: return TipoError::DatosInvalidos;
        case 403: return TipoError::SinPermiso;
        case 404: return TipoError::NoEncontrado;
        case 409: return TipoError::Conflicto;
        case 413: return TipoError::CuotaExcedida;
        default:  return TipoError::ServicioNoDisponible;
    }
}

// La petición no salió de esta máquina: no se pudo abrir la conexión.
bool noSeConecto(httplib::Error error) {
    return error == httplib::Error::Connection || error == httplib::Error::ConnectionTimeout;
}

std::string recortar(const std::string& texto) {
    const auto inicio = texto.find_first_not_of(" \t");
    if (inicio == std::string::npos) return "";
    const auto fin = texto.find_last_not_of(" \t");
    return texto.substr(inicio, fin - inicio + 1);
}

// Clientes con keep-alive de este hilo (O2), por URL y timeout. Cada hilo tiene los suyos,
// así nunca se comparte un httplib::Client entre hilos.
std::unordered_map<std::string, std::unique_ptr<httplib::Client>>& clientesDelHilo() {
    thread_local std::unordered_map<std::string, std::unique_ptr<httplib::Client>> clientes;
    return clientes;
}

}  // namespace

struct ClienteHttpInterno::EstadoFailover {
    std::mutex mutex;
    size_t activa = 0;
    std::chrono::steady_clock::time_point desde{};

    Contador cambios{"cliente_http_failover_total", "Peticiones entre APIs repetidas con otra URL (SPEC 15.3)"};
    Histograma duracion{"cliente_http_duracion_ms", "Duración de las llamadas entre APIs vistas por el cliente", "ms"};
};

std::vector<std::string> ClienteHttpInterno::separarUrls(const std::string& lista) {
    std::vector<std::string> urls;
    size_t inicio = 0;
    while (inicio <= lista.size()) {
        const size_t coma = lista.find(',', inicio);
        const size_t fin = coma == std::string::npos ? lista.size() : coma;
        std::string url = recortar(lista.substr(inicio, fin - inicio));
        if (!url.empty()) urls.push_back(std::move(url));
        if (coma == std::string::npos) break;
        inicio = coma + 1;
    }
    return urls;
}

ClienteHttpInterno::ClienteHttpInterno(const std::string& urls, std::string tokenInterno, std::string nombreServicio,
                                       Opciones opciones)
    : urls_(separarUrls(urls)),
      tokenInterno_(std::move(tokenInterno)),
      nombreServicio_(std::move(nombreServicio)),
      opciones_(std::move(opciones)),
      estado_(std::make_shared<EstadoFailover>()) {
    if (urls_.empty()) throw ErrorConfiguracion("La lista de URL de " + nombreServicio_ + " está vacía");
    estado_->desde = ahora();
}

ClienteHttpInterno::ClienteHttpInterno(const std::string& urls, std::string tokenInterno, std::string nombreServicio,
                                       int timeoutSegundos)
    : ClienteHttpInterno(urls, std::move(tokenInterno), std::move(nombreServicio),
                         Opciones{timeoutSegundos, false, std::chrono::seconds(30), {}}) {}

std::chrono::steady_clock::time_point ClienteHttpInterno::ahora() const {
    return opciones_.reloj ? opciones_.reloj() : std::chrono::steady_clock::now();
}

size_t ClienteHttpInterno::indiceInicial() const {
    std::lock_guard<std::mutex> bloqueo(estado_->mutex);
    // Pasado el plazo, se vuelve a intentar con la primera (el HAProxy local), que
    // probablemente ya se recuperó. Si sigue caída, marcarActiva() reinicia el plazo.
    if (estado_->activa != 0 && ahora() - estado_->desde >= opciones_.volverALaPrimera) return 0;
    return estado_->activa;
}

void ClienteHttpInterno::marcarActiva(size_t indice, bool huboFailover) const {
    std::lock_guard<std::mutex> bloqueo(estado_->mutex);
    // Con failover el plazo de 30 s empieza de nuevo, aunque la URL activa no cambie
    // (pasa cuando se volvió a probar la primera y seguía caída).
    if (estado_->activa != indice || huboFailover) {
        estado_->activa = indice;
        estado_->desde = ahora();
    }
}

std::string ClienteHttpInterno::urlActiva() const { return urls_[indiceInicial()]; }

void ClienteHttpInterno::configurar(httplib::Client& cliente) const {
    cliente.set_connection_timeout(opciones_.timeoutSegundos, 0);
    cliente.set_read_timeout(opciones_.timeoutSegundos, 0);
    cliente.set_write_timeout(opciones_.timeoutSegundos, 0);
    cliente.set_keep_alive(opciones_.conexionesPersistentes);
}

httplib::Result ClienteHttpInterno::enviarA(const std::string& url, const httplib::Headers& encabezados,
                                            const Envio& enviar) const {
    if (!opciones_.conexionesPersistentes) {
        httplib::Client cliente(url);
        configurar(cliente);
        return enviar(cliente, encabezados);
    }
    auto& clientes = clientesDelHilo();
    const std::string clave = url + "|" + std::to_string(opciones_.timeoutSegundos);
    auto it = clientes.find(clave);
    if (it == clientes.end()) {
        auto cliente = std::make_unique<httplib::Client>(url);
        configurar(*cliente);
        it = clientes.emplace(clave, std::move(cliente)).first;
    }
    httplib::Result resultado = enviar(*it->second, encabezados);
    // Una conexión que falló no se reutiliza: la próxima llamada abre una nueva.
    if (!resultado) clientes.erase(it);
    return resultado;
}

httplib::Response ClienteHttpInterno::ejecutar(const std::string& metodo, const std::string& ruta,
                                               httplib::Headers extra, Reintento reintento,
                                               const Envio& enviar) const {
    const auto inicio = std::chrono::steady_clock::now();
    api_trace::StartSpanOptions opcionesSpan;
    opcionesSpan.kind = api_trace::SpanKind::kClient;
    auto span = Telemetria::tracer()->StartSpan(
        metodo + " " + nombreServicio_, {{"http.request.method", metodo.c_str()}, {"url.path", ruta.c_str()}},
        opcionesSpan);
    const api_trace::Scope alcance(span);

    // El traceparent se toma dentro del alcance del span de cliente: el otro API lo continúa.
    extra.emplace("X-Token-Interno", tokenInterno_);
    Telemetria::inyectarContexto(extra);

    const size_t total = urls_.size();
    const size_t primera = indiceInicial();
    httplib::Error ultimoError = httplib::Error::Unknown;
    std::string ultimaUrl;
    for (size_t intento = 0; intento < total; ++intento) {
        const size_t indice = (primera + intento) % total;
        ultimaUrl = urls_[indice];
        httplib::Result resultado = enviarA(ultimaUrl, extra, enviar);
        if (resultado) {
            marcarActiva(indice, intento > 0);
            const httplib::Response respuesta = resultado.value();
            span->SetAttribute("server.address", ultimaUrl);
            span->SetAttribute("http.response.status_code", respuesta.status);
            span->SetAttribute("tecflix.intentos", static_cast<int64_t>(intento + 1));
            span->End();
            estado_->duracion.registrar(
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - inicio).count(),
                {{"servicio", nombreServicio_},
                 {"metodo", metodo},
                 {"persistente", opciones_.conexionesPersistentes ? "si" : "no"}});
            return respuesta;
        }
        ultimoError = resultado.error();
        const bool sePuedeRepetir = reintento == Reintento::Siempre || noSeConecto(ultimoError);
        if (!sePuedeRepetir || intento + 1 == total) break;
        estado_->cambios.sumar(1, {{"servicio", nombreServicio_}, {"url_fallida", ultimaUrl}});
    }

    span->SetStatus(api_trace::StatusCode::kError);
    span->End();
    throw ErrorApi(TipoError::ServicioNoDisponible, nombreServicio_ + " no respondió (" + metodo + " " + ruta + " en " +
                                                        ultimaUrl + ": " + httplib::to_string(ultimoError) + ")");
}

httplib::Response ClienteHttpInterno::get(const std::string& ruta, httplib::Headers extra) const {
    return ejecutar("GET", ruta, std::move(extra), Reintento::Siempre,
                    [&ruta](httplib::Client& c, const httplib::Headers& h) { return c.Get(ruta, h); });
}

httplib::Response ClienteHttpInterno::post(const std::string& ruta, const nlohmann::json& cuerpo,
                                           httplib::Headers extra) const {
    // SPEC 17.6: con X-Id-Operacion el destino reconoce un reintento, así que se puede repetir.
    const Reintento reintento = extra.count("X-Id-Operacion") > 0 ? Reintento::Siempre : Reintento::SoloSiNoConecto;
    const std::string texto = cuerpo.dump();
    return ejecutar("POST", ruta, std::move(extra), reintento,
                    [&ruta, &texto](httplib::Client& c, const httplib::Headers& h) {
                        return c.Post(ruta, h, texto, "application/json");
                    });
}

httplib::Response ClienteHttpInterno::patch(const std::string& ruta, const nlohmann::json& cuerpo,
                                            httplib::Headers extra) const {
    const std::string texto = cuerpo.dump();
    return ejecutar("PATCH", ruta, std::move(extra), Reintento::SoloSiNoConecto,
                    [&ruta, &texto](httplib::Client& c, const httplib::Headers& h) {
                        return c.Patch(ruta, h, texto, "application/json");
                    });
}

httplib::Response ClienteHttpInterno::eliminar(const std::string& ruta, httplib::Headers extra) const {
    return ejecutar("DELETE", ruta, std::move(extra), Reintento::Siempre,
                    [&ruta](httplib::Client& c, const httplib::Headers& h) { return c.Delete(ruta, h); });
}

ErrorApi ClienteHttpInterno::errorDeRespuesta(const httplib::Response& respuesta, const std::string& operacion) const {
    if (respuesta.status == 401) {
        // Solo pasa si TOKEN_INTERNO no coincide entre los APIs: es un error de configuración.
        return ErrorApi(TipoError::ErrorInterno, nombreServicio_ + " rechazó el token interno (" + operacion + ")");
    }
    std::string mensaje = nombreServicio_ + " respondió " + std::to_string(respuesta.status) + " (" + operacion + ")";
    TipoError tipo = tipoPorEstado(respuesta.status);
    const nlohmann::json cuerpo = nlohmann::json::parse(respuesta.body, nullptr, false);
    if (respuesta.status < 500 && cuerpo.is_object() && cuerpo.contains("error") && cuerpo["error"].is_object()) {
        const auto& error = cuerpo["error"];
        if (error.contains("mensaje") && error["mensaje"].is_string()) mensaje = error["mensaje"].get<std::string>();
        if (error.contains("codigo") && error["codigo"].is_string()) {
            auto it = tiposPorCodigo().find(error["codigo"].get<std::string>());
            if (it != tiposPorCodigo().end()) tipo = it->second;
        }
    }
    return ErrorApi(tipo, mensaje);
}

}  // namespace tecflix

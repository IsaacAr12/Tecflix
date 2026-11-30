#ifndef TECFLIX_CLIENTE_HTTP_INTERNO_HPP
#define TECFLIX_CLIENTE_HTTP_INTERNO_HPP

#include <httplib.h>

#include <chrono>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "tecflix/errores.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix {

// Cliente para las llamadas entre APIs (SPEC 6.5, 9 y 15.3). En cada petición agrega:
//   - X-Token-Interno
//   - traceparent de un span de cliente, para que el trace siga en el otro API
//   - los encabezados extra que se pasen (por ejemplo X-Usuario-Id)
//
// V2.0 (SPEC 15.3): recibe una LISTA de URL separadas por comas (el HAProxy local primero
// y el del par después). Si una URL no responde, reintenta la misma petición con la
// siguiente, según el método:
//   - GET, DELETE y los POST con X-Id-Operacion: siempre (son idempotentes).
//   - POST sin X-Id-Operacion y PATCH: solo si la conexión ni siquiera se abrió (el
//     servidor no recibió nada, así que reintentar no puede duplicar la operación).
// Una respuesta HTTP, aunque sea un error, nunca provoca cambio de URL.
// Recuerda la última URL que funcionó y vuelve a probar la primera cada 30 s.
//
// Optimización O2 (SPEC 22): con conexionesPersistentes, cada hilo reutiliza un
// httplib::Client con keep-alive por URL, en lugar de abrir una conexión TCP por llamada.
// Es seguro entre hilos: los clientes son thread_local y el estado del failover usa un mutex.
class ClienteHttpInterno {
public:
    using Reloj = std::function<std::chrono::steady_clock::time_point()>;

    struct Opciones {
        int timeoutSegundos = 5;
        bool conexionesPersistentes = true;                 // CONEXIONES_PERSISTENTES (O2)
        std::chrono::seconds volverALaPrimera{30};          // SPEC 15.3
        Reloj reloj;                                        // vacío = steady_clock (las pruebas inyectan uno)
    };

    // urls: una URL o varias separadas por comas. Lanza ErrorConfiguracion si la lista está vacía.
    ClienteHttpInterno(const std::string& urls, std::string tokenInterno, std::string nombreServicio,
                       Opciones opciones);
    // Compatibilidad con la V1.0: sin conexiones persistentes.
    ClienteHttpInterno(const std::string& urls, std::string tokenInterno, std::string nombreServicio,
                       int timeoutSegundos = 5);

    // Lanzan ErrorApi(ServicioNoDisponible) si ninguna URL respondió.
    httplib::Response get(const std::string& ruta, httplib::Headers extra = {}) const;
    httplib::Response post(const std::string& ruta, const nlohmann::json& cuerpo, httplib::Headers extra = {}) const;
    httplib::Response patch(const std::string& ruta, const nlohmann::json& cuerpo, httplib::Headers extra = {}) const;
    httplib::Response eliminar(const std::string& ruta, httplib::Headers extra = {}) const;

    // Error equivalente a una respuesta no exitosa del otro API. Se conserva el codigo
    // del SPEC cuando viene en el cuerpo (por ejemplo DATOS_INVALIDOS o CUOTA_EXCEDIDA);
    // un 5xx se convierte en SERVICIO_NO_DISPONIBLE.
    ErrorApi errorDeRespuesta(const httplib::Response& respuesta, const std::string& operacion) const;

    const std::string& nombreServicio() const { return nombreServicio_; }
    const std::vector<std::string>& urls() const { return urls_; }
    // URL con la que empezará la próxima petición.
    std::string urlActiva() const;

    // "http://a:1, http://b:2" -> {"http://a:1", "http://b:2"}. Ignora espacios y elementos vacíos.
    static std::vector<std::string> separarUrls(const std::string& lista);

private:
    // Cuándo se puede repetir una petición con la siguiente URL.
    enum class Reintento { Siempre, SoloSiNoConecto };
    using Envio = std::function<httplib::Result(httplib::Client&, const httplib::Headers&)>;

    struct EstadoFailover;

    httplib::Response ejecutar(const std::string& metodo, const std::string& ruta, httplib::Headers extra,
                               Reintento reintento, const Envio& enviar) const;
    httplib::Result enviarA(const std::string& url, const httplib::Headers& encabezados, const Envio& enviar) const;
    void configurar(httplib::Client& cliente) const;
    size_t indiceInicial() const;
    void marcarActiva(size_t indice, bool huboFailover) const;
    std::chrono::steady_clock::time_point ahora() const;

    std::vector<std::string> urls_;
    std::string tokenInterno_;
    std::string nombreServicio_;
    Opciones opciones_;
    // Compartido entre copias del cliente (ClienteMetadataHttp, etc. lo guardan por valor).
    std::shared_ptr<EstadoFailover> estado_;
};

}  // namespace tecflix

#endif  // TECFLIX_CLIENTE_HTTP_INTERNO_HPP

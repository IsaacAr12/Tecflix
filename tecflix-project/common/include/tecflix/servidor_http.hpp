#ifndef TECFLIX_SERVIDOR_HTTP_HPP
#define TECFLIX_SERVIDOR_HTTP_HPP

#include <httplib.h>

#include <functional>
#include <nlohmann/json.hpp>
#include <utility>
#include <string>
#include <vector>

#include "tecflix/telemetria.hpp"

namespace tecflix {

// Servidor HTTP común de los APIs. Resuelve lo que el SPEC exige a todos:
//   - CORS con el origen de la aplicación web y respuesta 204 a OPTIONS (6.3)
//   - errores en formato {"error": {"codigo", "mensaje"}} (6.4)
//   - GET /salud con el estado de las dependencias (6.4 y 14.4)
//   - un span y las métricas http_* por cada petición (9)
//   - hilos configurables (O5) y compresión gzip de JSON grandes (O7), SPEC 22
// Los controladores registran sus rutas en rutas().
class ServidorHttp {
public:
    // Respuestas JSON desde este tamaño se comprimen si el cliente acepta gzip (O7).
    static constexpr size_t kMinimoComprimir = 1024;

    // nodo: NODO_ID ("A" o "B"); se publica en /salud. Vacío en la V1.0.
    ServidorHttp(std::string servicio, std::string version, std::string origenPermitido, std::string nodo = "");

    ServidorHttp(const ServidorHttp&) = delete;
    ServidorHttp& operator=(const ServidorHttp&) = delete;

    httplib::Server& rutas() { return servidor_; }

    // Agrega una dependencia a GET /salud (por ejemplo "mongodb"). SPEC 14.4: solo una
    // dependencia crítica caída (la que impide la función principal) responde 503, para
    // que HAProxy no saque de servicio una instancia que todavía puede atender.
    void agregarVerificacionSalud(std::string dependencia, std::function<bool()> verificacion, bool critica = true);

    // Agrega un campo a la respuesta de GET /salud (por ejemplo "rol" en Usuarios, SPEC 14.4).
    // La función se evalúa en cada consulta.
    void agregarDatoSalud(std::string campo, std::function<nlohmann::json()> valor);

    // O5: cantidad de hilos que atienden peticiones. 0 deja el valor por defecto de httplib.
    // Debe llamarse antes de escuchar().
    void configurarHilos(size_t hilos);

    // O7: activa o desactiva la compresión gzip de respuestas JSON (COMPRIMIR_RESPUESTAS).
    void configurarCompresion(bool activa) { comprimir_ = activa; }

    // Lee HILOS_HTTP (0 = valor por defecto de httplib) y COMPRIMIR_RESPUESTAS (1 por
    // defecto; 0 la apaga). Lanza ErrorConfiguracion si HILOS_HTTP es negativo.
    void aplicarOpcionesDelEntorno();

    bool escuchar(const std::string& host, int puerto);
    // Para pruebas: toma un puerto libre y luego se llama escucharEnPuertoTomado() en otro hilo.
    int tomarPuertoLibre(const std::string& host);
    bool escucharEnPuertoTomado();
    void detener();
    void esperarListo() const;

private:
    void configurar();
    void iniciarPeticion(const httplib::Request& req);
    void terminarPeticion(const httplib::Request& req, const httplib::Response& res);
    void responderSalud(httplib::Response& res) const;
    void comprimirSiConviene(const httplib::Request& req, httplib::Response& res) const;

    struct Verificacion {
        std::string dependencia;
        std::function<bool()> funcion;
        bool critica;
    };

    std::string servicio_;
    std::string version_;
    std::string origenPermitido_;
    std::string nodo_;
    httplib::Server servidor_;
    std::vector<Verificacion> verificaciones_;
    std::vector<std::pair<std::string, std::function<nlohmann::json()>>> datosSalud_;
    bool comprimir_ = false;

    Contador peticiones_;
    Contador errores_;
    Histograma duracion_;
};

}  // namespace tecflix

#endif  // TECFLIX_SERVIDOR_HTTP_HPP

// API de Usuarios de Tecflix (SPEC 11).
// Variables de entorno (SPEC 6.2):
//   PUERTO                       8081 por defecto
//   TOKEN_INTERNO                obligatoria
//   ORIGEN_APP_WEB               http://localhost:5173 por defecto
//   DIR_DATOS_USUARIOS           carpeta de usuarios.dat e indice.idx (datos por defecto)
//   CUOTA_POR_DEFECTO_BYTES      1073741824 (1 GB) por defecto
//   OTEL_EXPORTER_OTLP_ENDPOINT  p. ej. http://otel-collector:4318 (sin ella no se exporta telemetría)
#include <csignal>
#include <iostream>

#include "controlador_usuarios.hpp"
#include "hasher_clave.hpp"
#include "repositorio_archivo.hpp"
#include "servicio_usuarios.hpp"
#include "tecflix/configuracion.hpp"
#include "tecflix/servidor_http.hpp"
#include "tecflix/telemetria.hpp"

namespace {

constexpr const char* kServicio = "user-api";
constexpr const char* kVersion = "1.0";
constexpr int64_t kCuotaPorDefecto = 1073741824;  // 1 GB
tecflix::ServidorHttp* servidorActivo = nullptr;

void alRecibirSenal(int) {
    if (servidorActivo != nullptr) servidorActivo->detener();
}

}  // namespace

int main() {
    using namespace tecflix;
    using namespace tecflix::usuarios;
    try {
        const int puerto = static_cast<int>(leerEntornoEntero("PUERTO", 8081));
        const std::string tokenInterno = leerEntornoObligatorio("TOKEN_INTERNO");
        const std::string origenWeb = leerEntorno("ORIGEN_APP_WEB", "http://localhost:5173");
        const std::string directorioDatos = leerEntorno("DIR_DATOS_USUARIOS", "datos");
        const int64_t cuota = leerEntornoEntero("CUOTA_POR_DEFECTO_BYTES", kCuotaPorDefecto);
        const std::string collector = leerEntorno("OTEL_EXPORTER_OTLP_ENDPOINT", "");
        if (cuota <= 0) throw ErrorConfiguracion("CUOTA_POR_DEFECTO_BYTES debe ser mayor que 0");

        // La telemetría se inicializa antes de crear los objetos que registran métricas
        // (BTreeIndex crea las suyas en el constructor).
        if (collector.empty()) {
            std::cerr << "Aviso: OTEL_EXPORTER_OTLP_ENDPOINT no está definida; no se exportará telemetría\n";
        } else {
            Telemetria::inicializar(kServicio, kVersion, collector);
        }

        RepositorioArchivo repositorio(directorioDatos);
        HasherPbkdf2 hasher;
        ServicioUsuarios servicio(repositorio, hasher, static_cast<uint64_t>(cuota));
        ServidorHttp servidor(kServicio, kVersion, origenWeb);
        servidor.agregarVerificacionSalud("almacenamiento", [&servicio] { return servicio.almacenamientoDisponible(); });
        ControladorUsuarios controlador(servicio, tokenInterno);
        controlador.registrarRutas(servidor.rutas());

        servidorActivo = &servidor;
        std::signal(SIGINT, alRecibirSenal);
        std::signal(SIGTERM, alRecibirSenal);

        std::cout << kServicio << " escuchando en el puerto " << puerto << " (datos en " << directorioDatos
                  << ", próximo id " << repositorio.siguienteId() << ")" << std::endl;
        const bool ok = servidor.escuchar("0.0.0.0", puerto);
        Telemetria::finalizar();
        if (!ok) {
            std::cerr << "No se pudo abrir el puerto " << puerto << "\n";
            return 1;
        }
    } catch (const ErrorConfiguracion& e) {
        std::cerr << "Error de configuración: " << e.what() << "\n";
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Error fatal: " << e.what() << "\n";
        return 1;
    }
    return 0;
}

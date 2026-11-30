// API de Usuarios de Tecflix (SPEC 11).
// Variables de entorno (SPEC 6.2):
//   PUERTO                       8081 por defecto
//   TOKEN_INTERNO                obligatoria
//   ORIGEN_APP_WEB               http://localhost:5173 por defecto
//   DIR_DATOS_USUARIOS           carpeta de usuarios.dat e indice.idx (datos por defecto)
//   CUOTA_POR_DEFECTO_BYTES      1073741824 (1 GB) por defecto
//   OTEL_EXPORTER_OTLP_ENDPOINT  p. ej. http://otel-collector:4318 (sin ella no se exporta telemetría)
//   CACHE_BTREE_NODOS            256 por defecto; 0 apaga la caché de nodos del árbol B (O3)
//   NODO_ID                      A o B (SPEC 14.4); se publica en /salud
//   HILOS_HTTP                   hilos del servidor HTTP (O5); 0 = valor por defecto de httplib
//   COMPRIMIR_RESPUESTAS         1 por defecto; 0 apaga la compresión gzip de JSON (O7)
// Replicación primario/réplica (SPEC 17). Se activa si URL_PAR_USUARIOS está definida:
//   URL_PAR_USUARIOS             URL directa de la otra instancia (http://<ip-par>:9081)
//   URI_MONGO                    replica set donde vive el documento de liderazgo
//   NODO_ID                      A o B (obligatoria con replicación)
//   NODO_PAR                     el otro nodo (por defecto, B si NODO_ID es A y viceversa)
//   LIDERAZGO_LEASE_SEG          10 por defecto
//   LIDERAZGO_RENOVAR_SEG        2 por defecto
#include <csignal>
#include <iostream>
#include <memory>
#include <mongocxx/instance.hpp>

#include "almacen_liderazgo_mongo.hpp"
#include "cliente_par.hpp"
#include "controlador_usuarios.hpp"
#include "gestor_liderazgo.hpp"
#include "hasher_clave.hpp"
#include "replicador.hpp"
#include "repositorio_archivo.hpp"
#include "servicio_usuarios.hpp"
#include "tecflix/configuracion.hpp"
#include "tecflix/servidor_http.hpp"
#include "tecflix/telemetria.hpp"

namespace {

constexpr const char* kServicio = "user-api";
constexpr const char* kVersion = "2.0";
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

        const int64_t nodosEnCache = leerEntornoEntero("CACHE_BTREE_NODOS", 256);
        if (nodosEnCache < 0) throw ErrorConfiguracion("CACHE_BTREE_NODOS no puede ser negativo");
        RepositorioArchivo repositorio(directorioDatos, static_cast<size_t>(nodosEnCache));
        HasherPbkdf2 hasher;
        ServicioUsuarios servicio(repositorio, hasher, static_cast<uint64_t>(cuota));
        const std::string nodo = leerEntorno("NODO_ID", "");
        ServidorHttp servidor(kServicio, kVersion, origenWeb, nodo);
        servidor.aplicarOpcionesDelEntorno();
        servidor.agregarVerificacionSalud("almacenamiento", [&servicio] { return servicio.almacenamientoDisponible(); });

        // V2.0: primario y réplica (SPEC 17). Sin URL_PAR_USUARIOS, una sola instancia como en la V1.0.
        const std::string urlPar = leerEntorno("URL_PAR_USUARIOS", "");
        std::unique_ptr<mongocxx::instance> instanciaMongo;
        std::unique_ptr<AlmacenLiderazgoMongo> almacenLiderazgo;
        std::unique_ptr<GestorLiderazgo> gestor;
        std::unique_ptr<ClienteParHttp> clientePar;
        std::unique_ptr<Replicador> replicador;
        if (!urlPar.empty()) {
            if (nodo.empty()) throw ErrorConfiguracion("NODO_ID es obligatoria cuando URL_PAR_USUARIOS está definida");
            const std::string par = leerEntorno("NODO_PAR", nodo == "A" ? "B" : "A");
            GestorLiderazgo::Opciones opciones;
            opciones.lease = std::chrono::seconds(leerEntornoEntero("LIDERAZGO_LEASE_SEG", 10));
            opciones.renovar = std::chrono::seconds(leerEntornoEntero("LIDERAZGO_RENOVAR_SEG", 2));

            instanciaMongo = std::make_unique<mongocxx::instance>();
            almacenLiderazgo = std::make_unique<AlmacenLiderazgoMongo>(leerEntornoObligatorio("URI_MONGO"));
            gestor = std::make_unique<GestorLiderazgo>(*almacenLiderazgo, nodo, par, opciones);
            clientePar = std::make_unique<ClienteParHttp>(urlPar, tokenInterno);
            replicador = std::make_unique<Replicador>(*gestor, *clientePar, servicio, repositorio, directorioDatos);
            gestor->arrancar();
            gestor->iniciar();
            replicador->iniciar();
            std::cout << kServicio << ": replicación activa con " << par << " (" << urlPar << "), rol inicial "
                      << gestor->rol() << std::endl;
        }
        servidor.agregarDatoSalud("rol", [&gestor] { return gestor ? gestor->rol() : std::string("primario"); });
        ControladorUsuarios controlador(servicio, tokenInterno, replicador.get());
        controlador.registrarRutas(servidor.rutas());

        servidorActivo = &servidor;
        std::signal(SIGINT, alRecibirSenal);
        std::signal(SIGTERM, alRecibirSenal);

        std::cout << kServicio << " escuchando en el puerto " << puerto << " (datos en " << directorioDatos
                  << ", próximo id " << repositorio.siguienteId() << ")" << std::endl;
        const bool ok = servidor.escuchar("0.0.0.0", puerto);
        if (replicador) replicador->detener();
        if (gestor) gestor->detener();  // si era primario, libera el lease para que el par lo tome ya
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

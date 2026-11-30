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
// V2.0, primario y réplica (SPEC 17). Si URI_MONGO no está definida, la instancia funciona sola,
// como en la V1.0 (docker-compose.yml de desarrollo):
//   URI_MONGO                    replica set donde se guarda el liderazgo
//   BD_MONGO                     tecflix por defecto
//   URL_PAR_USUARIOS             la otra instancia del API (directo, sin HAProxy)
//   NODO_PAR_ID                  NODO_ID del par; por defecto B si NODO_ID es A, y A si no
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

        // --- V2.0: liderazgo y replicación (SPEC 17) ---
        const std::string uriMongo = leerEntorno("URI_MONGO", "");
        std::unique_ptr<mongocxx::instance> instanciaMongo;
        std::unique_ptr<AlmacenLiderazgoMongo> almacen;
        std::unique_ptr<GestorLiderazgo> gestor;
        std::unique_ptr<ClienteParHttp> clientePar;
        std::unique_ptr<Replicador> replicador;
        if (!uriMongo.empty()) {
            if (nodo.empty()) throw ErrorConfiguracion("NODO_ID es obligatoria cuando URI_MONGO está definida");
            const std::string par = leerEntorno("NODO_PAR_ID", nodo == "A" ? "B" : "A");
            const int64_t lease = leerEntornoEntero("LIDERAZGO_LEASE_SEG", 10);
            const int64_t renovar = leerEntornoEntero("LIDERAZGO_RENOVAR_SEG", 2);
            if (renovar <= 0 || lease <= 2 * renovar) {
                throw ErrorConfiguracion("LIDERAZGO_LEASE_SEG debe ser mayor que 2 × LIDERAZGO_RENOVAR_SEG");
            }
            instanciaMongo = std::make_unique<mongocxx::instance>();
            almacen = std::make_unique<AlmacenLiderazgoMongo>(uriMongo, leerEntorno("BD_MONGO", "tecflix"));
            GestorLiderazgo::Opciones opciones;
            opciones.nodo = nodo;
            opciones.par = par;
            opciones.lease = std::chrono::seconds(lease);
            opciones.renovar = std::chrono::seconds(renovar);
            gestor = std::make_unique<GestorLiderazgo>(*almacen, opciones);
            clientePar = std::make_unique<ClienteParHttp>(leerEntornoObligatorio("URL_PAR_USUARIOS"), tokenInterno);
            replicador = std::make_unique<Replicador>(repositorio, *gestor, *clientePar, servicio.operaciones(),
                                                      directorioDatos);
            servicio.configurarReplicacion(replicador.get());
            gestor->alCambiarRol([&replicador](bool primario, uint64_t epoca) { replicador->alCambiarRol(primario, epoca); });
            // 17.4: al arrancar, al dejar de ser primario o ante un salto de secuencia, la réplica
            // pide una instantánea al primario antes de seguir. Mientras tanto no toma el liderazgo.
            gestor->antesDeRenovar([&gestor, &replicador] {
                if (gestor->esPrimario() || !replicador->necesitaInstantanea()) return;
                gestor->pausarToma(true);
                replicador->sincronizar();
                gestor->pausarToma(false);
            });
            gestor->iniciar();
            std::cout << kServicio << ": liderazgo en MongoDB activo (nodo " << nodo << ", par " << par << ")" << std::endl;
        }
        ControladorUsuarios controlador(
            servicio, tokenInterno, [&gestor] { return !gestor || gestor->puedeEscribir(); },
            [&replicador](bool exito) {
                if (replicador) replicador->terminarEnvioInstantanea(exito);
            });
        controlador.registrarRutas(servidor.rutas());

        servidorActivo = &servidor;
        std::signal(SIGINT, alRecibirSenal);
        std::signal(SIGTERM, alRecibirSenal);

        std::cout << kServicio << " escuchando en el puerto " << puerto << " (datos en " << directorioDatos
                  << ", próximo id " << repositorio.siguienteId() << ")" << std::endl;
        const bool ok = servidor.escuchar("0.0.0.0", puerto);
        if (gestor) gestor->detener();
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

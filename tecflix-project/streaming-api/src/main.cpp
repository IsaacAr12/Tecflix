// API de Streaming de Tecflix (SPEC 8).
// Variables de entorno (SPEC 6.2):
//   PUERTO                       8083 por defecto
//   URL_API_USUARIOS             obligatoria, p. ej. http://localhost:8081
//   URL_API_METADATA             obligatoria, p. ej. http://localhost:8082
//   TOKEN_INTERNO                obligatoria
//   ORIGEN_APP_WEB               http://localhost:5173 por defecto
//   DIR_VIDEOS                   ./datos/videos por defecto
//   HILOS_TRANSCODIFICACION      1 por defecto
//   MAX_BYTES_SUBIDA             4294967296 (4 GiB) por defecto
//   FFMPEG, FFPROBE              ffmpeg y ffprobe por defecto
//   OTEL_EXPORTER_OTLP_ENDPOINT  p. ej. http://otel-collector:4318 (sin ella no se exporta telemetría)
//   CONEXIONES_PERSISTENTES      1 por defecto; 0 abre una conexión por llamada (O2)
//   CACHE_AUTORIZACION_SEG       5 por defecto; 0 apaga la caché de autorización (O1)
//   URL_API_USUARIOS y URL_API_METADATA aceptan una lista separada por comas (SPEC 15.3)
//   NODO_ID                      A o B (SPEC 14.4); se publica en /salud
//   HILOS_HTTP                   hilos del servidor HTTP (O5); 0 = valor por defecto de httplib
//   COMPRIMIR_RESPUESTAS         1 por defecto; 0 apaga la compresión gzip de JSON (O7)
// Copia de paquetes entre nodos y reconciliación (SPEC 19). Se activan si URL_PAR_STREAMING está definida:
//   URL_PAR_STREAMING            URL directa de la otra instancia (http://<ip-par>:9083)
//   NODO_ID                      A o B (obligatoria con replicación)
#include <chrono>
#include <memory>
#include <csignal>
#include <iostream>

#include "cache_autorizacion.hpp"
#include "cliente_metadata.hpp"
#include "cliente_usuarios.hpp"
#include "controlador_streaming.hpp"
#include "gestor_almacenamiento.hpp"
#include "cliente_par_streaming.hpp"
#include "pool_transcodificacion.hpp"
#include "reconciliador.hpp"
#include "replicador_paquetes.hpp"
#include "servicio_streaming.hpp"
#include "tecflix/configuracion.hpp"
#include "tecflix/servidor_http.hpp"
#include "tecflix/telemetria.hpp"
#include "transcodificador.hpp"

namespace {

constexpr const char* kServicio = "streaming-api";
constexpr const char* kVersion = "2.0";
tecflix::ServidorHttp* servidorActivo = nullptr;

void alRecibirSenal(int) {
    if (servidorActivo != nullptr) servidorActivo->detener();
}

}  // namespace

int main() {
    using namespace tecflix;
    using namespace tecflix::streaming;
    try {
        const int puerto = static_cast<int>(leerEntornoEntero("PUERTO", 8083));
        const std::string urlUsuarios = leerEntornoObligatorio("URL_API_USUARIOS");
        const std::string urlMetadata = leerEntornoObligatorio("URL_API_METADATA");
        const std::string tokenInterno = leerEntornoObligatorio("TOKEN_INTERNO");
        const std::string origenWeb = leerEntorno("ORIGEN_APP_WEB", "http://localhost:5173");
        const std::string carpetaVideos = leerEntorno("DIR_VIDEOS", "./datos/videos");
        const int64_t hilos = leerEntornoEntero("HILOS_TRANSCODIFICACION", 1);
        const int64_t maximoSubida = leerEntornoEntero("MAX_BYTES_SUBIDA", 4LL * 1024 * 1024 * 1024);
        const std::string collector = leerEntorno("OTEL_EXPORTER_OTLP_ENDPOINT", "");
        if (hilos < 1) throw ErrorConfiguracion("HILOS_TRANSCODIFICACION debe ser al menos 1");
        if (maximoSubida < 1) throw ErrorConfiguracion("MAX_BYTES_SUBIDA debe ser mayor que cero");

        // La telemetría se inicializa antes de crear los objetos que registran métricas.
        if (collector.empty()) {
            std::cerr << "Aviso: OTEL_EXPORTER_OTLP_ENDPOINT no está definida; no se exportará telemetría\n";
        } else {
            Telemetria::inicializar(kServicio, kVersion, collector);
        }

        GestorAlmacenamiento almacenamiento(carpetaVideos);
        ClienteHttpInterno::Opciones opcionesClientes;
        opcionesClientes.conexionesPersistentes = leerEntornoEntero("CONEXIONES_PERSISTENTES", 1) != 0;
        ClienteUsuariosHttp usuarios(urlUsuarios, tokenInterno, opcionesClientes);
        ClienteMetadataHttp metadataHttp(urlMetadata, tokenInterno, opcionesClientes);
        const int64_t vigenciaCache = leerEntornoEntero("CACHE_AUTORIZACION_SEG", 5);
        if (vigenciaCache < 0) throw ErrorConfiguracion("CACHE_AUTORIZACION_SEG no puede ser negativo");
        CacheAutorizacion cache{std::chrono::seconds(vigenciaCache)};
        ClienteMetadataConCache metadata(metadataHttp, cache);
        TranscodificadorFfmpeg transcodificador(leerEntorno("FFMPEG", "ffmpeg"), leerEntorno("FFPROBE", "ffprobe"));
        const bool ffmpegDisponible = transcodificador.disponible();  // se revisa una vez al arrancar
        if (!ffmpegDisponible) std::cerr << "Aviso: no se encontró FFMPEG; las subidas terminarán en error\n";

        PoolTranscodificacion pool(static_cast<size_t>(hilos));
        ServicioStreaming servicio(almacenamiento, usuarios, metadata, transcodificador, pool,
                                   static_cast<uint64_t>(maximoSubida));
        const std::string nodo = leerEntorno("NODO_ID", "");
        const std::string urlPar = leerEntorno("URL_PAR_STREAMING", "");
        std::unique_ptr<ClienteParStreamingHttp> clientePar;
        std::unique_ptr<ReplicadorPaquetes> replicador;
        std::unique_ptr<Reconciliador> reconciliador;
        if (!urlPar.empty()) {
            if (nodo.empty()) throw ErrorConfiguracion("NODO_ID es obligatoria cuando URL_PAR_STREAMING está definida");
            clientePar = std::make_unique<ClienteParStreamingHttp>(urlPar, tokenInterno);
            // La copia y la reconciliación usan Metadata sin caché: necesitan el dato actual.
            replicador = std::make_unique<ReplicadorPaquetes>(almacenamiento, *clientePar, metadataHttp, nodo);
            servicio.configurarRedundancia(nodo, clientePar.get());
            reconciliador = std::make_unique<Reconciliador>(almacenamiento, metadataHttp, usuarios, *replicador, servicio, nodo);
        }
        ServidorHttp servidor(kServicio, kVersion, origenWeb, nodo);
        servidor.aplicarOpcionesDelEntorno();
        servidor.agregarVerificacionSalud("almacenamiento", [&almacenamiento] { return almacenamiento.disponible(); });
        // SPEC 14.4: sin FFMPEG la instancia todavía reproduce videos, así que no es crítica.
        servidor.agregarVerificacionSalud("ffmpeg", [ffmpegDisponible] { return ffmpegDisponible; }, false);
        ControladorStreaming controlador(servicio, static_cast<uint64_t>(maximoSubida));
        if (replicador) controlador.configurarInternos(tokenInterno, replicador.get());
        controlador.registrarRutas(servidor.rutas());
        if (replicador) {
            replicador->iniciar();
            reconciliador->iniciar();
            std::cout << kServicio << ": copia de paquetes activa con " << urlPar << std::endl;
        }

        servidorActivo = &servidor;
        std::signal(SIGINT, alRecibirSenal);
        std::signal(SIGTERM, alRecibirSenal);

        std::cout << kServicio << " escuchando en el puerto " << puerto << std::endl;
        const bool ok = servidor.escuchar("0.0.0.0", puerto);
        if (reconciliador) reconciliador->detener();
        if (replicador) replicador->detener();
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

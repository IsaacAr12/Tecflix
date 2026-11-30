#ifndef STREAMING_RECONCILIADOR_HPP
#define STREAMING_RECONCILIADOR_HPP

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#include "cliente_metadata.hpp"
#include "cliente_usuarios.hpp"
#include "gestor_almacenamiento.hpp"
#include "replicador_paquetes.hpp"
#include "servicio_streaming.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix::streaming {

// Reconciliación entre lo que dice Metadata y lo que hay en el disco de este nodo (SPEC 19.4).
// Todas sus acciones son idempotentes, así que corre en los dos nodos a la vez sin coordinarse:
//   1. copia: videos "listo" cuyo `nodos` no incluye este nodo -> se copian del par;
//   2. huerfano: carpetas de más de 10 min cuyo video ya no existe en Metadata -> se borran;
//   3. interrumpido: videos "procesando" sin latido hace más de 5 min (su nodo murió a la mitad)
//      -> PATCH condicional a "error" y, solo si ese PATCH tuvo éxito, se libera la cuota con un
//      X-Id-Operacion derivado del id del video (aunque se repita, se libera una sola vez);
//   4. temporal: .subidas/*.part y .replicando/* de más de 1 hora -> se borran.
// Además envía cada 30 s el latido de las transcodificaciones de este nodo.
class Reconciliador {
public:
    struct Opciones {
        std::chrono::milliseconds periodo{60000};
        std::chrono::milliseconds periodoLatido{30000};
        std::chrono::seconds interrumpidoTras{300};
        std::chrono::seconds huerfanoTras{600};
        std::chrono::seconds temporalTras{3600};
    };

    static constexpr const char* kMensajeInterrumpido =
        "El servidor que procesaba el video se detuvo; vuelva a subirlo";

    Reconciliador(GestorAlmacenamiento& almacenamiento, IClienteMetadata& metadata, IClienteUsuarios& usuarios,
                  ReplicadorPaquetes& replicador, ServicioStreaming& servicio, std::string nodo, Opciones opciones);
    Reconciliador(GestorAlmacenamiento& almacenamiento, IClienteMetadata& metadata, IClienteUsuarios& usuarios,
                  ReplicadorPaquetes& replicador, ServicioStreaming& servicio, std::string nodo)
        : Reconciliador(almacenamiento, metadata, usuarios, replicador, servicio, std::move(nodo), Opciones{}) {}
    ~Reconciliador();

    Reconciliador(const Reconciliador&) = delete;
    Reconciliador& operator=(const Reconciliador&) = delete;

    // Cada paso por separado (cada uno atrapa sus propios errores). Devuelven cuántas acciones hizo.
    size_t enviarLatidos();
    size_t copiarFaltantes();
    size_t borrarHuerfanos();
    size_t cerrarInterrumpidos();
    size_t limpiarTemporales();
    // Los cuatro pasos de 19.4.
    void reconciliar();

    // Hilo: reconcilia al arrancar y cada `periodo`; envía latidos cada `periodoLatido`.
    void iniciar();
    void detener();

private:
    void bucle();

    GestorAlmacenamiento& almacenamiento_;
    IClienteMetadata& metadata_;
    IClienteUsuarios& usuarios_;
    ReplicadorPaquetes& replicador_;
    ServicioStreaming& servicio_;
    std::string nodo_;
    Opciones opciones_;

    std::mutex mutex_;
    std::condition_variable despertar_;
    bool detenido_ = false;
    std::thread hilo_;

    Contador acciones_{"reconciliacion_acciones_total", "Acciones de la reconciliación de Streaming (19.4)"};
};

}  // namespace tecflix::streaming

#endif  // STREAMING_RECONCILIADOR_HPP

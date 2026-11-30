#ifndef STREAMING_REPLICADOR_PAQUETES_HPP
#define STREAMING_REPLICADOR_PAQUETES_HPP

#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <thread>

#include "cliente_metadata.hpp"
#include "cliente_par_streaming.hpp"
#include "gestor_almacenamiento.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix::streaming {

// Copia de paquetes DASH desde el par (SPEC 19.1, replicación por pull). Tiene su propia cola y
// su propio hilo, distintos del PoolTranscodificacion, para que copiar no espere detrás de una
// transcodificación. Descarga en <DIR_VIDEOS>/.replicando/{id}/, verifica que estén todos los
// archivos con su tamaño y solo entonces renombra la carpeta a <DIR_VIDEOS>/{id}/: nunca se sirve
// un paquete a medias. Al terminar avisa a Metadata (agregar_nodo).
class ReplicadorPaquetes {
public:
    ReplicadorPaquetes(GestorAlmacenamiento& almacenamiento, IClientePar& par, IClienteMetadata& metadata,
                       std::string nodo);
    ~ReplicadorPaquetes();

    ReplicadorPaquetes(const ReplicadorPaquetes&) = delete;
    ReplicadorPaquetes& operator=(const ReplicadorPaquetes&) = delete;

    void iniciar();
    void detener();

    // Encola la copia (si ya estaba en la cola, no la repite).
    void encolar(const std::string& id);
    // Copia ahora, en este hilo. true si el paquete quedó completo en este nodo.
    bool copiar(const std::string& id);

    size_t pendientes() const;

private:
    void ciclo();

    GestorAlmacenamiento& almacenamiento_;
    IClientePar& par_;
    IClienteMetadata& metadata_;
    std::string nodo_;

    mutable std::mutex mutex_;
    std::condition_variable hayTrabajo_;
    std::deque<std::string> cola_;
    std::set<std::string> enCola_;
    bool detenido_ = false;
    std::thread hilo_;

    Contador replicados_;
    Histograma duracion_;
    ContadorBidireccional pendientesMetrica_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_REPLICADOR_PAQUETES_HPP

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

// Copia de paquetes DASH desde la otra máquina (SPEC 19.1, replicación por pull). Tiene su
// propia cola y su propio hilo, distintos del PoolTranscodificacion, para que copiar un video
// no espere detrás de una transcodificación.
//
// Copiar: pide la lista de archivos al par, los descarga en .replicando/{id}/, verifica que
// estén todos con su tamaño, renombra la carpeta a {id}/ y avisa a Metadata (agregar_nodo).
// Si algo falla no queda nada a medias; la reconciliación lo vuelve a intentar.
class ReplicadorPaquetes {
public:
    ReplicadorPaquetes(GestorAlmacenamiento& almacenamiento, IClienteParStreaming& par, IClienteMetadata& metadata,
                       std::string nodo);
    ~ReplicadorPaquetes();

    ReplicadorPaquetes(const ReplicadorPaquetes&) = delete;
    ReplicadorPaquetes& operator=(const ReplicadorPaquetes&) = delete;

    // Agrega el video a la cola (si ya estaba, no lo repite). Lo atiende el hilo de iniciar().
    void encolar(const std::string& id);
    // Copia síncrona. true si el paquete quedó completo en este nodo.
    bool copiar(const std::string& id);

    void iniciar();
    void detener();
    size_t pendientes() const;

private:
    void bucle();

    GestorAlmacenamiento& almacenamiento_;
    IClienteParStreaming& par_;
    IClienteMetadata& metadata_;
    std::string nodo_;

    mutable std::mutex mutex_;
    std::condition_variable hayTrabajo_;
    std::deque<std::string> cola_;
    std::set<std::string> encolados_;
    bool detenido_ = false;
    std::thread hilo_;

    Contador replicados_{"paquetes_replicados_total", "Paquetes DASH copiados desde el otro nodo"};
    Histograma duracion_{"replicacion_paquetes_duracion_seg", "Duración de la copia de un paquete DASH", "s"};
    ContadorBidireccional enCola_{"replicaciones_paquetes_pendientes", "Copias de paquetes en espera"};
};

}  // namespace tecflix::streaming

#endif  // STREAMING_REPLICADOR_PAQUETES_HPP

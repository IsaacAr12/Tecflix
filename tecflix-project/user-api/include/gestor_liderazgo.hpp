#ifndef USUARIOS_GESTOR_LIDERAZGO_HPP
#define USUARIOS_GESTOR_LIDERAZGO_HPP

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "almacen_liderazgo.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix::usuarios {

// Decide si esta instancia de Usuarios es el primario (SPEC 17.2). Un hilo propio renueva el
// lease cada `renovar`; si la renovación devuelve este nodo como líder, es primario con esa
// época, y si no, es réplica.
//
// Auto-fencing: antes de cada escritura, puedeEscribir() comprueba que la última renovación
// exitosa EMPEZÓ hace menos de lease - 2 x renovar (10 - 4 = 6 s), medido con un reloj
// monotónico. MongoDB cuenta el lease desde que RECIBE la renovación, así que el primario
// siempre cree que su lease vence antes de lo que vence de verdad: nunca hay dos primarios con
// lease válido a la vez.
//
// El reloj se inyecta, para probar los tiempos sin esperar. Seguro entre hilos.
class GestorLiderazgo {
public:
    using RelojMonotonico = std::function<std::chrono::steady_clock::time_point()>;
    // Se llama al cambiar de rol (true = pasó a primario). Puede llamarse desde el hilo de
    // renovación o desde una petición; no debe bloquear.
    using AvisoCambioRol = std::function<void(bool primario)>;

    struct Opciones {
        std::chrono::milliseconds lease{10000};    // LIDERAZGO_LEASE_SEG
        std::chrono::milliseconds renovar{2000};   // LIDERAZGO_RENOVAR_SEG
        RelojMonotonico reloj;                     // vacío = steady_clock
    };

    // nodo: este nodo ("A"); par: el otro ("B"). Lanza ErrorConfiguracion si lease <= 2 x renovar.
    GestorLiderazgo(IAlmacenLiderazgo& almacen, std::string nodo, std::string par, Opciones opciones);
    ~GestorLiderazgo();

    GestorLiderazgo(const GestorLiderazgo&) = delete;
    GestorLiderazgo& operator=(const GestorLiderazgo&) = delete;

    // Un ciclo de renovación (lo que hace el hilo cada `renovar`). Nunca lanza.
    void renovar();
    // Crea el documento si falta (17.2, paso 5) y hace la primera renovación. Nunca lanza.
    void arrancar();

    // Hilo de renovación. detener() lo espera y, si era primario, libera el lease para que el
    // par lo tome sin esperar a que venza.
    void iniciar();
    void detener();

    bool esPrimario() const { return primario_.load(); }
    // Auto-fencing (17.2, paso 3). Si el lease ya no es seguro, pasa a réplica y devuelve false.
    bool puedeEscribir();
    int64_t epoca() const { return epoca_.load(); }
    std::string rol() const { return esPrimario() ? "primario" : "replica"; }
    const std::string& nodo() const { return nodo_; }
    const std::string& par() const { return par_; }

    // Según el último estado leído del almacén.
    bool estaAlDia(const std::string& nodo) const;

    // Cambian al_dia en el almacén, solo si sigue siendo primario con su época (17.3, paso 6).
    // Devuelven false si no pudieron (almacén inalcanzable o ya no es el líder).
    bool quitarDeAlDia(const std::string& nodo);
    bool agregarAAlDia(const std::string& nodo);

    // Se declara réplica de inmediato (por ejemplo, al recibir EPOCA_OBSOLETA).
    void renunciar();
    // Vuelve a leer el documento (después de una resincronización). Nunca lanza.
    void refrescar();

    void alCambiarRol(AvisoCambioRol aviso);

private:
    std::chrono::steady_clock::time_point ahora() const;
    void aplicarEstado(const EstadoLiderazgo& estado, std::chrono::steady_clock::time_point inicio);
    void cambiarRol(bool primario);
    void bucle();

    IAlmacenLiderazgo& almacen_;
    std::string nodo_;
    std::string par_;
    Opciones opciones_;

    mutable std::mutex mutex_;
    EstadoLiderazgo ultimoEstado_;
    std::chrono::steady_clock::time_point ultimaRenovacion_{};
    AvisoCambioRol aviso_;

    std::atomic<bool> primario_{false};
    std::atomic<int64_t> epoca_{0};

    std::mutex mutexHilo_;
    std::condition_variable despertar_;
    bool detenido_ = false;
    std::thread hilo_;

    ContadorBidireccional metricaPrimario_;
    Contador metricaCambios_;
    ContadorBidireccional metricaEpoca_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_GESTOR_LIDERAZGO_HPP

#ifndef USUARIOS_GESTOR_LIDERAZGO_HPP
#define USUARIOS_GESTOR_LIDERAZGO_HPP

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "tecflix/telemetria.hpp"

namespace tecflix::usuarios {

// Documento de liderazgo de la colección `liderazgo` (SPEC 17.2).
struct EstadoLiderazgo {
    std::string lider;
    uint64_t epoca = 0;
    std::vector<std::string> alDia;

    bool estaAlDia(const std::string& nodo) const;
};

// Acceso al documento de liderazgo (SPEC 17.8). La implementación real es
// AlmacenLiderazgoMongo; las pruebas usan un almacén en memoria. Todas las operaciones
// lanzan std::exception si MongoDB no responde.
class IAlmacenLiderazgo {
public:
    virtual ~IAlmacenLiderazgo() = default;

    // Crea el documento si no existe (lider = "", epoca = 0, expira en el pasado, al_dia = nodos).
    virtual void asegurarDocumento(const std::vector<std::string>& nodos) = 0;

    // findOneAndUpdate atómico de 17.2, paso 1. Devuelve el documento actualizado si `nodo` es
    // (o pasó a ser) el líder, o std::nullopt si el filtro no coincidió (otro tiene un lease
    // vigente o `nodo` no está en al_dia).
    virtual std::optional<EstadoLiderazgo> renovar(const std::string& nodo, int leaseSegundos) = 0;

    virtual std::optional<EstadoLiderazgo> leer() = 0;

    // Agrega o quita `nodo` de al_dia, solo si el documento sigue teniendo lider = `lider` y
    // epoca = `epoca` (así un primario viejo nunca modifica el documento del nuevo). Devuelve
    // false si esa condición no se cumplió.
    virtual bool cambiarAlDia(const std::string& lider, uint64_t epoca, const std::string& nodo, bool agregar) = 0;
};

// Liderazgo con lease (SPEC 17.2): un hilo renueva el lease cada `renovar` segundos y decide
// si esta instancia es primaria o réplica. puedeEscribir() aplica el auto-fencing: el primario
// deja de serlo si su última renovación exitosa EMPEZÓ hace `lease − 2 × renovar` o más.
// El reloj monotónico se inyecta para probar los tiempos sin esperar.
class GestorLiderazgo {
public:
    using Reloj = std::function<std::chrono::steady_clock::time_point()>;
    // Se llama sin candados tomados cada vez que cambia el rol.
    using AlCambiarRol = std::function<void(bool esPrimario, uint64_t epoca)>;
    using Tarea = std::function<void()>;

    struct Opciones {
        std::string nodo;                    // NODO_ID de esta instancia
        std::string par;                     // NODO_ID de la otra
        std::chrono::seconds lease{10};      // LIDERAZGO_LEASE_SEG
        std::chrono::seconds renovar{2};     // LIDERAZGO_RENOVAR_SEG
        Reloj reloj;                         // vacío = steady_clock
    };

    // Lanza std::invalid_argument si nodo o par están vacíos, son iguales o lease <= 2 × renovar.
    GestorLiderazgo(IAlmacenLiderazgo& almacen, Opciones opciones);
    ~GestorLiderazgo();

    GestorLiderazgo(const GestorLiderazgo&) = delete;
    GestorLiderazgo& operator=(const GestorLiderazgo&) = delete;

    void alCambiarRol(AlCambiarRol funcion) { alCambiarRol_ = std::move(funcion); }
    // Tarea que el hilo ejecuta antes de cada renovación (la resincronización, 17.4).
    void antesDeRenovar(Tarea tarea) { antesDeRenovar_ = std::move(tarea); }

    void iniciar();
    void detener();

    // Un ciclo del hilo: crea el documento si hace falta y renueva el lease. Público para las pruebas.
    void renovarAhora();

    // true si es primario con lease vigente (17.2, paso 3). Si el lease venció, se declara réplica.
    bool puedeEscribir();
    bool esPrimario() const;
    uint64_t epoca() const;
    // Según la última lectura del documento y los cambios propios.
    bool parAlDia() const;

    // Mientras está pausado (resincronizando), no intenta tomar el liderazgo.
    void pausarToma(bool pausar) { tomaPausada_ = pausar; }

    // Quita o agrega al par en al_dia (17.3, paso 6, y 17.4, paso 4). Si no lo puede hacer
    // (MongoDB no responde o el documento ya es de otro líder), se declara réplica y devuelve false.
    bool quitarParDeAlDia();
    bool agregarParAAlDia();

    void declararReplica(const std::string& motivo);

    const std::string& nodo() const { return opciones_.nodo; }
    const std::string& par() const { return opciones_.par; }

private:
    std::chrono::steady_clock::time_point ahora() const;
    bool cambiarParEnAlDia(bool agregar);
    // Deja de ser primario; devuelve true si lo era. Asume mutex_ tomado.
    bool dejarDeSerPrimario();
    void notificar(bool esPrimario, uint64_t epoca);
    void ciclo();

    IAlmacenLiderazgo& almacen_;
    Opciones opciones_;
    AlCambiarRol alCambiarRol_;
    Tarea antesDeRenovar_;

    mutable std::mutex mutex_;
    bool primario_ = false;
    uint64_t epoca_ = 0;
    bool parAlDia_ = false;
    bool documentoCreado_ = false;
    std::chrono::steady_clock::time_point ultimaRenovacion_{};
    std::atomic<bool> tomaPausada_{false};

    std::mutex mutexHilo_;
    std::condition_variable despertar_;
    bool detenido_ = false;
    std::thread hilo_;

    ContadorBidireccional esPrimarioMetrica_;
    ContadorBidireccional epocaMetrica_;
    Contador cambios_;
    uint64_t epocaPublicada_ = 0;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_GESTOR_LIDERAZGO_HPP

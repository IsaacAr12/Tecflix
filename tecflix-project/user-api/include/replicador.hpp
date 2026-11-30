#ifndef USUARIOS_REPLICADOR_HPP
#define USUARIOS_REPLICADOR_HPP

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>

#include "cliente_par.hpp"
#include "gestor_liderazgo.hpp"
#include "repositorio_usuarios.hpp"
#include "servicio_usuarios.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix::usuarios {

// Replicación de escrituras entre las dos instancias de Usuarios (SPEC 17.3 y 17.4).
//
// En el primario, ServicioUsuarios lo llama dentro de su mutex en cada escritura: sube la
// secuencia (guardada en replicacion.dat), envía el registro binario completo a la réplica y, si
// la réplica no confirma, la saca de al_dia ANTES de responder al cliente. Así toda escritura
// confirmada está en las dos copias, o la otra copia no puede ser líder.
//
// En la réplica, aplica lo que recibe solo si la época no es vieja y la secuencia es la
// siguiente. Un hilo propio la resincroniza con una instantánea del primario cuando arranca,
// cuando deja de ser primaria y cuando detecta un salto o que ya no está en al_dia.
//
// Todo su estado se protege con el mutex de ServicioUsuarios (ejecutarExclusivo), así las
// replicaciones se envían y se aplican en el mismo orden que las escrituras.
class Replicador : public IReplicacionEscrituras {
public:
    struct Opciones {
        size_t maximoBitacora = 10000;                       // replicaciones que se guardan para ponerse al día
        std::chrono::milliseconds esperaResincronizacion{1000};
    };

    // directorioDatos: la misma carpeta de usuarios.dat; ahí guarda replicacion.dat y escribe
    // las instantáneas recibidas antes de renombrarlas.
    Replicador(GestorLiderazgo& gestor, IClientePar& par, ServicioUsuarios& servicio, IRepositorioUsuarios& repositorio,
               const std::string& directorioDatos, Opciones opciones);
    Replicador(GestorLiderazgo& gestor, IClientePar& par, ServicioUsuarios& servicio, IRepositorioUsuarios& repositorio,
               const std::string& directorioDatos)
        : Replicador(gestor, par, servicio, repositorio, directorioDatos, Opciones{}) {}
    ~Replicador() override;

    Replicador(const Replicador&) = delete;
    Replicador& operator=(const Replicador&) = delete;

    // --- primario (IReplicacionEscrituras, se llaman con el mutex del servicio tomado) ---
    void verificarPuedeEscribir() override;
    void replicar(const Usuario& usuario, const std::string& idOperacion, const nlohmann::json& respuesta) override;

    // GET /interno/instantanea: época, secuencia, tabla de operaciones y usuarios.dat en base64.
    // Lanza NoEsPrimario si esta instancia no es el primario.
    nlohmann::json crearInstantanea();
    // POST /interno/instantanea/confirmar: la réplica ya aplicó la instantánea de esa secuencia.
    // Le envía en orden lo que se escribió después y la vuelve a agregar a al_dia. Lanza
    // NoEsPrimario, Conflicto (hay que pedir otra instantánea) o ServicioNoDisponible.
    void confirmarInstantanea(const std::string& nodo, uint64_t secuencia);

    // --- réplica ---
    // POST /interno/replicacion. Valida época y secuencia (17.3, paso 5) y aplica el registro.
    ResultadoReplicacion aplicarReplicacion(const nlohmann::json& mensaje);
    // Pide una instantánea al par, la aplica y la confirma. true si quedó al día (o es primario).
    bool resincronizar();

    // Hilo que llama a resincronizar() mientras sea réplica y no esté al día.
    void iniciar();
    void detener();

    bool puedeEscribir() { return gestor_.puedeEscribir(); }
    bool sincronizado() const { return sincronizado_.load(); }
    uint64_t secuencia() const { return secuencia_.load(); }
    int64_t epocaConocida() const { return epocaConocida_.load(); }

private:
    struct Entrada {
        uint64_t secuencia;
        nlohmann::json mensaje;
    };

    void alCambiarRol(bool primario);
    void cargarEstado();
    void guardarEstado();
    bool necesitaResincronizar() const;
    void bucle();

    GestorLiderazgo& gestor_;
    IClientePar& par_;
    ServicioUsuarios& servicio_;
    IRepositorioUsuarios& repositorio_;
    std::string directorio_;
    std::string rutaEstado_;
    Opciones opciones_;

    std::atomic<uint64_t> secuencia_{0};
    std::atomic<int64_t> epocaConocida_{0};
    std::atomic<bool> sincronizado_{false};
    std::deque<Entrada> bitacora_;  // replicaciones de este mandato, para confirmarInstantanea

    std::mutex mutexHilo_;
    std::condition_variable despertar_;
    bool detenido_ = false;
    std::thread hilo_;

    Histograma duracion_{"replicacion_usuarios_duracion_ms", "Costo de replicar cada escritura de usuarios", "ms"};
    Contador fallos_{"replicacion_usuarios_fallos_total", "Réplicas que salieron de al_dia"};
    Contador instantaneas_{"instantaneas_usuarios_total", "Instantáneas de usuarios aplicadas o enviadas"};
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_REPLICADOR_HPP

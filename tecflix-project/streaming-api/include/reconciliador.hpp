#ifndef STREAMING_RECONCILIADOR_HPP
#define STREAMING_RECONCILIADOR_HPP

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "cliente_metadata.hpp"
#include "cliente_usuarios.hpp"
#include "gestor_almacenamiento.hpp"
#include "replicador_paquetes.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix::streaming {

// Reconciliación (SPEC 19.4): un hilo que corre al arrancar y luego cada 60 s. Todas sus acciones
// son idempotentes, así que corre en los dos nodos a la vez sin coordinarse:
//   1. copia los videos listos que le faltan a este nodo (y que el par tiene);
//   2. borra las carpetas de más de 10 minutos cuyo video ya no existe en Metadata;
//   3. pasa a error las transcodificaciones sin latido hace más de 5 minutos y libera su cuota
//      (una sola vez: con el PATCH condicional y un X-Id-Operacion derivado del id del video);
//   4. borra .subidas/*.part y .replicando/* con más de 1 hora.
class Reconciliador {
public:
    using RelojMs = std::function<int64_t()>;  // milisegundos Unix

    static constexpr std::chrono::seconds kPeriodo{60};
    static constexpr std::chrono::seconds kAntiguedadHuerfano{600};
    static constexpr int64_t kSinLatidoMs = 5 * 60 * 1000;
    static constexpr std::chrono::seconds kAntiguedadTemporal{3600};
    static constexpr const char* kMensajeInterrumpido =
        "El servidor que procesaba el video se detuvo; vuelva a subirlo";

    Reconciliador(GestorAlmacenamiento& almacenamiento, IClienteMetadata& metadata, IClienteUsuarios& usuarios,
                  ReplicadorPaquetes& replicador, std::string nodo, std::string par, RelojMs reloj = relojDelSistema);
    ~Reconciliador();

    Reconciliador(const Reconciliador&) = delete;
    Reconciliador& operator=(const Reconciliador&) = delete;

    void iniciar(std::chrono::milliseconds periodo = kPeriodo);
    void detener();

    // Una pasada de los cuatro pasos. Un paso que falla no impide los siguientes.
    void ejecutarUnaVez();

    void copiarFaltantes();
    void borrarHuerfanos();
    void cerrarInterrumpidos();
    void limpiarTemporales();

    static int64_t relojDelSistema();
    // X-Id-Operacion de la liberación de cuota de un video interrumpido.
    static std::string idOperacionInterrumpido(const std::string& idVideo) { return "interrumpido-" + idVideo; }

private:
    GestorAlmacenamiento& almacenamiento_;
    IClienteMetadata& metadata_;
    IClienteUsuarios& usuarios_;
    ReplicadorPaquetes& replicador_;
    std::string nodo_;
    std::string par_;
    RelojMs reloj_;

    std::mutex mutex_;
    std::condition_variable despertar_;
    bool detenido_ = false;
    std::thread hilo_;

    Contador acciones_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_RECONCILIADOR_HPP

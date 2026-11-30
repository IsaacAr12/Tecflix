#ifndef USUARIOS_REPLICADOR_HPP
#define USUARIOS_REPLICADOR_HPP

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <nlohmann/json.hpp>
#include <ostream>
#include <string>

#include "cliente_par.hpp"
#include "gestor_liderazgo.hpp"
#include "registro_usuario.hpp"
#include "tabla_operaciones.hpp"
#include "tecflix/telemetria.hpp"

namespace tecflix::usuarios {

// Lo que el Replicador necesita del almacenamiento (lo implementa RepositorioArchivo, SPEC 17.8).
class IAlmacenReplicable {
public:
    virtual ~IAlmacenReplicable() = default;
    // Escribe el registro en su sitio, o lo anexa si el id es nuevo (réplica, 17.3 paso 4).
    virtual void aplicarRegistro(const RegistroUsuario& registro) = 0;
    // Copia completa de usuarios.dat (instantánea, 17.4).
    virtual void exportar(std::ostream& salida) = 0;
    // Reemplaza usuarios.dat por `archivoNuevo` (renombrado atómico), borra indice.idx y reabre.
    virtual void reemplazarCon(const std::filesystem::path& archivoNuevo) = 0;
};

// Replicación del API de Usuarios (SPEC 17.3 y 17.4).
//
// En el primario: numera cada escritura (secuencia, guardada con la época en replicacion.dat),
// se la envía a la réplica antes de responder y, si la réplica no confirma, la saca de al_dia.
// Mientras la réplica descarga una instantánea, encola las escrituras nuevas y se las envía al
// terminar, en orden; al confirmar la última, la vuelve a agregar a al_dia.
//
// En la réplica: aplica las replicaciones solo si la época no es vieja y la secuencia es la
// siguiente; ante un salto, pide una instantánea completa al primario.
//
// ServicioUsuarios llama a verificarPuedeEscribir() y replicar() con su mutex tomado, así la
// réplica recibe las escrituras en el mismo orden en que se aplicaron.
class Replicador {
public:
    enum class Resultado { Aceptada, EpocaObsoleta, Conflicto };

    static constexpr std::chrono::milliseconds kLimiteReplicacion{500};
    // Las replicaciones encoladas durante una instantánea esperan más: la réplica puede estar
    // reconstruyendo su índice.
    static constexpr std::chrono::milliseconds kLimiteCola{5000};

    // directorio: carpeta de usuarios.dat; ahí se guardan replicacion.dat y usuarios.dat.nuevo.
    Replicador(IAlmacenReplicable& almacen, GestorLiderazgo& gestor, IClientePar& par, TablaOperaciones& operaciones,
               const std::filesystem::path& directorio);

    // --- primario ---
    // Lanza ErrorApi(NoEsPrimario) si esta instancia no es primaria con lease vigente.
    void verificarPuedeEscribir();
    // Lanza ErrorApi(NoEsPrimario) si la réplica no confirmó y no se la pudo sacar de al_dia.
    void replicar(const RegistroUsuario& registro, const std::string& idOperacion,
                  const nlohmann::json& respuestaOperacion);
    // Contenido de GET /interno/instantanea. Llamar con el mutex de ServicioUsuarios tomado.
    std::string generarInstantanea();
    // Cuando terminó (o falló) el envío de la instantánea: vacía la cola.
    void terminarEnvioInstantanea(bool exito);

    // --- réplica ---
    Resultado aplicar(const nlohmann::json& mensaje);
    // Pide una instantánea al par y reemplaza los archivos locales. false si no se pudo.
    bool sincronizar();
    bool necesitaInstantanea() const { return necesitaInstantanea_; }
    void marcarNecesitaInstantanea() { necesitaInstantanea_ = true; }

    // Lo llama GestorLiderazgo al cambiar de rol.
    void alCambiarRol(bool esPrimario, uint64_t epoca);

    uint64_t epoca();
    uint64_t secuencia();

private:
    void cargarEstado();
    void guardarEstado();
    void fallaDeLaReplica();

    IAlmacenReplicable& almacen_;
    GestorLiderazgo& gestor_;
    IClientePar& par_;
    TablaOperaciones& operaciones_;
    std::filesystem::path directorio_;
    std::filesystem::path rutaEstado_;

    std::mutex mutex_;
    uint64_t epoca_ = 0;
    uint64_t secuencia_ = 0;
    bool instantaneaEnCurso_ = false;
    std::deque<nlohmann::json> cola_;
    std::atomic<bool> necesitaInstantanea_{true};

    Histograma duracion_;
    Contador fallos_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_REPLICADOR_HPP

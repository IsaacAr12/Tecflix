#ifndef USUARIOS_SERVICIO_USUARIOS_HPP
#define USUARIOS_SERVICIO_USUARIOS_HPP

#include <cstdint>
#include <functional>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>

#include "hasher_clave.hpp"
#include "tabla_operaciones.hpp"
#include "tecflix/telemetria.hpp"
#include "repositorio_usuarios.hpp"
#include "usuario.hpp"

namespace tecflix::usuarios {

// Quién hace la petición (SPEC 6.5): un usuario (X-Usuario-Id) o un API interno (X-Token-Interno).
// El controlador la construye y el servicio decide qué permite (SPEC 11.3).
struct Solicitante {
    bool interno = false;
    uint32_t usuarioId = 0;

    static Solicitante deUsuario(uint32_t id) { return {false, id}; }
    static Solicitante deApiInterno() { return {true, 0}; }
};

// Lo que la V2.0 agrega a cada escritura (SPEC 17.3). Lo implementa el Replicador; sin él
// (desarrollo con una sola máquina) el servicio funciona exactamente como en la V1.0.
class IReplicacionEscrituras {
public:
    virtual ~IReplicacionEscrituras() = default;
    // Paso 1: lanza ErrorApi(NoEsPrimario) si esta instancia no puede escribir. No cambia nada.
    virtual void verificarPuedeEscribir() = 0;
    // Pasos 3 a 6, después de aplicar el cambio en los archivos: envía el registro completo a la
    // réplica. Lanza ErrorApi(NoEsPrimario) si dejó de ser primario en el camino.
    virtual void replicar(const Usuario& usuario, const std::string& idOperacion,
                          const nlohmann::json& respuestaOperacion) = 0;
};

// Reglas de negocio del API de usuarios (SPEC 11): validaciones, permisos, unicidad, cuota y
// borrado lógico. No conoce HTTP ni archivos; el repositorio, el hasher, la cuota por defecto
// y el reloj se inyectan por el constructor.
//
// Un std::mutex serializa todo lo que lee, decide y escribe (registro, actualización,
// eliminación y uso de cuota), para que dos subidas simultáneas no superen la cuota y dos
// registros simultáneos no repitan el nombre (SPEC 11.7). El hash de la contraseña se calcula
// antes de tomarlo, para no bloquear a los demás durante ese cálculo.
class ServicioUsuarios {
public:
    using Reloj = std::function<int64_t()>;

    static constexpr size_t kMinCaracteresNombre = 3;
    static constexpr size_t kMinCaracteresClave = 8;
    static constexpr size_t kMaxCaracteresClave = 128;

    ServicioUsuarios(IRepositorioUsuarios& repositorio, IHasherClave& hasher, uint64_t cuotaPorDefectoBytes,
                     Reloj reloj = relojDelSistema);

    // POST /usuarios. Lanza ErrorApi: DatosInvalidos (400) o Conflicto (409, nombre o email repetidos).
    Usuario registrar(const nlohmann::json& datos);

    // POST /usuarios/login. NoAutenticado (401) si el usuario no existe o la clave es incorrecta.
    Usuario iniciarSesion(const nlohmann::json& datos);

    // GET /usuarios/{id} y GET /usuarios/{id}/cuota: el propio usuario o un API interno.
    Usuario obtener(uint32_t id, const Solicitante& solicitante);

    // PUT /usuarios/{id}: solo el propio usuario; email y clave.
    Usuario actualizar(uint32_t id, const Solicitante& solicitante, const nlohmann::json& cambios);

    // DELETE /usuarios/{id}: solo el propio usuario; Conflicto (409) si todavía tiene videos.
    void eliminar(uint32_t id, const Solicitante& solicitante);

    // POST /usuarios/{id}/uso (interno, SPEC 6.9). Positivo reserva y negativo libera. Es atómico:
    // lanza CuotaExcedida (413) sin cambiar nada si la reserva no cabe. El uso no baja de 0.
    Usuario registrarUso(uint32_t id, int64_t deltaBytes);
    // Igual, con X-Id-Operacion (SPEC 17.6): si esa operación ya se aplicó, devuelve la misma
    // respuesta sin volver a sumar. Devuelve el cuerpo de la respuesta (cuota del usuario).
    nlohmann::json registrarUso(uint32_t id, int64_t deltaBytes, const std::string& idOperacion);

    // V2.0: sin replicación (nullptr) se comporta como la V1.0.
    void configurarReplicacion(IReplicacionEscrituras* replicacion) { replicacion_ = replicacion; }
    TablaOperaciones& operaciones() { return operaciones_; }
    // Ejecuta `accion` con el mismo candado que las escrituras. Lo usa el Replicador para crear
    // y aplicar instantáneas y replicaciones en el mismo orden que las escrituras (SPEC 17.3).
    void ejecutarExclusivo(const std::function<void()>& accion);

    bool almacenamientoDisponible();

    static int64_t relojDelSistema();

private:
    static void autorizarPropio(uint32_t id, const Solicitante& solicitante);

    IRepositorioUsuarios& repositorio_;
    IHasherClave& hasher_;
    uint64_t cuotaPorDefectoBytes_;
    Reloj reloj_;
    // Credenciales de mentira: el login de un usuario inexistente calcula un hash igual de lento
    // que el de uno real, para que el tiempo de respuesta no revele qué usuarios existen.
    CredencialesClave credencialesFalsas_;
    std::mutex mutex_;

    // Asumen que el mutex está tomado.
    void verificarPuedeEscribir();
    void replicar(const Usuario& usuario, const std::string& idOperacion = "", const nlohmann::json& respuesta = {});
    Usuario aplicarUso(uint32_t id, int64_t deltaBytes);

    IReplicacionEscrituras* replicacion_ = nullptr;
    TablaOperaciones operaciones_;
    Contador operacionesRepetidas_{"operaciones_repetidas_total", "Reintentos de /uso detectados por X-Id-Operacion"};
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_SERVICIO_USUARIOS_HPP

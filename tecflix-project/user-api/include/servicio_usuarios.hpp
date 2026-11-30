#ifndef USUARIOS_SERVICIO_USUARIOS_HPP
#define USUARIOS_SERVICIO_USUARIOS_HPP

#include <cstdint>
#include <functional>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>

#include "hasher_clave.hpp"
#include "replicador.hpp"
#include "repositorio_usuarios.hpp"
#include "tabla_operaciones.hpp"
#include "tecflix/telemetria.hpp"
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

    // V2.0 (SPEC 17.6): igual que registrarUso, pero si idOperacion ya se aplicó devuelve la misma
    // respuesta (la cuota en JSON) sin volver a sumar. Con idOperacion vacío no se recuerda.
    nlohmann::json registrarUsoIdempotente(uint32_t id, int64_t deltaBytes, const std::string& idOperacion);

    // V2.0 (SPEC 17): con un replicador, cada escritura verifica el lease y se replica en el par
    // antes de responder. Sin él (desarrollo con una sola instancia) se comporta como la V1.0.
    void configurarReplicacion(Replicador* replicador) { replicador_ = replicador; }
    TablaOperaciones& operaciones() { return operaciones_; }

    // GET /interno/instantanea (17.4): con el mutex tomado, para que ninguna escritura quede a medias.
    std::string generarInstantanea();
    // POST /interno/replicacion (17.3).
    Replicador::Resultado aplicarReplicacion(const nlohmann::json& mensaje);

    bool almacenamientoDisponible();

    static int64_t relojDelSistema();

private:
    static void autorizarPropio(uint32_t id, const Solicitante& solicitante);
    // Asumen el mutex tomado.
    void verificarPuedeEscribir();
    void replicar(const Usuario& usuario, const std::string& idOperacion = "", const nlohmann::json& respuesta = {});
    Usuario aplicarUso(uint32_t id, int64_t deltaBytes);
    Replicador& replicadorObligatorio();

    IRepositorioUsuarios& repositorio_;
    IHasherClave& hasher_;
    uint64_t cuotaPorDefectoBytes_;
    Reloj reloj_;
    // Credenciales de mentira: el login de un usuario inexistente calcula un hash igual de lento
    // que el de uno real, para que el tiempo de respuesta no revele qué usuarios existen.
    CredencialesClave credencialesFalsas_;
    std::mutex mutex_;
    Replicador* replicador_ = nullptr;
    TablaOperaciones operaciones_;
    Contador operacionesRepetidas_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_SERVICIO_USUARIOS_HPP

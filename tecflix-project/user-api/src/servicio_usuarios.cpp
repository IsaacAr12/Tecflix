#include "servicio_usuarios.hpp"

#include <ctime>
#include <initializer_list>
#include <iostream>

#include "registro_usuario.hpp"
#include "tecflix/errores.hpp"

namespace tecflix::usuarios {

namespace {

using nlohmann::json;

[[noreturn]] void datosInvalidos(const std::string& mensaje) { throw ErrorApi(TipoError::DatosInvalidos, mensaje); }

// Todo campo que no sea de los esperados responde 400, en particular id, cuota_bytes y usado_bytes:
// la cuota no se puede modificar por ningún camino (SPEC 11.2).
void rechazarCamposDesconocidos(const json& datos, std::initializer_list<const char*> permitidos) {
    for (const auto& [nombre, valor] : datos.items()) {
        bool conocido = false;
        for (const char* permitido : permitidos) conocido = conocido || nombre == permitido;
        if (!conocido) datosInvalidos("Campo no permitido: '" + nombre + "'");
    }
}

std::string textoObligatorio(const json& datos, const char* campo) {
    const auto encontrado = datos.find(campo);
    if (encontrado == datos.end()) datosInvalidos(std::string("Falta el campo '") + campo + "'");
    if (!encontrado->is_string()) datosInvalidos(std::string("El campo '") + campo + "' debe ser texto");
    return encontrado->get<std::string>();
}

bool esCaracterDeNombre(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
}

void validarNombreUsuario(const std::string& nombre) {
    if (nombre.size() < ServicioUsuarios::kMinCaracteresNombre || nombre.size() > kMaxCaracteresNombreUsuario) {
        datosInvalidos("nombre_usuario debe tener entre 3 y 31 caracteres");
    }
    for (const char c : nombre) {
        if (!esCaracterDeNombre(static_cast<unsigned char>(c))) {
            datosInvalidos("nombre_usuario solo admite letras, dígitos, '_', '.' y '-'");
        }
    }
}

void validarEmail(const std::string& email) {
    if (email.empty() || email.size() > kMaxCaracteresEmail) datosInvalidos("email debe tener entre 1 y 63 caracteres");
    for (const char c : email) {
        if (static_cast<unsigned char>(c) <= ' ' || c == 0x7F) datosInvalidos("email no puede tener espacios ni caracteres de control");
    }
    const size_t arroba = email.find('@');
    if (arroba == std::string::npos || arroba != email.rfind('@')) datosInvalidos("email debe tener una sola '@'");
    if (arroba == 0) datosInvalidos("email no tiene nada antes de la '@'");
    const std::string dominio = email.substr(arroba + 1);
    if (dominio.size() < 3 || dominio.find('.') == std::string::npos || dominio.front() == '.' || dominio.back() == '.') {
        datosInvalidos("el dominio del email no es válido");
    }
}

void validarClave(const std::string& clave) {
    if (clave.size() < ServicioUsuarios::kMinCaracteresClave || clave.size() > ServicioUsuarios::kMaxCaracteresClave) {
        datosInvalidos("clave debe tener entre 8 y 128 caracteres");
    }
}

[[noreturn]] void usuarioNoEncontrado() { throw ErrorApi(TipoError::NoEncontrado, "El usuario no existe"); }

}  // namespace

int64_t ServicioUsuarios::relojDelSistema() { return static_cast<int64_t>(std::time(nullptr)); }

ServicioUsuarios::ServicioUsuarios(IRepositorioUsuarios& repositorio, IHasherClave& hasher,
                                   uint64_t cuotaPorDefectoBytes, Reloj reloj)
    : repositorio_(repositorio),
      hasher_(hasher),
      cuotaPorDefectoBytes_(cuotaPorDefectoBytes),
      reloj_(std::move(reloj)),
      credencialesFalsas_(hasher.generar("clave-que-nadie-usa")),
      operacionesRepetidas_("operaciones_repetidas_total", "Reintentos de /uso reconocidos por X-Id-Operacion") {}

void ServicioUsuarios::verificarPuedeEscribir() {
    if (replicador_ != nullptr) replicador_->verificarPuedeEscribir();
}

void ServicioUsuarios::replicar(const Usuario& usuario, const std::string& idOperacion, const json& respuesta) {
    if (replicador_ != nullptr) replicador_->replicar(aRegistro(usuario), idOperacion, respuesta);
}

Replicador& ServicioUsuarios::replicadorObligatorio() {
    if (replicador_ == nullptr) throw ErrorApi(TipoError::NoEncontrado, "La replicación no está activa en esta instancia");
    return *replicador_;
}

std::string ServicioUsuarios::generarInstantanea() {
    Replicador& replicador = replicadorObligatorio();
    const std::lock_guard<std::mutex> candado(mutex_);
    return replicador.generarInstantanea();
}

Replicador::Resultado ServicioUsuarios::aplicarReplicacion(const json& mensaje) {
    // Sin el mutex del servicio: la réplica no escribe por su cuenta, y así un primario que
    // replica (con su mutex tomado) nunca espera a otro que hace lo mismo.
    return replicadorObligatorio().aplicar(mensaje);
}

void ServicioUsuarios::autorizarPropio(uint32_t id, const Solicitante& solicitante) {
    if (solicitante.interno || solicitante.usuarioId != id) {
        throw ErrorApi(TipoError::SinPermiso, "Solo el propio usuario puede hacer esta acción");
    }
}

Usuario ServicioUsuarios::registrar(const json& datos) {
    rechazarCamposDesconocidos(datos, {"nombre_usuario", "email", "clave"});
    const std::string nombre = textoObligatorio(datos, "nombre_usuario");
    const std::string email = textoObligatorio(datos, "email");
    const std::string clave = textoObligatorio(datos, "clave");
    validarNombreUsuario(nombre);
    validarEmail(email);
    validarClave(clave);

    Usuario usuario;
    usuario.nombreUsuario = nombre;
    usuario.email = email;
    usuario.cuotaBytes = cuotaPorDefectoBytes_;
    usuario.usadoBytes = 0;
    usuario.fechaRegistro = reloj_();
    usuario.activo = true;
    usuario.credenciales = hasher_.generar(clave);  // antes del candado: es la parte lenta

    const std::lock_guard<std::mutex> candado(mutex_);
    verificarPuedeEscribir();
    if (repositorio_.obtenerPorNombre(nombre)) {
        throw ErrorApi(TipoError::Conflicto, "El nombre de usuario ya está registrado");
    }
    if (repositorio_.obtenerPorEmail(email)) throw ErrorApi(TipoError::Conflicto, "El email ya está registrado");
    const Usuario creado = repositorio_.crear(usuario);
    replicar(creado);
    return creado;
}

Usuario ServicioUsuarios::iniciarSesion(const json& datos) {
    rechazarCamposDesconocidos(datos, {"nombre_usuario", "clave"});
    const std::string nombre = textoObligatorio(datos, "nombre_usuario");
    const std::string clave = textoObligatorio(datos, "clave");

    const std::optional<Usuario> usuario = repositorio_.obtenerPorNombre(nombre);
    // Se hace el mismo cálculo exista o no el usuario.
    const bool correcta = hasher_.verificar(clave, usuario ? usuario->credenciales : credencialesFalsas_);
    if (!usuario || !correcta) throw ErrorApi(TipoError::NoAutenticado, "Nombre de usuario o clave incorrectos");
    return *usuario;
}

Usuario ServicioUsuarios::obtener(uint32_t id, const Solicitante& solicitante) {
    if (!solicitante.interno && solicitante.usuarioId != id) {
        throw ErrorApi(TipoError::SinPermiso, "Solo el propio usuario puede consultar estos datos");
    }
    const std::optional<Usuario> usuario = repositorio_.obtenerPorId(id);
    if (!usuario) usuarioNoEncontrado();
    return *usuario;
}

Usuario ServicioUsuarios::actualizar(uint32_t id, const Solicitante& solicitante, const json& cambios) {
    autorizarPropio(id, solicitante);
    rechazarCamposDesconocidos(cambios, {"email", "clave", "clave_actual"});
    const bool cambiaEmail = cambios.contains("email");
    const bool cambiaClave = cambios.contains("clave");
    if (!cambiaEmail && !cambiaClave) datosInvalidos("Indique el email o la clave que se quiere cambiar");
    if (cambios.contains("clave_actual") && !cambiaClave) datosInvalidos("clave_actual solo se usa junto con clave");

    std::string email;
    std::string claveNueva;
    std::string claveActual;
    if (cambiaEmail) {
        email = textoObligatorio(cambios, "email");
        validarEmail(email);
    }
    if (cambiaClave) {
        claveNueva = textoObligatorio(cambios, "clave");
        claveActual = textoObligatorio(cambios, "clave_actual");
        validarClave(claveNueva);
    }

    const std::lock_guard<std::mutex> candado(mutex_);
    verificarPuedeEscribir();
    std::optional<Usuario> usuario = repositorio_.obtenerPorId(id);
    if (!usuario) usuarioNoEncontrado();

    if (cambiaClave) {
        if (!hasher_.verificar(claveActual, usuario->credenciales)) {
            throw ErrorApi(TipoError::NoAutenticado, "La clave actual es incorrecta");
        }
        usuario->credenciales = hasher_.generar(claveNueva);
    }
    if (cambiaEmail) {
        const std::optional<Usuario> otro = repositorio_.obtenerPorEmail(email);
        if (otro && otro->id != id) throw ErrorApi(TipoError::Conflicto, "El email ya está registrado");
        usuario->email = email;
    }
    if (!repositorio_.actualizar(*usuario)) usuarioNoEncontrado();
    replicar(*usuario);
    return *usuario;
}

void ServicioUsuarios::eliminar(uint32_t id, const Solicitante& solicitante) {
    autorizarPropio(id, solicitante);

    const std::lock_guard<std::mutex> candado(mutex_);
    verificarPuedeEscribir();
    std::optional<Usuario> usuario = repositorio_.obtenerPorId(id);
    if (!usuario) usuarioNoEncontrado();
    if (usuario->usadoBytes > 0) {
        // Todavía tiene videos en Metadata y Streaming; borrarlo los dejaría huérfanos (SPEC 11.4).
        throw ErrorApi(TipoError::Conflicto, "El usuario todavía tiene videos; elimínelos antes de borrar la cuenta");
    }
    usuario->activo = false;
    if (!repositorio_.actualizar(*usuario)) usuarioNoEncontrado();
    replicar(*usuario);
}

Usuario ServicioUsuarios::registrarUso(uint32_t id, int64_t deltaBytes) {
    // La lectura, la verificación y la escritura van bajo el mismo candado: es lo que hace
    // atómica la reserva de cuota (SPEC 6.9).
    const std::lock_guard<std::mutex> candado(mutex_);
    verificarPuedeEscribir();
    const Usuario usuario = aplicarUso(id, deltaBytes);
    replicar(usuario);
    return usuario;
}

json ServicioUsuarios::registrarUsoIdempotente(uint32_t id, int64_t deltaBytes, const std::string& idOperacion) {
    if (idOperacion.empty()) return registrarUso(id, deltaBytes).cuotaAJson();
    const std::lock_guard<std::mutex> candado(mutex_);
    verificarPuedeEscribir();
    if (const std::optional<json> previa = operaciones_.buscar(idOperacion)) {
        operacionesRepetidas_.sumar();
        return *previa;
    }
    const Usuario usuario = aplicarUso(id, deltaBytes);
    const json respuesta = usuario.cuotaAJson();
    // Se guarda antes de replicar: el mensaje de replicación lleva la misma entrada (17.6).
    operaciones_.guardar(idOperacion, respuesta);
    replicar(usuario, idOperacion, respuesta);
    return respuesta;
}

Usuario ServicioUsuarios::aplicarUso(uint32_t id, int64_t deltaBytes) {
    std::optional<Usuario> usuario = repositorio_.obtenerPorId(id);
    if (!usuario) usuarioNoEncontrado();

    if (deltaBytes >= 0) {
        if (static_cast<uint64_t>(deltaBytes) > usuario->disponibleBytes()) {
            throw ErrorApi(TipoError::CuotaExcedida, "La reserva supera la cuota disponible");
        }
        usuario->usadoBytes += static_cast<uint64_t>(deltaBytes);
    } else {
        // -(delta + 1) + 1 evita el desbordamiento con el menor int64_t.
        const uint64_t liberar = static_cast<uint64_t>(-(deltaBytes + 1)) + 1;
        if (liberar > usuario->usadoBytes) {
            std::cerr << "[user-api] Aviso: se intentó liberar " << liberar << " bytes pero el usuario " << id
                      << " solo usa " << usuario->usadoBytes << "; el uso queda en 0\n";
            usuario->usadoBytes = 0;
        } else {
            usuario->usadoBytes -= liberar;
        }
    }
    if (!repositorio_.actualizar(*usuario)) usuarioNoEncontrado();
    return *usuario;
}

bool ServicioUsuarios::almacenamientoDisponible() { return repositorio_.disponible(); }

}  // namespace tecflix::usuarios

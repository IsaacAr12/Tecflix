#ifndef USUARIOS_REPOSITORIO_USUARIOS_HPP
#define USUARIOS_REPOSITORIO_USUARIOS_HPP

#include <cstdint>
#include <optional>
#include <ostream>
#include <string>

#include "usuario.hpp"

namespace tecflix::usuarios {

// Acceso a los datos de los usuarios (SPEC 11.8). ServicioUsuarios depende de esta interfaz y
// no de los archivos: en producción recibe un RepositorioArchivo y en las pruebas unitarias
// un repositorio en memoria. Solo devuelve usuarios activos (los eliminados no existen para
// quien consulta).
class IRepositorioUsuarios {
public:
    virtual ~IRepositorioUsuarios() = default;

    // Guarda un usuario nuevo, le asigna el siguiente id (desde 1, nunca se reutiliza) y lo
    // devuelve con ese id. El campo `id` de la entrada se ignora.
    virtual Usuario crear(const Usuario& usuario) = 0;

    virtual std::optional<Usuario> obtenerPorId(uint32_t id) = 0;
    // Sin distinguir mayúsculas.
    virtual std::optional<Usuario> obtenerPorNombre(const std::string& nombreUsuario) = 0;
    virtual std::optional<Usuario> obtenerPorEmail(const std::string& email) = 0;

    // Reemplaza el registro del usuario (mismo id). Con `activo = false` lo elimina y libera
    // su nombre y su email. Devuelve false si el usuario no existe o ya estaba eliminado.
    virtual bool actualizar(const Usuario& usuario) = 0;

    // true si el almacenamiento responde (para GET /salud).
    virtual bool disponible() = 0;

    // V2.0 (SPEC 17.3 y 17.4): replicación entre los dos nodos.
    // Escribe el usuario tal como lo envió el primario (con su id, activo o eliminado): lo
    // reemplaza si ya existe o lo agrega si es nuevo. No aplica reglas de negocio.
    virtual void aplicarRegistro(const Usuario& usuario) = 0;
    // Escribe el contenido completo de usuarios.dat (formato de 11.1), para una instantánea.
    virtual void exportar(std::ostream& salida) = 0;
    // Reemplaza todos los datos por los del archivo dado (mismo formato que usuarios.dat). El
    // archivo se consume. Lanza ErrorAlmacenamiento si no es válido; en ese caso no cambia nada.
    virtual void reemplazarCon(const std::string& rutaArchivo) = 0;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_REPOSITORIO_USUARIOS_HPP

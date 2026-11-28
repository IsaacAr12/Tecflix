#ifndef USUARIOS_REPOSITORIO_USUARIOS_HPP
#define USUARIOS_REPOSITORIO_USUARIOS_HPP

#include <cstdint>
#include <optional>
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
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_REPOSITORIO_USUARIOS_HPP

#ifndef USUARIOS_CONTROLADOR_USUARIOS_HPP
#define USUARIOS_CONTROLADOR_USUARIOS_HPP

#include <httplib.h>

#include <cstdint>
#include <string>

#include "replicador.hpp"
#include "servicio_usuarios.hpp"

namespace tecflix::usuarios {

// Rutas REST del API de usuarios (SPEC 11.3 y 6.9). Solo traduce entre HTTP y ServicioUsuarios;
// no contiene lógica de negocio.
//
//   POST   /usuarios                 público
//   POST   /usuarios/login           público
//   GET    /usuarios/{id}            X-Usuario-Id propio, o interno
//   PUT    /usuarios/{id}            X-Usuario-Id propio
//   DELETE /usuarios/{id}            X-Usuario-Id propio
//   GET    /usuarios/{id}/cuota      X-Usuario-Id propio, o interno
//   POST   /usuarios/{id}/uso        interno (X-Id-Operacion opcional, SPEC 17.6)
//
// V2.0 (SPEC 17.7), solo si hay Replicador:
//   GET    /salud/escritura          sin autenticación: 200 si es primario con lease vigente, si no 503
//   POST   /interno/replicacion      interno
//   GET    /interno/instantanea      interno, solo el primario
//   POST   /interno/instantanea/confirmar   interno, solo el primario
//
// En cada ruta con {id} el orden es: formato del id (400), identidad (401), permiso (403) y
// existencia (404).
class ControladorUsuarios {
public:
    // replicador: nullptr en una sola máquina (V1.0); /salud/escritura responde siempre 200.
    ControladorUsuarios(ServicioUsuarios& servicio, std::string tokenInterno, Replicador* replicador = nullptr);

    void registrarRutas(httplib::Server& servidor);

private:
    // Un API interno (X-Token-Interno válido) o un usuario (X-Usuario-Id). Lanza NoAutenticado
    // si no hay ninguno de los dos.
    Solicitante identificar(const httplib::Request& req) const;
    // Primer grupo de la ruta como id de usuario. Lanza DatosInvalidos si no es un entero de 1 a 4294967295.
    static uint32_t idDeLaRuta(const httplib::Request& req);

    void registrarRutasReplicacion(httplib::Server& servidor);

    ServicioUsuarios& servicio_;
    std::string tokenInterno_;
    Replicador* replicador_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_CONTROLADOR_USUARIOS_HPP

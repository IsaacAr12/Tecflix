#ifndef USUARIOS_CONTROLADOR_USUARIOS_HPP
#define USUARIOS_CONTROLADOR_USUARIOS_HPP

#include <httplib.h>

#include <cstdint>
#include <functional>
#include <string>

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
//   POST   /usuarios/{id}/uso        interno (V2.0: X-Id-Operacion opcional, SPEC 17.6)
//   GET    /salud/escritura          sin autenticación, para HAProxy (SPEC 17.7)
//   POST   /interno/replicacion      interno (SPEC 17.3)
//   GET    /interno/instantanea      interno (SPEC 17.4)
//
// En cada ruta con {id} el orden es: formato del id (400), identidad (401), permiso (403) y
// existencia (404).
class ControladorUsuarios {
public:
    // puedeEscribir: para /salud/escritura; vacío = siempre 200 (una sola instancia, V1.0).
    // alTerminarInstantanea: se llama cuando terminó de enviarse una instantánea (true si llegó entera).
    ControladorUsuarios(ServicioUsuarios& servicio, std::string tokenInterno,
                        std::function<bool()> puedeEscribir = {},
                        std::function<void(bool)> alTerminarInstantanea = {});

    void registrarRutas(httplib::Server& servidor);

private:
    // Un API interno (X-Token-Interno válido) o un usuario (X-Usuario-Id). Lanza NoAutenticado
    // si no hay ninguno de los dos.
    Solicitante identificar(const httplib::Request& req) const;
    // Primer grupo de la ruta como id de usuario. Lanza DatosInvalidos si no es un entero de 1 a 4294967295.
    static uint32_t idDeLaRuta(const httplib::Request& req);

    ServicioUsuarios& servicio_;
    std::string tokenInterno_;
    std::function<bool()> puedeEscribir_;
    std::function<void(bool)> alTerminarInstantanea_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_CONTROLADOR_USUARIOS_HPP

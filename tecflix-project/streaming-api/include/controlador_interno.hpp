#ifndef STREAMING_CONTROLADOR_INTERNO_HPP
#define STREAMING_CONTROLADOR_INTERNO_HPP

#include <httplib.h>

#include <string>

#include "gestor_almacenamiento.hpp"
#include "replicador_paquetes.hpp"

namespace tecflix::streaming {

// Endpoints internos de la V2.0 (SPEC 19.5), todos con X-Token-Interno:
//   POST   /interno/videos/{id}/replicar          encola la copia del paquete desde el par (202)
//   GET    /interno/videos/{id}/paquete           {"archivos": [{"nombre", "bytes"}]}; 404 si no está completo
//   GET    /interno/videos/{id}/archivos/{nombre} el archivo, en flujo
//   DELETE /interno/videos/{id}                   borra la carpeta local (204 aunque no existiera)
class ControladorInterno {
public:
    ControladorInterno(GestorAlmacenamiento& almacenamiento, ReplicadorPaquetes& replicador, std::string tokenInterno);

    void registrarRutas(httplib::Server& servidor);

private:
    GestorAlmacenamiento& almacenamiento_;
    ReplicadorPaquetes& replicador_;
    std::string tokenInterno_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_CONTROLADOR_INTERNO_HPP

#ifndef USUARIOS_ALMACEN_LIDERAZGO_MONGO_HPP
#define USUARIOS_ALMACEN_LIDERAZGO_MONGO_HPP

#include <memory>
#include <mongocxx/pool.hpp>
#include <string>

#include "gestor_liderazgo.hpp"

namespace tecflix::usuarios {

// Documento de liderazgo en MongoDB (SPEC 17.2 y 17.8). Es la única clase del API de Usuarios
// que conoce MongoDB: los usuarios nunca se guardan ahí, solo quién manda. Todas las escrituras
// usan w: "majority", para que el lease no se pierda en una elección del replica set. La hora
// del lease la pone el servidor de MongoDB ($$NOW), así no importa el desfase de los relojes.
// mongocxx::instance debe existir antes (se crea en main).
class AlmacenLiderazgoMongo : public IAlmacenLiderazgo {
public:
    static constexpr const char* kColeccion = "liderazgo";
    static constexpr const char* kIdDocumento = "user-api";

    // Lanza ErrorConfiguracion si la URI es inválida.
    AlmacenLiderazgoMongo(const std::string& uri, std::string baseDatos);

    void asegurarDocumento(const std::vector<std::string>& nodos) override;
    std::optional<EstadoLiderazgo> renovar(const std::string& nodo, int leaseSegundos) override;
    std::optional<EstadoLiderazgo> leer() override;
    bool cambiarAlDia(const std::string& lider, uint64_t epoca, const std::string& nodo, bool agregar) override;

    // Para las pruebas: borra el documento.
    void borrarDocumento();

private:
    std::unique_ptr<mongocxx::pool> pool_;
    std::string baseDatos_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_ALMACEN_LIDERAZGO_MONGO_HPP

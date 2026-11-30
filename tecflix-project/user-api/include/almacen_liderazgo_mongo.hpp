#ifndef USUARIOS_ALMACEN_LIDERAZGO_MONGO_HPP
#define USUARIOS_ALMACEN_LIDERAZGO_MONGO_HPP

#include <memory>
#include <mongocxx/pool.hpp>
#include <string>

#include "almacen_liderazgo.hpp"

namespace tecflix::usuarios {

// Documento de liderazgo en la colección `liderazgo` de MongoDB (SPEC 17.2). Es la única clase
// de Usuarios que conoce MongoDB. Todas las escrituras usan w: "majority", para que una
// renovación confirmada no se pierda en una elección del replica set.
//
// Requiere que exista un mongocxx::instance en el proceso (main lo crea).
class AlmacenLiderazgoMongo : public IAlmacenLiderazgo {
public:
    static constexpr const char* kIdDocumento = "user-api";

    // Lanza ErrorConfiguracion si la URI no es válida. No se conecta todavía.
    AlmacenLiderazgoMongo(const std::string& uri, std::string baseDatos = "tecflix",
                          std::string coleccion = "liderazgo");

    void asegurarDocumento(const std::vector<std::string>& nodos) override;
    EstadoLiderazgo renovar(const std::string& nodo, int64_t leaseMilisegundos) override;
    EstadoLiderazgo leer(const std::string& nodo) override;
    bool quitarDeAlDia(const std::string& nodo, const std::string& lider, int64_t epoca) override;
    bool agregarAAlDia(const std::string& nodo, const std::string& lider, int64_t epoca) override;
    void liberar(const std::string& lider, int64_t epoca) override;

private:
    std::unique_ptr<mongocxx::pool> pool_;
    std::string baseDatos_;
    std::string coleccion_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_ALMACEN_LIDERAZGO_MONGO_HPP

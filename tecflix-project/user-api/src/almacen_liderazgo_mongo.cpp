#include "almacen_liderazgo_mongo.hpp"

#include <bsoncxx/builder/basic/array.hpp>
#include <bsoncxx/builder/basic/document.hpp>
#include <bsoncxx/builder/basic/kvp.hpp>
#include <bsoncxx/types.hpp>
#include <chrono>
#include <mongocxx/client.hpp>
#include <mongocxx/collection.hpp>
#include <mongocxx/exception/exception.hpp>
#include <mongocxx/exception/operation_exception.hpp>
#include <mongocxx/options/find_one_and_update.hpp>
#include <mongocxx/options/update.hpp>
#include <mongocxx/pipeline.hpp>
#include <mongocxx/uri.hpp>
#include <mongocxx/write_concern.hpp>

#include "tecflix/configuracion.hpp"

namespace tecflix::usuarios {

using bsoncxx::builder::basic::kvp;
using bsoncxx::builder::basic::make_array;
using bsoncxx::builder::basic::make_document;

namespace {

constexpr int kErrorClaveDuplicada = 11000;

std::unique_ptr<mongocxx::pool> crearPool(const std::string& uri) {
    try {
        return std::make_unique<mongocxx::pool>(mongocxx::uri{uri});
    } catch (const mongocxx::exception& e) {
        throw ErrorConfiguracion(std::string("URI_MONGO inválida: ") + e.what());
    }
}

// w: "majority" con un límite, para que una renovación no espere para siempre si no hay mayoría
// (el auto-fencing del GestorLiderazgo no depende de cuánto tarde esta llamada).
mongocxx::write_concern mayoria() {
    mongocxx::write_concern escritura;
    escritura.acknowledge_level(mongocxx::write_concern::level::k_majority);
    escritura.majority(std::chrono::milliseconds(5000));
    return escritura;
}

EstadoLiderazgo leerDocumento(bsoncxx::document::view documento, const std::string& nodo) {
    EstadoLiderazgo estado;
    if (auto lider = documento["lider"]; lider && lider.type() == bsoncxx::type::k_string) {
        estado.lider = std::string(lider.get_string().value);
    }
    if (auto epoca = documento["epoca"]) {
        if (epoca.type() == bsoncxx::type::k_int64) estado.epoca = epoca.get_int64().value;
        if (epoca.type() == bsoncxx::type::k_int32) estado.epoca = epoca.get_int32().value;
    }
    if (auto alDia = documento["al_dia"]; alDia && alDia.type() == bsoncxx::type::k_array) {
        for (const auto& elemento : alDia.get_array().value) {
            if (elemento.type() == bsoncxx::type::k_string) estado.alDia.emplace_back(elemento.get_string().value);
        }
    }
    estado.soyLider = !nodo.empty() && estado.lider == nodo;
    return estado;
}

}  // namespace

AlmacenLiderazgoMongo::AlmacenLiderazgoMongo(const std::string& uri, std::string baseDatos, std::string coleccion)
    : pool_(crearPool(uri)), baseDatos_(std::move(baseDatos)), coleccion_(std::move(coleccion)) {}

void AlmacenLiderazgoMongo::asegurarDocumento(const std::vector<std::string>& nodos) {
    auto cliente = pool_->acquire();
    auto coleccion = (*cliente)[baseDatos_][coleccion_];
    bsoncxx::builder::basic::array lista;
    for (const std::string& nodo : nodos) lista.append(nodo);
    mongocxx::options::insert opciones;
    opciones.write_concern(mayoria());
    try {
        coleccion.insert_one(make_document(kvp("_id", kIdDocumento), kvp("lider", ""), kvp("epoca", int64_t{0}),
                                           kvp("expira", bsoncxx::types::b_date{std::chrono::milliseconds(0)}),
                                           kvp("al_dia", lista)),
                             opciones);
    } catch (const mongocxx::operation_exception& e) {
        // Ya existe (la otra instancia lo creó primero, o es un reinicio): no se toca.
        if (e.code().value() != kErrorClaveDuplicada) throw;
    }
}

EstadoLiderazgo AlmacenLiderazgoMongo::renovar(const std::string& nodo, int64_t leaseMilisegundos) {
    auto cliente = pool_->acquire();
    auto coleccion = (*cliente)[baseDatos_][coleccion_];

    // filtro: es el documento, este nodo está al día y (ya es el líder o el lease venció).
    // $$NOW es la hora del servidor de MongoDB: no importa el desfase entre los relojes de A y B.
    auto filtro = make_document(
        kvp("_id", kIdDocumento), kvp("al_dia", nodo),
        kvp("$or", make_array(make_document(kvp("lider", nodo)),
                              make_document(kvp("$expr", make_document(kvp("$lt", make_array("$expira", "$$NOW"))))))));

    // Actualización con pipeline: las expresiones leen el documento ANTES del cambio, así que
    // la época sube solo si el líder era otro.
    mongocxx::pipeline actualizacion;
    actualizacion.add_fields(make_document(
        kvp("epoca", make_document(kvp(
                         "$cond", make_array(make_document(kvp("$eq", make_array("$lider", nodo))), "$epoca",
                                             make_document(kvp("$add", make_array("$epoca", int64_t{1}))))))),
        kvp("lider", nodo),
        kvp("expira", make_document(kvp("$add", make_array("$$NOW", leaseMilisegundos))))));

    mongocxx::options::find_one_and_update opciones;
    opciones.return_document(mongocxx::options::return_document::k_after);
    opciones.write_concern(mayoria());

    auto resultado = coleccion.find_one_and_update(filtro.view(), actualizacion, opciones);
    if (resultado) return leerDocumento(resultado->view(), nodo);
    return leer(nodo);  // no se cumplió el filtro: otro es el líder o este nodo no está al día
}

EstadoLiderazgo AlmacenLiderazgoMongo::leer(const std::string& nodo) {
    auto cliente = pool_->acquire();
    auto coleccion = (*cliente)[baseDatos_][coleccion_];
    auto documento = coleccion.find_one(make_document(kvp("_id", kIdDocumento)));
    if (!documento) return EstadoLiderazgo{};
    return leerDocumento(documento->view(), nodo);
}

bool AlmacenLiderazgoMongo::quitarDeAlDia(const std::string& nodo, const std::string& lider, int64_t epoca) {
    auto cliente = pool_->acquire();
    auto coleccion = (*cliente)[baseDatos_][coleccion_];
    mongocxx::options::update opciones;
    opciones.write_concern(mayoria());
    auto resultado = coleccion.update_one(
        make_document(kvp("_id", kIdDocumento), kvp("lider", lider), kvp("epoca", epoca)),
        make_document(kvp("$pull", make_document(kvp("al_dia", nodo)))), opciones);
    return resultado && resultado->matched_count() > 0;
}

bool AlmacenLiderazgoMongo::agregarAAlDia(const std::string& nodo, const std::string& lider, int64_t epoca) {
    auto cliente = pool_->acquire();
    auto coleccion = (*cliente)[baseDatos_][coleccion_];
    mongocxx::options::update opciones;
    opciones.write_concern(mayoria());
    auto resultado = coleccion.update_one(
        make_document(kvp("_id", kIdDocumento), kvp("lider", lider), kvp("epoca", epoca)),
        make_document(kvp("$addToSet", make_document(kvp("al_dia", nodo)))), opciones);
    return resultado && resultado->matched_count() > 0;
}

void AlmacenLiderazgoMongo::liberar(const std::string& lider, int64_t epoca) {
    auto cliente = pool_->acquire();
    auto coleccion = (*cliente)[baseDatos_][coleccion_];
    mongocxx::options::update opciones;
    opciones.write_concern(mayoria());
    coleccion.update_one(
        make_document(kvp("_id", kIdDocumento), kvp("lider", lider), kvp("epoca", epoca)),
        make_document(kvp("$set", make_document(kvp("expira", bsoncxx::types::b_date{std::chrono::milliseconds(0)})))),
        opciones);
}

}  // namespace tecflix::usuarios

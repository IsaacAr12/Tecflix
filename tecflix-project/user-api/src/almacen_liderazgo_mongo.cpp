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
#include <mongocxx/options/insert.hpp>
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

constexpr int kCodigoClaveDuplicada = 11000;

mongocxx::write_concern mayoria() {
    mongocxx::write_concern concern;
    concern.majority(std::chrono::milliseconds(5000));
    return concern;
}

EstadoLiderazgo desdeDocumento(bsoncxx::document::view documento) {
    EstadoLiderazgo estado;
    if (auto lider = documento["lider"]; lider && lider.type() == bsoncxx::type::k_string) {
        estado.lider = std::string(lider.get_string().value);
    }
    if (auto epoca = documento["epoca"]) {
        if (epoca.type() == bsoncxx::type::k_int64) estado.epoca = static_cast<uint64_t>(epoca.get_int64().value);
        if (epoca.type() == bsoncxx::type::k_int32) estado.epoca = static_cast<uint64_t>(epoca.get_int32().value);
        if (epoca.type() == bsoncxx::type::k_double) estado.epoca = static_cast<uint64_t>(epoca.get_double().value);
    }
    if (auto alDia = documento["al_dia"]; alDia && alDia.type() == bsoncxx::type::k_array) {
        for (const auto& nodo : alDia.get_array().value) {
            if (nodo.type() == bsoncxx::type::k_string) estado.alDia.emplace_back(nodo.get_string().value);
        }
    }
    return estado;
}

std::unique_ptr<mongocxx::pool> crearPool(const std::string& uri) {
    try {
        return std::make_unique<mongocxx::pool>(mongocxx::uri{uri});
    } catch (const mongocxx::exception& e) {
        throw ErrorConfiguracion(std::string("URI_MONGO inválida: ") + e.what());
    }
}

}  // namespace

AlmacenLiderazgoMongo::AlmacenLiderazgoMongo(const std::string& uri, std::string baseDatos)
    : pool_(crearPool(uri)), baseDatos_(std::move(baseDatos)) {}

void AlmacenLiderazgoMongo::asegurarDocumento(const std::vector<std::string>& nodos) {
    auto cliente = pool_->acquire();
    auto coleccion = (*cliente)[baseDatos_][kColeccion];
    bsoncxx::builder::basic::array alDia;
    for (const auto& nodo : nodos) alDia.append(nodo);
    mongocxx::options::insert opciones;
    opciones.write_concern(mayoria());
    try {
        coleccion.insert_one(make_document(kvp("_id", kIdDocumento), kvp("lider", ""), kvp("epoca", int64_t{0}),
                                           kvp("expira", bsoncxx::types::b_date{std::chrono::milliseconds{0}}),
                                           kvp("al_dia", alDia)),
                             opciones);
    } catch (const mongocxx::operation_exception& e) {
        if (e.code().value() != kCodigoClaveDuplicada) throw;  // ya existía: no se toca
    }
}

std::optional<EstadoLiderazgo> AlmacenLiderazgoMongo::renovar(const std::string& nodo, int leaseSegundos) {
    auto cliente = pool_->acquire();
    auto coleccion = (*cliente)[baseDatos_][kColeccion];

    // Filtro de 17.2, paso 1: es mío, o el lease venció; y estoy al día.
    auto filtro = make_document(
        kvp("_id", kIdDocumento), kvp("al_dia", nodo),
        kvp("$or", make_array(make_document(kvp("lider", nodo)),
                              make_document(kvp("$expr", make_document(kvp("$lt", make_array("$expira", "$$NOW"))))))));

    // En un $set, cada expresión ve los valores ANTERIORES del documento: la época sube solo si
    // el líder cambia.
    mongocxx::pipeline actualizacion;
    actualizacion.append_stage(make_document(kvp(
        "$set",
        make_document(
            kvp("epoca", make_document(kvp("$cond", make_array(make_document(kvp("$eq", make_array("$lider", nodo))),
                                                                "$epoca",
                                                                make_document(kvp("$add", make_array("$epoca", int64_t{1}))))))),
            kvp("lider", nodo),
            kvp("expira", make_document(kvp("$add", make_array("$$NOW", int64_t{leaseSegundos} * 1000))))))));

    mongocxx::options::find_one_and_update opciones;
    opciones.return_document(mongocxx::options::return_document::k_after);
    opciones.write_concern(mayoria());
    auto resultado = coleccion.find_one_and_update(filtro.view(), actualizacion, opciones);
    if (!resultado) return std::nullopt;
    return desdeDocumento(resultado->view());
}

std::optional<EstadoLiderazgo> AlmacenLiderazgoMongo::leer() {
    auto cliente = pool_->acquire();
    auto resultado = (*cliente)[baseDatos_][kColeccion].find_one(make_document(kvp("_id", kIdDocumento)));
    if (!resultado) return std::nullopt;
    return desdeDocumento(resultado->view());
}

bool AlmacenLiderazgoMongo::cambiarAlDia(const std::string& lider, uint64_t epoca, const std::string& nodo,
                                         bool agregar) {
    auto cliente = pool_->acquire();
    auto coleccion = (*cliente)[baseDatos_][kColeccion];
    mongocxx::options::update opciones;
    opciones.write_concern(mayoria());
    auto filtro = make_document(kvp("_id", kIdDocumento), kvp("lider", lider), kvp("epoca", static_cast<int64_t>(epoca)));
    auto cambio = make_document(kvp(std::string(agregar ? "$addToSet" : "$pull"), make_document(kvp("al_dia", nodo))));
    auto resultado = coleccion.update_one(filtro.view(), cambio.view(), opciones);
    return resultado && resultado->matched_count() == 1;
}

void AlmacenLiderazgoMongo::borrarDocumento() {
    auto cliente = pool_->acquire();
    (*cliente)[baseDatos_][kColeccion].delete_one(make_document(kvp("_id", kIdDocumento)));
}

}  // namespace tecflix::usuarios

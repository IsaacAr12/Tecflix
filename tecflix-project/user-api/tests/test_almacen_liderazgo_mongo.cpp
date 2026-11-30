// Pruebas de AlmacenLiderazgoMongo (SPEC 17.2). Las que necesitan servidor se ejecutan solo si
// existe TECFLIX_URI_MONGO_PRUEBAS; en GitHub Actions se levanta MongoDB como servicio.
#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <mongocxx/client.hpp>
#include <mongocxx/instance.hpp>
#include <mongocxx/uri.hpp>
#include <thread>

#include "almacen_liderazgo_mongo.hpp"
#include "gestor_liderazgo.hpp"
#include "tecflix/configuracion.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;

namespace {

mongocxx::instance& instanciaMongo() {
    static mongocxx::instance instancia{};
    return instancia;
}

const char* uriPruebas() { return std::getenv("TECFLIX_URI_MONGO_PRUEBAS"); }

class AlmacenLiderazgoMongoTest : public ::testing::Test {
protected:
    std::string baseDatos = "tecflix_pruebas_liderazgo";
    std::unique_ptr<AlmacenLiderazgoMongo> almacen;

    void SetUp() override {
        if (uriPruebas() == nullptr) GTEST_SKIP() << "Defina TECFLIX_URI_MONGO_PRUEBAS para probar contra MongoDB";
        instanciaMongo();
        mongocxx::client cliente{mongocxx::uri{uriPruebas()}};
        cliente[baseDatos].drop();
        almacen = std::make_unique<AlmacenLiderazgoMongo>(uriPruebas(), baseDatos);
        almacen->asegurarDocumento({"A", "B"});
    }
};

}  // namespace

TEST(AlmacenLiderazgoMongoSinServidor, UriInvalida) {
    instanciaMongo();
    EXPECT_THROW(AlmacenLiderazgoMongo("esto-no-es-una-uri"), ErrorConfiguracion);
}

TEST(AlmacenLiderazgoMongoSinServidor, ServidorInalcanzableLanza) {
    instanciaMongo();
    AlmacenLiderazgoMongo almacen("mongodb://127.0.0.1:1/?serverSelectionTimeoutMS=100");
    EXPECT_THROW(almacen.renovar("A", 10000), std::exception);
    EXPECT_THROW(almacen.leer("A"), std::exception);
    EXPECT_THROW(almacen.asegurarDocumento({"A", "B"}), std::exception);
}

TEST_F(AlmacenLiderazgoMongoTest, ElDocumentoSeCreaUnaSolaVez) {
    almacen->asegurarDocumento({"X"});  // ya existe: no lo cambia
    const EstadoLiderazgo estado = almacen->leer("A");
    EXPECT_EQ(estado.lider, "");
    EXPECT_EQ(estado.epoca, 0);
    EXPECT_EQ(estado.alDia, (std::vector<std::string>{"A", "B"}));
    EXPECT_FALSE(estado.soyLider);
}

TEST_F(AlmacenLiderazgoMongoTest, TomarRenovarYVencerElLease) {
    const EstadoLiderazgo a = almacen->renovar("A", 10000);
    EXPECT_TRUE(a.soyLider);
    EXPECT_EQ(a.lider, "A");
    EXPECT_EQ(a.epoca, 1);

    // Con el lease vigente, B no puede tomarlo; A lo renueva sin cambiar la época.
    EXPECT_FALSE(almacen->renovar("B", 10000).soyLider);
    EXPECT_EQ(almacen->renovar("A", 10000).epoca, 1);

    // Un lease de 1 ms vence enseguida (la hora la pone MongoDB) y B lo toma con época nueva.
    almacen->renovar("A", 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const EstadoLiderazgo b = almacen->renovar("B", 10000);
    EXPECT_TRUE(b.soyLider);
    EXPECT_EQ(b.epoca, 2);
    EXPECT_TRUE(almacen->leer("B").soyLider);
}

TEST_F(AlmacenLiderazgoMongoTest, AlDiaCondicionadoAlLiderYLaEpoca) {
    almacen->renovar("A", 10000);
    EXPECT_FALSE(almacen->quitarDeAlDia("B", "A", 99));  // época equivocada
    EXPECT_FALSE(almacen->quitarDeAlDia("B", "B", 1));   // líder equivocado
    ASSERT_TRUE(almacen->quitarDeAlDia("B", "A", 1));
    EXPECT_EQ(almacen->leer("A").alDia, (std::vector<std::string>{"A"}));

    // Fuera de al_dia, B no puede ser líder aunque el lease venza.
    almacen->liberar("A", 1);
    EXPECT_FALSE(almacen->renovar("B", 10000).soyLider);

    ASSERT_TRUE(almacen->agregarAAlDia("B", "A", 1));
    ASSERT_TRUE(almacen->agregarAAlDia("B", "A", 1));  // idempotente
    EXPECT_EQ(almacen->leer("A").alDia, (std::vector<std::string>{"A", "B"}));
    EXPECT_FALSE(almacen->agregarAAlDia("B", "A", 7));
}

TEST_F(AlmacenLiderazgoMongoTest, LiberarDejaQueElParLoTomeYa) {
    almacen->renovar("A", 60000);
    almacen->liberar("B", 1);  // no es el líder: no hace nada
    EXPECT_FALSE(almacen->renovar("B", 10000).soyLider);
    almacen->liberar("A", 1);
    EXPECT_TRUE(almacen->renovar("B", 10000).soyLider);
}

TEST_F(AlmacenLiderazgoMongoTest, GestorRealContraMongo) {
    GestorLiderazgo::Opciones opciones;
    GestorLiderazgo a(*almacen, "A", "B", opciones);
    GestorLiderazgo b(*almacen, "B", "A", opciones);
    a.arrancar();
    b.arrancar();
    EXPECT_TRUE(a.puedeEscribir());
    EXPECT_FALSE(b.esPrimario());
    EXPECT_TRUE(b.estaAlDia("B"));
    a.detener();  // libera el lease
    b.renovar();
    EXPECT_TRUE(b.esPrimario());
    EXPECT_EQ(b.epoca(), 2);
}

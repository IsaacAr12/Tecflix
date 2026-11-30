// AlmacenLiderazgoMongo contra un MongoDB real (SPEC 17.8). Solo corre si existe
// TECFLIX_URI_MONGO_PRUEBAS; en GitHub Actions se levanta MongoDB como servicio.
#include <gtest/gtest.h>

#include <cstdlib>
#include <mongocxx/instance.hpp>
#include <thread>

#include "almacen_liderazgo_mongo.hpp"
#include "tecflix/configuracion.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;

namespace {

mongocxx::instance& instanciaMongo() {
    static mongocxx::instance instancia{};
    return instancia;
}

class AlmacenLiderazgoMongoTest : public ::testing::Test {
protected:
    std::unique_ptr<AlmacenLiderazgoMongo> almacen;

    void SetUp() override {
        const char* uri = std::getenv("TECFLIX_URI_MONGO_PRUEBAS");
        if (uri == nullptr || *uri == '\0') GTEST_SKIP() << "TECFLIX_URI_MONGO_PRUEBAS no está definida";
        instanciaMongo();
        almacen = std::make_unique<AlmacenLiderazgoMongo>(uri, "tecflix_pruebas_liderazgo");
        almacen->borrarDocumento();
    }
};

}  // namespace

TEST(AlmacenLiderazgoMongoUri, UriInvalida) {
    instanciaMongo();
    EXPECT_THROW(AlmacenLiderazgoMongo("esto-no-es-una-uri", "x"), ErrorConfiguracion);
}

TEST_F(AlmacenLiderazgoMongoTest, CreaElDocumentoUnaSolaVez) {
    EXPECT_FALSE(almacen->leer());
    almacen->asegurarDocumento({"A", "B"});
    almacen->asegurarDocumento({"X"});  // ya existe: no cambia
    const auto estado = almacen->leer();
    ASSERT_TRUE(estado);
    EXPECT_EQ(estado->lider, "");
    EXPECT_EQ(estado->epoca, 0u);
    EXPECT_EQ(estado->alDia, (std::vector<std::string>{"A", "B"}));
}

TEST_F(AlmacenLiderazgoMongoTest, RenovarTomaYConservaElLiderazgo) {
    almacen->asegurarDocumento({"A", "B"});
    auto estado = almacen->renovar("A", 10);
    ASSERT_TRUE(estado);
    EXPECT_EQ(estado->lider, "A");
    EXPECT_EQ(estado->epoca, 1u);
    // B no puede mientras el lease de A esté vigente.
    EXPECT_FALSE(almacen->renovar("B", 10));
    // A renueva sin cambiar la época.
    estado = almacen->renovar("A", 10);
    ASSERT_TRUE(estado);
    EXPECT_EQ(estado->epoca, 1u);
}

TEST_F(AlmacenLiderazgoMongoTest, AlVencerElLeaseLoTomaElOtroConEpocaNueva) {
    almacen->asegurarDocumento({"A", "B"});
    ASSERT_TRUE(almacen->renovar("A", 1));
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    const auto estado = almacen->renovar("B", 10);
    ASSERT_TRUE(estado);
    EXPECT_EQ(estado->lider, "B");
    EXPECT_EQ(estado->epoca, 2u);
    EXPECT_FALSE(almacen->renovar("A", 10));
}

TEST_F(AlmacenLiderazgoMongoTest, AlDiaEsCondicionalAlLiderYLaEpoca) {
    almacen->asegurarDocumento({"A", "B"});
    ASSERT_TRUE(almacen->renovar("A", 10));
    EXPECT_FALSE(almacen->cambiarAlDia("A", 7, "B", false));  // época equivocada
    EXPECT_FALSE(almacen->cambiarAlDia("B", 1, "B", false));  // no es el líder
    EXPECT_TRUE(almacen->cambiarAlDia("A", 1, "B", false));
    EXPECT_EQ(almacen->leer()->alDia, std::vector<std::string>{"A"});
    // Fuera de al_dia, B nunca puede ser líder.
    EXPECT_FALSE(almacen->renovar("B", 10));
    EXPECT_TRUE(almacen->cambiarAlDia("A", 1, "B", true));
    EXPECT_TRUE(almacen->cambiarAlDia("A", 1, "B", true));  // $addToSet no lo repite
    EXPECT_EQ(almacen->leer()->alDia, (std::vector<std::string>{"A", "B"}));
}

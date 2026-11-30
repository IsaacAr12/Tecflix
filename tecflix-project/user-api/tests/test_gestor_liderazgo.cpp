// Pruebas de GestorLiderazgo (SPEC 17.2) con un almacén en memoria y un reloj manual: adquirir,
// renovar, perder el lease, auto-fencing y cambio de época. Ninguna espera tiempo real.
#include <gtest/gtest.h>

#include <thread>
#include <vector>

#include "almacen_liderazgo_memoria.hpp"
#include "gestor_liderazgo.hpp"
#include "tecflix/configuracion.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;
using namespace tecflix::usuarios::pruebas;
using std::chrono::milliseconds;
using std::chrono::seconds;

namespace {

class GestorLiderazgoTest : public ::testing::Test {
protected:
    RelojManual reloj;
    AlmacenLiderazgoMemoria almacen{reloj};

    GestorLiderazgo::Opciones opciones() {
        GestorLiderazgo::Opciones opciones;
        opciones.lease = seconds(10);
        opciones.renovar = seconds(2);
        opciones.reloj = reloj.funcion();
        return opciones;
    }
};

}  // namespace

TEST_F(GestorLiderazgoTest, ValidaQueElLeaseSeaMayorQueDosRenovaciones) {
    GestorLiderazgo::Opciones malas = opciones();
    malas.lease = seconds(4);
    EXPECT_THROW(GestorLiderazgo(almacen, "A", "B", malas), ErrorConfiguracion);
    malas.renovar = milliseconds(0);
    EXPECT_THROW(GestorLiderazgo(almacen, "A", "B", malas), ErrorConfiguracion);
}

TEST_F(GestorLiderazgoTest, ElPrimeroQueRenuevaEsPrimarioYElOtroReplica) {
    GestorLiderazgo a(almacen, "A", "B", opciones());
    GestorLiderazgo b(almacen, "B", "A", opciones());
    a.arrancar();
    b.arrancar();

    EXPECT_TRUE(a.esPrimario());
    EXPECT_EQ(a.rol(), "primario");
    EXPECT_EQ(a.epoca(), 1);
    EXPECT_FALSE(b.esPrimario());
    EXPECT_EQ(b.rol(), "replica");
    EXPECT_TRUE(a.puedeEscribir());
    EXPECT_FALSE(b.puedeEscribir());
    EXPECT_TRUE(a.estaAlDia("B"));
    EXPECT_EQ(a.nodo(), "A");
    EXPECT_EQ(a.par(), "B");
}

TEST_F(GestorLiderazgoTest, RenovarMantieneLaEpocaYElOtroTomaElLeaseCuandoVence) {
    GestorLiderazgo a(almacen, "A", "B", opciones());
    GestorLiderazgo b(almacen, "B", "A", opciones());
    a.arrancar();
    b.arrancar();

    reloj.avanzar(seconds(2));
    a.renovar();
    EXPECT_EQ(a.epoca(), 1);
    EXPECT_TRUE(a.esPrimario());

    // A deja de renovar (se cayó). Antes de vencer, B no puede tomarlo.
    reloj.avanzar(seconds(9));
    b.renovar();
    EXPECT_FALSE(b.esPrimario());
    reloj.avanzar(seconds(2));
    b.renovar();
    EXPECT_TRUE(b.esPrimario());
    EXPECT_EQ(b.epoca(), 2);  // la época es el fencing token

    // A vuelve: ya no es líder y lo sabe en su primera renovación.
    a.renovar();
    EXPECT_FALSE(a.esPrimario());
    EXPECT_EQ(a.epoca(), 2);
}

TEST_F(GestorLiderazgoTest, AutoFencingAntesDeQueVenzaElLease) {
    GestorLiderazgo a(almacen, "A", "B", opciones());
    std::vector<bool> cambios;
    a.alCambiarRol([&cambios](bool primario) { cambios.push_back(primario); });
    a.arrancar();
    ASSERT_TRUE(a.esPrimario());

    // MongoDB deja de responder: el primario sigue mientras su última renovación exitosa empezó
    // hace menos de lease - 2 x renovar = 6 s.
    almacen.simularCaida(true);
    reloj.avanzar(seconds(5));
    a.renovar();
    EXPECT_TRUE(a.puedeEscribir());
    reloj.avanzar(seconds(1));
    EXPECT_FALSE(a.puedeEscribir());
    EXPECT_FALSE(a.esPrimario());
    EXPECT_EQ(cambios, (std::vector<bool>{true, false}));
}

TEST_F(GestorLiderazgoTest, SinMongoLaRenovacionBajaAlPrimarioVencido) {
    GestorLiderazgo a(almacen, "A", "B", opciones());
    a.arrancar();
    almacen.simularCaida(true);
    reloj.avanzar(seconds(7));
    a.renovar();  // falla y comprueba el fencing
    EXPECT_FALSE(a.esPrimario());
}

TEST_F(GestorLiderazgoTest, ArrancarSinMongoNoLanza) {
    almacen.simularCaida(true);
    GestorLiderazgo a(almacen, "A", "B", opciones());
    EXPECT_NO_THROW(a.arrancar());
    EXPECT_FALSE(a.esPrimario());
    EXPECT_FALSE(a.quitarDeAlDia("B"));
    EXPECT_NO_THROW(a.refrescar());
}

TEST_F(GestorLiderazgoTest, SoloUnNodoAlDiaPuedeSerLider) {
    GestorLiderazgo a(almacen, "A", "B", opciones());
    GestorLiderazgo b(almacen, "B", "A", opciones());
    a.arrancar();
    b.arrancar();
    ASSERT_TRUE(a.quitarDeAlDia("B"));
    EXPECT_FALSE(a.estaAlDia("B"));

    // A cae; aunque su lease venza, B no puede tomarlo porque no tiene todas las escrituras.
    reloj.avanzar(seconds(11));
    b.renovar();
    EXPECT_FALSE(b.esPrimario());

    // A vuelve, sigue en al_dia y renueva su liderazgo con la misma época.
    a.renovar();
    EXPECT_TRUE(a.esPrimario());
    EXPECT_EQ(a.epoca(), 1);
    ASSERT_TRUE(a.agregarAAlDia("B"));
    EXPECT_TRUE(a.estaAlDia("B"));
    b.refrescar();
    EXPECT_TRUE(b.estaAlDia("B"));
}

TEST_F(GestorLiderazgoTest, LaReplicaNoPuedeCambiarAlDia) {
    GestorLiderazgo a(almacen, "A", "B", opciones());
    GestorLiderazgo b(almacen, "B", "A", opciones());
    a.arrancar();
    b.arrancar();
    EXPECT_FALSE(b.quitarDeAlDia("A"));
    EXPECT_FALSE(b.agregarAAlDia("A"));
    EXPECT_TRUE(almacen.estado().estaAlDia("A"));
}

TEST_F(GestorLiderazgoTest, UnPrimarioViejoNoModificaElDocumentoDelNuevo) {
    GestorLiderazgo a(almacen, "A", "B", opciones());
    GestorLiderazgo b(almacen, "B", "A", opciones());
    a.arrancar();
    b.arrancar();
    reloj.avanzar(seconds(11));
    b.renovar();
    ASSERT_TRUE(b.esPrimario());
    // A todavía cree ser primario (no renovó): su cambio está condicionado a su época, que es vieja.
    ASSERT_TRUE(a.esPrimario());
    EXPECT_FALSE(a.quitarDeAlDia("B"));
    EXPECT_TRUE(almacen.estado().estaAlDia("B"));
}

TEST_F(GestorLiderazgoTest, MismoLiderConOtraEpocaEsUnMandatoNuevo) {
    GestorLiderazgo a(almacen, "A", "B", opciones());
    GestorLiderazgo b(almacen, "B", "A", opciones());
    std::vector<bool> cambios;
    a.alCambiarRol([&cambios](bool primario) { cambios.push_back(primario); });
    a.arrancar();
    b.arrancar();
    // El hilo de A estuvo bloqueado: B tomó el liderazgo y lo perdió sin que A se enterara.
    reloj.avanzar(seconds(11));
    b.renovar();
    reloj.avanzar(seconds(11));
    a.renovar();
    EXPECT_TRUE(a.esPrimario());
    EXPECT_EQ(a.epoca(), 3);
    EXPECT_EQ(cambios, (std::vector<bool>{true, false, true}));
}

TEST_F(GestorLiderazgoTest, RenunciarYLiberarAlDetener) {
    GestorLiderazgo a(almacen, "A", "B", opciones());
    GestorLiderazgo b(almacen, "B", "A", opciones());
    a.arrancar();
    b.arrancar();
    a.renunciar();
    EXPECT_FALSE(a.esPrimario());
    a.renovar();  // sigue siendo el líder en el almacén: lo recupera en la siguiente renovación
    EXPECT_TRUE(a.esPrimario());

    // Al detener, el primario libera el lease y el par lo toma sin esperar a que venza.
    a.detener();
    EXPECT_FALSE(a.esPrimario());
    EXPECT_EQ(almacen.liberaciones, 1);
    b.renovar();
    EXPECT_TRUE(b.esPrimario());
}

TEST_F(GestorLiderazgoTest, ElHiloRenuevaPeriodicamente) {
    GestorLiderazgo::Opciones rapidas = opciones();
    rapidas.renovar = milliseconds(5);
    rapidas.lease = milliseconds(100);
    GestorLiderazgo a(almacen, "A", "B", rapidas);
    a.iniciar();
    a.iniciar();  // una segunda llamada no crea otro hilo
    for (int i = 0; i < 200 && almacen.renovaciones < 3; ++i) std::this_thread::sleep_for(milliseconds(5));
    a.detener();
    EXPECT_GE(almacen.renovaciones, 3);
}

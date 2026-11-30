#include <gtest/gtest.h>

#include <thread>
#include <vector>

#include "almacen_liderazgo_en_memoria.hpp"
#include "gestor_liderazgo.hpp"

using namespace tecflix::usuarios;
using namespace tecflix::usuarios::pruebas;
using namespace std::chrono_literals;

namespace {

GestorLiderazgo::Opciones opciones(const std::string& nodo, const std::string& par, RelojManual& reloj) {
    GestorLiderazgo::Opciones o;
    o.nodo = nodo;
    o.par = par;
    o.reloj = reloj.funcion();
    return o;
}

class GestorLiderazgoTest : public ::testing::Test {
protected:
    AlmacenLiderazgoEnMemoria almacen;
    RelojManual reloj;
    GestorLiderazgo a{almacen, opciones("A", "B", reloj)};
    GestorLiderazgo b{almacen, opciones("B", "A", reloj)};
    std::vector<std::pair<bool, uint64_t>> cambiosA;

    void SetUp() override {
        a.alCambiarRol([this](bool primario, uint64_t epoca) { cambiosA.emplace_back(primario, epoca); });
    }
};

}  // namespace

TEST(GestorLiderazgoOpciones, ValidaLasOpciones) {
    AlmacenLiderazgoEnMemoria almacen;
    RelojManual reloj;
    EXPECT_THROW(GestorLiderazgo(almacen, opciones("", "B", reloj)), std::invalid_argument);
    EXPECT_THROW(GestorLiderazgo(almacen, opciones("A", "A", reloj)), std::invalid_argument);
    auto o = opciones("A", "B", reloj);
    o.lease = 4s;  // no es mayor que 2 × 2 s
    EXPECT_THROW(GestorLiderazgo(almacen, o), std::invalid_argument);
    o.renovar = 0s;
    EXPECT_THROW(GestorLiderazgo(almacen, o), std::invalid_argument);
}

TEST_F(GestorLiderazgoTest, ElPrimeroEnRenovarTomaElLiderazgo) {
    EXPECT_FALSE(a.esPrimario());
    a.renovarAhora();
    EXPECT_TRUE(a.esPrimario());
    EXPECT_TRUE(a.puedeEscribir());
    EXPECT_EQ(a.epoca(), 1u);
    EXPECT_TRUE(a.parAlDia());
    ASSERT_EQ(cambiosA.size(), 1u);
    EXPECT_EQ(cambiosA[0], std::make_pair(true, uint64_t{1}));
    EXPECT_EQ(almacen.documento().lider, "A");

    b.renovarAhora();  // el lease de A está vigente
    EXPECT_FALSE(b.esPrimario());
    EXPECT_FALSE(b.puedeEscribir());
    EXPECT_EQ(b.epoca(), 1u);  // la aprende del documento

    a.renovarAhora();  // renovar no cambia la época ni avisa de nuevo
    EXPECT_EQ(a.epoca(), 1u);
    EXPECT_EQ(cambiosA.size(), 1u);
}

TEST_F(GestorLiderazgoTest, SiElLeaseVenceElParLoTomaConLaEpocaSiguiente) {
    a.renovarAhora();
    almacen.vencerLease();
    b.renovarAhora();
    EXPECT_TRUE(b.esPrimario());
    EXPECT_EQ(b.epoca(), 2u);

    a.renovarAhora();  // A descubre que ya no es el líder
    EXPECT_FALSE(a.esPrimario());
    EXPECT_EQ(a.epoca(), 2u);
    ASSERT_EQ(cambiosA.size(), 2u);
    EXPECT_FALSE(cambiosA[1].first);
}

TEST_F(GestorLiderazgoTest, AutoFencingSinRenovarDuranteSeisSegundos) {
    a.renovarAhora();
    reloj.avanzar(5999ms);
    EXPECT_TRUE(a.puedeEscribir());
    reloj.avanzar(1ms);
    EXPECT_FALSE(a.puedeEscribir());
    EXPECT_FALSE(a.esPrimario());
    ASSERT_EQ(cambiosA.size(), 2u);
    EXPECT_FALSE(cambiosA[1].first);
    EXPECT_FALSE(a.puedeEscribir());  // no avisa dos veces
    EXPECT_EQ(cambiosA.size(), 2u);
}

TEST_F(GestorLiderazgoTest, SinMongoDBElPrimarioDejaDeSerloAlVencerSuPlazo) {
    a.renovarAhora();
    almacen.caido = true;
    reloj.avanzar(2s);
    a.renovarAhora();  // falla, pero el lease todavía es válido
    EXPECT_TRUE(a.esPrimario());
    reloj.avanzar(4s);
    a.renovarAhora();
    EXPECT_FALSE(a.esPrimario());
    almacen.caido = false;
    a.renovarAhora();  // MongoDB vuelve y el lease sigue siendo de A: lo recupera
    EXPECT_TRUE(a.esPrimario());
    EXPECT_EQ(a.epoca(), 1u);
}

TEST_F(GestorLiderazgoTest, SiNoSePuedeCrearElDocumentoReintentaDespues) {
    almacen.caido = true;
    a.renovarAhora();
    EXPECT_FALSE(a.esPrimario());
    almacen.caido = false;
    a.renovarAhora();
    EXPECT_TRUE(a.esPrimario());
}

TEST_F(GestorLiderazgoTest, UnNodoFueraDeAlDiaNoPuedeSerLider) {
    a.renovarAhora();
    ASSERT_TRUE(a.quitarParDeAlDia());
    EXPECT_FALSE(a.parAlDia());
    EXPECT_EQ(almacen.documento().alDia, std::vector<std::string>{"A"});
    EXPECT_TRUE(a.quitarParDeAlDia());  // ya no estaba: no hace nada
    almacen.vencerLease();
    b.renovarAhora();
    EXPECT_FALSE(b.esPrimario());

    a.renovarAhora();
    ASSERT_TRUE(a.agregarParAAlDia());
    EXPECT_TRUE(a.parAlDia());
    almacen.vencerLease();
    b.renovarAhora();
    EXPECT_TRUE(b.esPrimario());
}

TEST_F(GestorLiderazgoTest, SiNoPuedeActualizarAlDiaSeDeclaraReplica) {
    a.renovarAhora();
    almacen.caido = true;
    EXPECT_FALSE(a.quitarParDeAlDia());
    EXPECT_FALSE(a.esPrimario());
    EXPECT_FALSE(a.agregarParAAlDia());  // una réplica no cambia al_dia
}

TEST_F(GestorLiderazgoTest, UnPrimarioViejoNoModificaElDocumentoDelNuevo) {
    a.renovarAhora();
    almacen.vencerLease();
    b.renovarAhora();
    // A todavía cree que es primario (no renovó): su cambio es condicional a su época.
    EXPECT_FALSE(a.quitarParDeAlDia());
    EXPECT_FALSE(a.esPrimario());
    EXPECT_TRUE(almacen.documento().estaAlDia("B"));
}

TEST_F(GestorLiderazgoTest, DeclararReplicaAvisaUnaSolaVez) {
    a.declararReplica("no era primario");
    EXPECT_TRUE(cambiosA.empty());
    a.renovarAhora();
    a.declararReplica("prueba");
    a.declararReplica("prueba");
    EXPECT_EQ(cambiosA.size(), 2u);
}

TEST_F(GestorLiderazgoTest, PausadoNoTomaElLiderazgo) {
    a.pausarToma(true);
    a.renovarAhora();
    EXPECT_FALSE(a.esPrimario());
    a.pausarToma(false);
    a.renovarAhora();
    EXPECT_TRUE(a.esPrimario());
}

TEST(GestorLiderazgoHilo, ElHiloRenuevaYEjecutaLaTareaPrevia) {
    AlmacenLiderazgoEnMemoria almacen;
    GestorLiderazgo::Opciones o;
    o.nodo = "A";
    o.par = "B";
    o.lease = 3s;
    o.renovar = 1s;
    GestorLiderazgo gestor(almacen, o);
    std::atomic<int> tareas{0};
    gestor.antesDeRenovar([&tareas] {
        ++tareas;
        if (tareas == 1) throw std::runtime_error("falla la primera vez");
    });
    gestor.iniciar();
    gestor.iniciar();  // la segunda llamada no crea otro hilo
    for (int i = 0; i < 200 && !gestor.esPrimario(); ++i) std::this_thread::sleep_for(10ms);
    EXPECT_TRUE(gestor.esPrimario());
    EXPECT_GE(tareas.load(), 1);
    gestor.detener();
    gestor.detener();
}

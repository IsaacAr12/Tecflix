// Pruebas del Reconciliador (SPEC 19.4) con Metadata, Usuarios y el par simulados: cada uno de
// los cuatro pasos, su idempotencia y los latidos.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <fstream>
#include <future>
#include <thread>

#include "mocks_streaming.hpp"
#include "reconciliador.hpp"

using namespace tecflix;
using namespace tecflix::streaming;
using nlohmann::json;
using ::testing::_;
using ::testing::Invoke;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::StrictMock;
using ::testing::Throw;
namespace fs = std::filesystem;

namespace {

const std::string kId = "656f1a2b3c4d5e6f7a8b9c0d";
const std::string kOtro = "aaaaaaaaaaaaaaaaaaaaaaaa";

MATCHER_P2(TieneCampo, campo, valor, "") { return arg.contains(campo) && arg.at(campo) == valor; }

void envejecer(const fs::path& ruta, std::chrono::minutes cuanto) {
    fs::last_write_time(ruta, fs::file_time_type::clock::now() - cuanto);
}

class ReconciliadorTest : public ::testing::Test {
protected:
    CarpetaTemporal carpeta{"reconciliador"};
    GestorAlmacenamiento almacenamiento{carpeta.ruta()};
    StrictMock<MockClienteMetadata> metadata;
    StrictMock<MockClienteUsuarios> usuarios;
    NiceMock<MockClienteParStreaming> par;
    NiceMock<MockTranscodificador> transcodificador;
    PoolTranscodificacion pool{1};
    ServicioStreaming servicio{almacenamiento, usuarios, metadata, transcodificador, pool, 1000};
    ReplicadorPaquetes replicador{almacenamiento, par, metadata, "B"};
    Reconciliador reconciliador{almacenamiento, metadata, usuarios, replicador, servicio, "B"};

    void TearDown() override { pool.esperarVacia(); }

    void carpetaDeVideo(const std::string& id, std::chrono::minutes edad) {
        fs::create_directories(carpeta.ruta() / id);
        escribirPaqueteFalso({}, carpeta.ruta() / id);
        envejecer(carpeta.ruta() / id, edad);
    }
};

}  // namespace

TEST_F(ReconciliadorTest, CopiaLosVideosListosQueFaltanEnEsteNodo) {
    EXPECT_CALL(metadata, listarInternos("listo", "B", 0, 1))
        .WillOnce(Return(std::vector<InfoVideo>{infoVideo(kId, 7, "listo"), infoVideo(kOtro, 7, "listo")}));
    ON_CALL(par, listarPaquete(kId)).WillByDefault(Return(std::vector<ArchivoPaquete>{{"manifest.mpd", 3}}));
    ON_CALL(par, descargar(kId, "manifest.mpd", _))
        .WillByDefault(Invoke([](const std::string&, const std::string&, const fs::path& destino) {
            std::ofstream(destino) << "abc";
            return true;
        }));
    EXPECT_CALL(metadata, actualizarProcesamiento(kId, TieneCampo("agregar_nodo", "B")));
    EXPECT_EQ(reconciliador.copiarFaltantes(), 1u);  // el otro no está en el par todavía
    EXPECT_TRUE(almacenamiento.paqueteCompleto(kId));
}

TEST_F(ReconciliadorTest, RecorreTodasLasPaginas) {
    std::vector<InfoVideo> llena(100, infoVideo("bbbbbbbbbbbbbbbbbbbbbbbb", 7, "listo"));
    EXPECT_CALL(metadata, listarInternos("listo", "B", 0, 1)).WillOnce(Return(llena));
    EXPECT_CALL(metadata, listarInternos("listo", "B", 0, 2)).WillOnce(Return(std::vector<InfoVideo>{}));
    EXPECT_EQ(reconciliador.copiarFaltantes(), 0u);
}

TEST_F(ReconciliadorTest, BorraCarpetasHuerfanasViejas) {
    carpetaDeVideo(kId, std::chrono::minutes(20));      // vieja y sin registro: se borra
    carpetaDeVideo(kOtro, std::chrono::minutes(20));    // vieja pero existe en Metadata: se queda
    carpetaDeVideo("cccccccccccccccccccccccc", std::chrono::minutes(1));  // reciente: ni se consulta
    EXPECT_CALL(metadata, obtenerInterno(kId)).WillOnce(Return(std::nullopt));
    EXPECT_CALL(metadata, obtenerInterno(kOtro)).WillOnce(Return(infoVideo(kOtro, 7, "listo")));
    EXPECT_EQ(reconciliador.borrarHuerfanos(), 1u);
    EXPECT_FALSE(fs::exists(carpeta.ruta() / kId));
    EXPECT_TRUE(fs::exists(carpeta.ruta() / kOtro));

    // Con Metadata caído no se borra nada.
    carpetaDeVideo(kId, std::chrono::minutes(20));
    EXPECT_CALL(metadata, obtenerInterno(_)).WillRepeatedly(Throw(ErrorApi(TipoError::ServicioNoDisponible, "caído")));
    EXPECT_EQ(reconciliador.borrarHuerfanos(), 0u);
    EXPECT_TRUE(fs::exists(carpeta.ruta() / kId));
}

TEST_F(ReconciliadorTest, CierraTranscodificacionesInterrumpidasYLiberaLaCuotaUnaVez) {
    carpetaDeVideo(kId, std::chrono::minutes(1));
    EXPECT_CALL(metadata, listarInternos("procesando", "", 300, 1))
        .WillRepeatedly(Return(std::vector<InfoVideo>{infoVideo(kId, 7, "procesando", 500), infoVideo(kOtro, 8, "procesando", 9)}));
    // kOtro ya lo cerró la otra instancia (409): no se libera nada.
    EXPECT_CALL(metadata, marcarInterrumpido(kId, Reconciliador::kMensajeInterrumpido, 300))
        .WillOnce(Return(true))
        .WillOnce(Return(false));
    EXPECT_CALL(metadata, marcarInterrumpido(kOtro, _, 300)).WillRepeatedly(Return(false));
    EXPECT_CALL(usuarios, registrarUsoConId(7, -500, "interrumpido-" + kId))
        .WillOnce(Throw(ErrorApi(TipoError::ServicioNoDisponible, "usuarios caído")));  // solo se registra
    EXPECT_EQ(reconciliador.cerrarInterrumpidos(), 1u);
    EXPECT_FALSE(fs::exists(carpeta.ruta() / kId));
    EXPECT_EQ(reconciliador.cerrarInterrumpidos(), 0u);  // idempotente

    EXPECT_CALL(metadata, listarInternos("procesando", "", 300, 1))
        .WillOnce(Throw(ErrorApi(TipoError::ServicioNoDisponible, "caído")));
    EXPECT_EQ(reconciliador.cerrarInterrumpidos(), 0u);
}

TEST_F(ReconciliadorTest, LasTranscodificacionesDeEsteNodoTienenLatidoYNoSeTocan) {
    // Una transcodificación queda bloqueada hasta que la prueba la suelte.
    std::promise<void> soltar;
    std::shared_future<void> soltada = soltar.get_future().share();
    EXPECT_CALL(usuarios, obtenerCuota(7)).WillOnce(Return(cuotaLibre(5000)));
    EXPECT_CALL(usuarios, registrarUso(7, 3));
    EXPECT_CALL(usuarios, obtenerNombre(7)).WillOnce(Return("isaac"));
    EXPECT_CALL(metadata, crear(_)).WillOnce(Return(kId));
    ON_CALL(transcodificador, transcodificar(_, _)).WillByDefault(Invoke([soltada](const fs::path& o, const fs::path& c) {
        soltada.wait();
        return escribirPaqueteFalso(o, c);
    }));
    auto subida = servicio.iniciarSubida(7, 100);
    subida->iniciarArchivo("v.mp4");
    subida->escribir("abc", 3);
    DatosSubida datos;
    datos.titulo = "t";
    servicio.completarSubida(7, *subida, datos);

    EXPECT_CALL(metadata, actualizarProcesamiento(kId, ::testing::AllOf(TieneCampo("latido", true),
                                                                       TieneCampo("nodo_procesando", "B"))))
        .WillOnce(Return())
        .WillOnce(Throw(ErrorApi(TipoError::ServicioNoDisponible, "caído")));
    EXPECT_EQ(reconciliador.enviarLatidos(), 1u);
    EXPECT_EQ(reconciliador.enviarLatidos(), 0u);

    // Aunque Metadata lo liste como interrumpido (latido viejo), este nodo sabe que sigue vivo.
    EXPECT_CALL(metadata, listarInternos("procesando", "", 300, 1))
        .WillOnce(Return(std::vector<InfoVideo>{infoVideo(kId, 7, "procesando", 3)}));
    EXPECT_EQ(reconciliador.cerrarInterrumpidos(), 0u);
    // Y su carpeta (sin registro todavía visible) no se trata como huérfana.
    envejecer(carpeta.ruta() / kId, std::chrono::minutes(20));
    EXPECT_EQ(reconciliador.borrarHuerfanos(), 0u);

    EXPECT_CALL(metadata, actualizarProcesamiento(kId, TieneCampo("estado", "listo")));
    soltar.set_value();
    pool.esperarVacia();
}

TEST_F(ReconciliadorTest, ElHiloReconciliaAlArrancarYSeDetiene) {
    Reconciliador::Opciones rapidas;
    rapidas.periodo = std::chrono::milliseconds(20);
    rapidas.periodoLatido = std::chrono::milliseconds(10);
    Reconciliador conHilo(almacenamiento, metadata, usuarios, replicador, servicio, "B", rapidas);
    std::atomic<int> vueltas{0};
    EXPECT_CALL(metadata, listarInternos("listo", "B", 0, 1)).WillRepeatedly(Invoke([&vueltas](auto&&...) {
        ++vueltas;
        return std::vector<InfoVideo>{};
    }));
    EXPECT_CALL(metadata, listarInternos("procesando", "", 300, 1)).WillRepeatedly(Return(std::vector<InfoVideo>{}));
    std::ofstream(carpeta.ruta() / ".subidas" / "vieja.part") << "x";
    envejecer(carpeta.ruta() / ".subidas" / "vieja.part", std::chrono::minutes(90));

    conHilo.iniciar();
    conHilo.iniciar();  // no crea otro hilo
    for (int i = 0; i < 400 && vueltas < 2; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    conHilo.detener();
    EXPECT_GE(vueltas, 2);
    EXPECT_FALSE(fs::exists(carpeta.ruta() / ".subidas" / "vieja.part"));
}

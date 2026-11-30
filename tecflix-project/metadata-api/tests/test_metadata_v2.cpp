// V2.0 del API de Metadata (SPEC 18): nodos con el paquete, latido de la transcodificación,
// PATCH condicional de la reconciliación y listado interno.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "controlador_metadata.hpp"
#include "mock_repositorio_metadata.hpp"
#include "servicio_metadata.hpp"
#include "servidor_en_segundo_plano.hpp"
#include "tecflix/errores.hpp"

using namespace tecflix;
using namespace tecflix::metadata;
using nlohmann::json;
using ::testing::_;
using ::testing::DoAll;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::StrictMock;

namespace {

const std::string kId = "656f1a2b3c4d5e6f7a8b9c0d";
const char* kToken = "token-v2";

TipoError tipoDe(const std::function<void()>& accion) {
    try {
        accion();
    } catch (const ErrorApi& e) {
        return e.tipo();
    }
    ADD_FAILURE() << "se esperaba ErrorApi";
    return TipoError::ErrorInterno;
}

class MetadataV2Test : public ::testing::Test {
protected:
    StrictMock<MockRepositorioMetadata> repositorio;
    ServicioMetadata servicio{repositorio};
};

}  // namespace

TEST_F(MetadataV2Test, ListoYAgregarNodoEnElMismoPatch) {
    EXPECT_CALL(repositorio, obtenerPorId(kId))
        .WillOnce(Return(videoDePrueba(7, Visibilidad::Publico, EstadoVideo::Procesando)));
    EXPECT_CALL(repositorio, actualizarProcesamiento(_)).WillOnce(Return(true));
    EXPECT_CALL(repositorio, cambiarNodo(kId, "A", true)).WillOnce(Return(true));
    const VideoMetadata video =
        servicio.actualizarProcesamiento(kId, {{"estado", "listo"}, {"ruta_manifest", "x/manifest.mpd"}, {"agregar_nodo", "A"}});
    EXPECT_EQ(video.estado, EstadoVideo::Listo);
    EXPECT_EQ(video.nodos, std::vector<std::string>{"A"});
}

TEST_F(MetadataV2Test, SoloNodosOLatidoSinEstado) {
    VideoMetadata listo = videoDePrueba(7, Visibilidad::Publico, EstadoVideo::Listo);
    listo.nodos = {"A", "B"};
    EXPECT_CALL(repositorio, obtenerPorId(kId)).WillRepeatedly(Return(listo));
    EXPECT_CALL(repositorio, cambiarNodo(kId, "B", true)).WillOnce(Return(true));
    EXPECT_EQ(servicio.actualizarProcesamiento(kId, {{"agregar_nodo", "B"}}).nodos.size(), 2u);  // no lo repite
    EXPECT_CALL(repositorio, cambiarNodo(kId, "B", false)).WillOnce(Return(true));
    EXPECT_EQ(servicio.actualizarProcesamiento(kId, {{"quitar_nodo", "B"}}).nodos, std::vector<std::string>{"A"});
    EXPECT_CALL(repositorio, registrarLatido(kId, "")).WillOnce(Return(true));
    EXPECT_GT(servicio.actualizarProcesamiento(kId, {{"latido", true}}).latidoProcesamientoMs, 0);
    EXPECT_CALL(repositorio, registrarLatido(kId, "B")).WillOnce(Return(true));
    EXPECT_EQ(servicio.actualizarProcesamiento(kId, {{"nodo_procesando", "B"}, {"latido", true}}).nodoProcesando, "B");
}

TEST_F(MetadataV2Test, ValidaLosCamposNuevos) {
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, json::object()); }), TipoError::DatosInvalidos);
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"latido", false}}); }), TipoError::DatosInvalidos);
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"agregar_nodo", ""}}); }), TipoError::DatosInvalidos);
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"agregar_nodo", 3}}); }), TipoError::DatosInvalidos);
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"quitar_nodo", std::string(30, 'x')}}); }),
              TipoError::DatosInvalidos);
    // Los campos del resultado de la transcodificación necesitan estado.
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"latido", true}, {"tamano_bytes", 3}}); }),
              TipoError::DatosInvalidos);
    // latido_antes solo con estado = error y sin otras operaciones.
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"latido_antes", 5}}); }), TipoError::DatosInvalidos);
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"estado", "listo"}, {"latido_antes", 5}}); }),
              TipoError::DatosInvalidos);
    EXPECT_EQ(tipoDe([&] {
                  servicio.actualizarProcesamiento(kId, {{"estado", "error"}, {"latido_antes", 5}, {"latido", true}});
              }),
              TipoError::DatosInvalidos);
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"estado", "error"}, {"latido_antes", "x"}}); }),
              TipoError::DatosInvalidos);
}

TEST_F(MetadataV2Test, NodoInexistenteEs404) {
    VideoMetadata listo = videoDePrueba(7, Visibilidad::Publico, EstadoVideo::Listo);
    EXPECT_CALL(repositorio, obtenerPorId(kId)).WillRepeatedly(Return(listo));
    EXPECT_CALL(repositorio, cambiarNodo(_, _, _)).WillRepeatedly(Return(false));
    EXPECT_CALL(repositorio, registrarLatido(_, _)).WillOnce(Return(false));
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"agregar_nodo", "A"}}); }), TipoError::NoEncontrado);
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"quitar_nodo", "A"}}); }), TipoError::NoEncontrado);
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"latido", true}}); }), TipoError::NoEncontrado);
}

TEST_F(MetadataV2Test, PatchCondicionalDeLaReconciliacion) {
    VideoMetadata conError = videoDePrueba(7, Visibilidad::Publico, EstadoVideo::Error);
    EXPECT_CALL(repositorio, marcarInterrumpido(kId, 1000, "se detuvo")).WillOnce(Return(true)).WillOnce(Return(false));
    EXPECT_CALL(repositorio, obtenerPorId(kId)).WillOnce(Return(conError)).WillOnce(Return(conError));
    EXPECT_EQ(servicio.actualizarProcesamiento(kId, {{"estado", "error"}, {"mensaje_error", "se detuvo"}, {"latido_antes", 1000}})
                  .estado,
              EstadoVideo::Error);
    // La segunda instancia que lo intenta recibe 409 y no libera la cuota otra vez.
    EXPECT_EQ(tipoDe([&] {
                  servicio.actualizarProcesamiento(kId,
                                                   {{"estado", "error"}, {"mensaje_error", "se detuvo"}, {"latido_antes", 1000}});
              }),
              TipoError::Conflicto);
}

TEST_F(MetadataV2Test, PatchCondicionalDeUnVideoQueNoExiste) {
    EXPECT_CALL(repositorio, marcarInterrumpido(_, _, _)).WillOnce(Return(false)).WillOnce(Return(true));
    EXPECT_CALL(repositorio, obtenerPorId(kId)).WillOnce(Return(std::nullopt)).WillOnce(Return(std::nullopt));
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"estado", "error"}, {"latido_antes", 1}}); }),
              TipoError::NoEncontrado);
    // Se borró justo después de marcarlo.
    EXPECT_EQ(tipoDe([&] { servicio.actualizarProcesamiento(kId, {{"estado", "error"}, {"latido_antes", 1}}); }),
              TipoError::NoEncontrado);
}

TEST_F(MetadataV2Test, CrearConNodoProcesandoRegistraElPrimerLatido) {
    VideoMetadata guardado;
    EXPECT_CALL(repositorio, crear(_)).WillOnce(DoAll(SaveArg<0>(&guardado), Return(kId)));
    servicio.crear({{"titulo", "t"}, {"autor_id", 7}, {"autor_nombre", "n"}, {"tamano_original_bytes", 10},
                    {"nodo_procesando", "B"}});
    EXPECT_EQ(guardado.nodoProcesando, "B");
    EXPECT_EQ(guardado.latidoProcesamientoMs, guardado.fechaCargaMs);
}

TEST_F(MetadataV2Test, ListadoInternoValidaYDelegaAlRepositorio) {
    FiltroInterno filtro;
    filtro.faltaNodo = "B";
    EXPECT_CALL(repositorio, listarInternos(_)).WillOnce(Return(std::vector<VideoMetadata>{}));
    EXPECT_TRUE(servicio.listarInternos(filtro).empty());
    filtro.pagina = 0;
    EXPECT_EQ(tipoDe([&] { servicio.listarInternos(filtro); }), TipoError::DatosInvalidos);
    filtro.pagina = 1;
    filtro.limite = 51;
    EXPECT_EQ(tipoDe([&] { servicio.listarInternos(filtro); }), TipoError::DatosInvalidos);
    filtro.limite = 10;
    filtro.faltaNodo = std::string(30, 'x');
    EXPECT_EQ(tipoDe([&] { servicio.listarInternos(filtro); }), TipoError::DatosInvalidos);
}

TEST(VideoMetadataV2, LosCamposInternosNoSonPublicos) {
    VideoMetadata video = videoDePrueba(7, Visibilidad::Publico, EstadoVideo::Listo);
    video.nodos = {"A"};
    video.nodoProcesando = "A";
    EXPECT_FALSE(video.aJson().contains("nodos"));
    const json interno = video.aJsonInterno();
    EXPECT_EQ(interno["nodos"], json::array({"A"}));
    EXPECT_TRUE(interno["latido_procesamiento"].is_null());
    video.latidoProcesamientoMs = 1700000000000;
    EXPECT_EQ(video.aJsonInterno()["latido_procesamiento"], "2023-11-14T22:13:20Z");
}

// --- Controlador ------------------------------------------------------------------------

namespace {

class ControladorMetadataV2Test : public ::testing::Test {
protected:
    NiceMock<MockRepositorioMetadata> repositorio;
    ServicioMetadata servicio{repositorio};
    ServidorHttp servidor{"metadata-api", "2.0", "http://localhost:5173"};
    ControladorMetadata controlador{servicio, kToken};
    std::unique_ptr<pruebas::ServidorEnSegundoPlano> activo;
    std::unique_ptr<httplib::Client> cliente;

    void SetUp() override {
        controlador.registrarRutas(servidor.rutas());
        activo = std::make_unique<pruebas::ServidorEnSegundoPlano>(servidor);
        cliente = activo->cliente();
    }
};

}  // namespace

TEST_F(ControladorMetadataV2Test, DetalleConTokenIncluyeLosNodos) {
    VideoMetadata video = videoDePrueba(7, Visibilidad::Publico, EstadoVideo::Listo);
    video.nodos = {"A", "B"};
    ON_CALL(repositorio, obtenerPorId(kId)).WillByDefault(Return(video));
    auto publico = cliente->Get("/videos/" + kId, {{"X-Usuario-Id", "9"}});
    EXPECT_FALSE(json::parse(publico->body).contains("nodos"));
    auto interno = cliente->Get("/videos/" + kId, {{"X-Usuario-Id", "9"}, {"X-Token-Interno", kToken}});
    EXPECT_EQ(json::parse(interno->body)["nodos"], json::array({"A", "B"}));
}

TEST_F(ControladorMetadataV2Test, DetalleInternoSinUsuarioNoAplicaLaVisibilidad) {
    ON_CALL(repositorio, obtenerPorId(kId)).WillByDefault(Return(videoDePrueba(7, Visibilidad::Privado, EstadoVideo::Listo)));
    EXPECT_EQ(cliente->Get("/videos/" + kId, {{"X-Usuario-Id", "9"}, {"X-Token-Interno", kToken}})->status, 404);
    EXPECT_EQ(cliente->Get("/videos/" + kId, {{"X-Token-Interno", kToken}})->status, 200);
    EXPECT_EQ(cliente->Get("/videos/" + kId)->status, 401);
    ON_CALL(repositorio, obtenerPorId(kId)).WillByDefault(Return(std::nullopt));
    EXPECT_EQ(cliente->Get("/videos/" + kId, {{"X-Token-Interno", kToken}})->status, 404);
}

TEST_F(ControladorMetadataV2Test, ListadoInterno) {
    FiltroInterno recibido;
    EXPECT_CALL(repositorio, listarInternos(_))
        .WillOnce(DoAll(SaveArg<0>(&recibido),
                        Return(std::vector<VideoMetadata>{videoDePrueba(7, Visibilidad::Privado, EstadoVideo::Listo)})));
    auto res = cliente->Get("/interno/videos?estado=listo&falta_nodo=B&latido_antes=123&pagina=2&limite=10",
                            {{"X-Token-Interno", kToken}});
    ASSERT_EQ(res->status, 200);
    const json cuerpo = json::parse(res->body);
    EXPECT_EQ(cuerpo["videos"].size(), 1u);
    EXPECT_TRUE(cuerpo["videos"][0].contains("nodos"));
    EXPECT_EQ(recibido.estado, EstadoVideo::Listo);
    EXPECT_EQ(recibido.faltaNodo, "B");
    EXPECT_EQ(recibido.latidoAntesMs, 123);
    EXPECT_EQ(recibido.pagina, 2);
    EXPECT_EQ(recibido.limite, 10);

    EXPECT_EQ(cliente->Get("/interno/videos")->status, 401);
    EXPECT_EQ(cliente->Get("/interno/videos?latido_antes=abc", {{"X-Token-Interno", kToken}})->status, 400);
    EXPECT_EQ(cliente->Get("/interno/videos?latido_antes=12x", {{"X-Token-Interno", kToken}})->status, 400);
    EXPECT_EQ(cliente->Get("/interno/videos?estado=otro", {{"X-Token-Interno", kToken}})->status, 400);
}

TEST_F(ControladorMetadataV2Test, PatchDeLatidoDevuelveLosCamposInternos) {
    ON_CALL(repositorio, obtenerPorId(kId)).WillByDefault(Return(videoDePrueba(7, Visibilidad::Publico, EstadoVideo::Procesando)));
    ON_CALL(repositorio, registrarLatido(kId, "A")).WillByDefault(Return(true));
    auto res = cliente->Patch("/videos/" + kId, {{"X-Token-Interno", kToken}},
                              json{{"latido", true}, {"nodo_procesando", "A"}}.dump(), "application/json");
    ASSERT_EQ(res->status, 200);
    EXPECT_EQ(json::parse(res->body)["nodo_procesando"], "A");
}


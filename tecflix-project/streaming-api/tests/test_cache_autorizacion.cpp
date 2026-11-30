// Optimización O1 (SPEC 22.3): acierto, fallo, vencimiento con reloj inyectado,
// expulsión LRU, invalidación y comportamiento de la V1.0 con la caché apagada.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>

#include "cache_autorizacion.hpp"
#include "mocks_streaming.hpp"

using namespace tecflix::streaming;
using ::testing::Return;
using ::testing::StrictMock;

namespace {

const std::string kVideo = "656f1a2b3c4d5e6f7a8b9c0d";
const std::string kOtro = "656f1a2b3c4d5e6f7a8b9c0e";

InfoVideo video(const std::string& id, const std::string& estado) {
    InfoVideo info;
    info.id = id;
    info.autorId = 7;
    info.estado = estado;
    return info;
}

// Reloj manual: las pruebas de vencimiento no esperan (SPEC 26.2).
struct RelojManual {
    std::shared_ptr<std::chrono::steady_clock::time_point> ahora =
        std::make_shared<std::chrono::steady_clock::time_point>(std::chrono::steady_clock::now());
    CacheAutorizacion::Reloj funcion() const {
        auto t = ahora;
        return [t] { return *t; };
    }
    void avanzar(std::chrono::milliseconds ms) { *ahora += ms; }
};

}  // namespace

TEST(CacheAutorizacion, AciertoFalloYVencimiento) {
    RelojManual reloj;
    CacheAutorizacion cache(std::chrono::seconds(5), 100, reloj.funcion());
    std::optional<InfoVideo> resultado;
    EXPECT_FALSE(cache.buscar(kVideo, 1, resultado));

    cache.guardar(kVideo, 1, video(kVideo, "listo"));
    ASSERT_TRUE(cache.buscar(kVideo, 1, resultado));
    EXPECT_EQ(resultado->estado, "listo");
    EXPECT_FALSE(cache.buscar(kVideo, 2, resultado));  // la entrada es por usuario

    reloj.avanzar(std::chrono::milliseconds(4999));
    EXPECT_TRUE(cache.buscar(kVideo, 1, resultado));
    reloj.avanzar(std::chrono::milliseconds(1));
    EXPECT_FALSE(cache.buscar(kVideo, 1, resultado));  // venció y se borra
    EXPECT_EQ(cache.tamano(), 0u);
}

TEST(CacheAutorizacion, GuardaTambienElNoExiste) {
    CacheAutorizacion cache(std::chrono::seconds(5));
    cache.guardar(kVideo, 1, std::nullopt);
    std::optional<InfoVideo> resultado = video(kVideo, "listo");
    ASSERT_TRUE(cache.buscar(kVideo, 1, resultado));
    EXPECT_FALSE(resultado.has_value());
}

TEST(CacheAutorizacion, ExpulsaLaMenosUsadaAlLlenarse) {
    CacheAutorizacion cache(std::chrono::seconds(5), 2);
    std::optional<InfoVideo> resultado;
    cache.guardar(kVideo, 1, video(kVideo, "listo"));
    cache.guardar(kVideo, 2, video(kVideo, "listo"));
    ASSERT_TRUE(cache.buscar(kVideo, 1, resultado));  // el usuario 1 pasa a ser el más reciente
    cache.guardar(kVideo, 3, video(kVideo, "listo"));
    EXPECT_EQ(cache.tamano(), 2u);
    EXPECT_TRUE(cache.buscar(kVideo, 1, resultado));
    EXPECT_FALSE(cache.buscar(kVideo, 2, resultado));  // expulsado
    EXPECT_TRUE(cache.buscar(kVideo, 3, resultado));

    cache.guardar(kVideo, 3, std::nullopt);  // reemplaza sin crecer
    EXPECT_EQ(cache.tamano(), 2u);
    ASSERT_TRUE(cache.buscar(kVideo, 3, resultado));
    EXPECT_FALSE(resultado.has_value());
}

TEST(CacheAutorizacion, InvalidarBorraElVideoParaTodosLosUsuarios) {
    CacheAutorizacion cache(std::chrono::seconds(5));
    cache.guardar(kVideo, 1, video(kVideo, "listo"));
    cache.guardar(kVideo, 2, video(kVideo, "listo"));
    cache.guardar(kOtro, 1, video(kOtro, "listo"));
    cache.invalidarVideo(kVideo);
    std::optional<InfoVideo> resultado;
    EXPECT_FALSE(cache.buscar(kVideo, 1, resultado));
    EXPECT_FALSE(cache.buscar(kVideo, 2, resultado));
    EXPECT_TRUE(cache.buscar(kOtro, 1, resultado));
}

TEST(CacheAutorizacion, ConVigenciaCeroEstaApagada) {
    CacheAutorizacion cache(std::chrono::seconds(0));
    EXPECT_FALSE(cache.activa());
    cache.guardar(kVideo, 1, video(kVideo, "listo"));
    std::optional<InfoVideo> resultado;
    EXPECT_FALSE(cache.buscar(kVideo, 1, resultado));
    EXPECT_EQ(cache.tamano(), 0u);
}

TEST(ClienteMetadataConCache, SoloConsultaAMetadataEnLosFallos) {
    StrictMock<MockClienteMetadata> metadata;
    CacheAutorizacion cache(std::chrono::seconds(5));
    ClienteMetadataConCache cliente(metadata, cache);

    EXPECT_CALL(metadata, obtener(kVideo, 1)).Times(1).WillOnce(Return(video(kVideo, "listo")));
    for (int segmento = 0; segmento < 10; ++segmento) EXPECT_EQ(cliente.obtener(kVideo, 1)->estado, "listo");

    EXPECT_CALL(metadata, obtener(kOtro, 1)).Times(1).WillOnce(Return(std::nullopt));
    EXPECT_FALSE(cliente.obtener(kOtro, 1).has_value());
    EXPECT_FALSE(cliente.obtener(kOtro, 1).has_value());
}

TEST(ClienteMetadataConCache, NoGuardaVideosQueNoEstanListos) {
    StrictMock<MockClienteMetadata> metadata;
    CacheAutorizacion cache(std::chrono::seconds(5));
    ClienteMetadataConCache cliente(metadata, cache);
    EXPECT_CALL(metadata, obtener(kVideo, 7))
        .Times(2)
        .WillOnce(Return(video(kVideo, "procesando")))
        .WillOnce(Return(video(kVideo, "listo")));
    EXPECT_EQ(cliente.obtener(kVideo, 7)->estado, "procesando");
    EXPECT_EQ(cliente.obtener(kVideo, 7)->estado, "listo");
}

TEST(ClienteMetadataConCache, EliminarYActualizarInvalidan) {
    StrictMock<MockClienteMetadata> metadata;
    CacheAutorizacion cache(std::chrono::seconds(5));
    ClienteMetadataConCache cliente(metadata, cache);
    EXPECT_CALL(metadata, obtener(kVideo, 7)).Times(3).WillRepeatedly(Return(video(kVideo, "listo")));
    EXPECT_CALL(metadata, eliminar(kVideo)).Times(1);
    EXPECT_CALL(metadata, actualizarProcesamiento(kVideo, ::testing::_)).Times(1);
    EXPECT_CALL(metadata, crear(::testing::_)).WillOnce(Return(kVideo));

    cliente.obtener(kVideo, 7);
    cliente.eliminar(kVideo);
    cliente.obtener(kVideo, 7);  // fallo: se borró la entrada
    cliente.actualizarProcesamiento(kVideo, {{"estado", "listo"}});
    cliente.obtener(kVideo, 7);  // fallo otra vez
    EXPECT_EQ(cliente.crear({{"titulo", "x"}}), kVideo);
}

TEST(ClienteMetadataConCache, ApagadaSeComportaComoLaV1) {
    StrictMock<MockClienteMetadata> metadata;
    CacheAutorizacion cache(std::chrono::seconds(0));
    ClienteMetadataConCache cliente(metadata, cache);
    EXPECT_CALL(metadata, obtener(kVideo, 1)).Times(3).WillRepeatedly(Return(video(kVideo, "listo")));
    for (int i = 0; i < 3; ++i) cliente.obtener(kVideo, 1);
}

// V2.0 del API de Streaming (SPEC 19): copia de paquetes entre nodos, lectura desde el par,
// eliminación en el par, latido de la transcodificación y reconciliación.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <fstream>
#include <regex>
#include <thread>

#include "cache_autorizacion.hpp"
#include "cliente_metadata.hpp"
#include "cliente_par_streaming.hpp"
#include "cliente_usuarios.hpp"
#include "controlador_interno.hpp"
#include "controlador_streaming.hpp"
#include "mocks_streaming.hpp"
#include "reconciliador.hpp"
#include "replicador_paquetes.hpp"
#include "servicio_streaming.hpp"
#include "servidor_en_segundo_plano.hpp"
#include "tecflix/utilidades_http.hpp"

using namespace tecflix;
using namespace tecflix::streaming;
using nlohmann::json;
using ::testing::_;
using ::testing::AtLeast;
using ::testing::Invoke;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::Throw;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

const std::string kId = "656f1a2b3c4d5e6f7a8b9c0d";
const std::string kOtro = "656f1a2b3c4d5e6f7a8b9c0e";
const char* kToken = "token-streaming";

MATCHER_P2(TieneCampo, campo, valor, "") { return arg.contains(campo) && arg.at(campo) == valor; }

void escribirPaquete(GestorAlmacenamiento& almacenamiento, const std::string& id) {
    const fs::path carpeta = almacenamiento.carpetaVideo(id);
    fs::create_directories(carpeta);
    escribirPaqueteFalso("", carpeta);
}

void envejecer(const fs::path& ruta, std::chrono::seconds cuanto) {
    fs::last_write_time(ruta, fs::file_time_type::clock::now() - cuanto);
}

template <typename Condicion>
bool esperar(Condicion condicion) {
    for (int i = 0; i < 300; ++i) {
        if (condicion()) return true;
        std::this_thread::sleep_for(10ms);
    }
    return condicion();
}

// Par controlado por la prueba.
class ParFalso : public IClientePar {
public:
    bool avisarReplicar(const std::string& id) override {
        avisados.push_back(id);
        return avisoOk;
    }
    std::optional<std::vector<GestorAlmacenamiento::ArchivoPaquete>> listarPaquete(const std::string&) override {
        return paquete;
    }
    bool descargarArchivo(const std::string&, const std::string& nombre, const fs::path& destino) override {
        std::ofstream(destino, std::ios::binary) << contenido(nombre);
        return descargaOk;
    }
    std::optional<std::string> leerArchivo(const std::string&, const std::string& nombre) override {
        if (!lecturaOk) return std::nullopt;
        return contenido(nombre);
    }
    bool eliminar(const std::string& id) override {
        eliminados.push_back(id);
        return eliminacionOk;
    }

    static std::string contenido(const std::string& nombre) { return "contenido de " + nombre; }

    std::optional<std::vector<GestorAlmacenamiento::ArchivoPaquete>> paquete;
    bool avisoOk = true, descargaOk = true, lecturaOk = true, eliminacionOk = true;
    std::vector<std::string> avisados, eliminados;
};

}  // namespace

// --- GestorAlmacenamiento ----------------------------------------------------------------

TEST(GestorAlmacenamientoV2, PaqueteCompletoSoloSinOriginalYConManifiesto) {
    CarpetaTemporal carpeta("almacen_v2");
    GestorAlmacenamiento almacenamiento(carpeta.ruta());
    EXPECT_FALSE(almacenamiento.paqueteCompleto(kId));
    EXPECT_FALSE(almacenamiento.existeCarpeta(kId));
    escribirPaquete(almacenamiento, kId);
    std::ofstream(almacenamiento.carpetaVideo(kId) / "original.mp4") << "x";
    EXPECT_FALSE(almacenamiento.paqueteCompleto(kId));  // todavía transcodificando
    fs::remove(almacenamiento.carpetaVideo(kId) / "original.mp4");
    std::ofstream(almacenamiento.carpetaVideo(kId) / "otro.txt") << "se ignora";
    const auto paquete = almacenamiento.paqueteCompleto(kId);
    ASSERT_TRUE(paquete);
    ASSERT_EQ(paquete->size(), 3u);
    EXPECT_EQ((*paquete)[0].nombre, "init-0.m4s");
    EXPECT_EQ((*paquete)[1].nombre, "manifest.mpd");
    EXPECT_EQ((*paquete)[2].bytes, 10u);
    EXPECT_TRUE(almacenamiento.existeCarpeta(kId));
}

TEST(GestorAlmacenamientoV2, ReplicaSePublicaConUnRenombrado) {
    CarpetaTemporal carpeta("almacen_v2");
    GestorAlmacenamiento almacenamiento(carpeta.ruta());
    EXPECT_THROW(almacenamiento.prepararReplica("../x"), ErrorApi);
    fs::path replica = almacenamiento.prepararReplica(kId);
    std::ofstream(replica / "manifest.mpd") << "a";
    replica = almacenamiento.prepararReplica(kId);  // empieza de cero
    EXPECT_TRUE(fs::is_empty(replica));
    std::ofstream(replica / "manifest.mpd") << "b";
    escribirPaquete(almacenamiento, kId);  // una carpeta vieja se reemplaza
    almacenamiento.publicarReplica(kId);
    EXPECT_FALSE(fs::exists(replica));
    EXPECT_FALSE(fs::exists(almacenamiento.carpetaVideo(kId) / "init-0.m4s"));
    EXPECT_TRUE(fs::exists(almacenamiento.carpetaVideo(kId) / "manifest.mpd"));
    almacenamiento.prepararReplica(kOtro);
    almacenamiento.descartarReplica(kOtro);
    almacenamiento.descartarReplica("no-es-un-id");
    EXPECT_FALSE(fs::exists(carpeta.ruta() / ".replicando" / kOtro));
}

TEST(GestorAlmacenamientoV2, CarpetasViejasYTemporales) {
    CarpetaTemporal carpeta("almacen_v2");
    GestorAlmacenamiento almacenamiento(carpeta.ruta());
    escribirPaquete(almacenamiento, kId);
    escribirPaquete(almacenamiento, kOtro);
    envejecer(almacenamiento.carpetaVideo(kId), 20min);
    fs::create_directories(carpeta.ruta() / "no-es-un-video");
    EXPECT_EQ(almacenamiento.carpetasDeVideos(10min), std::vector<std::string>{kId});
    EXPECT_EQ(almacenamiento.carpetasDeVideos(0s).size(), 2u);

    const fs::path vieja = carpeta.ruta() / ".subidas" / "vieja.part";
    const fs::path nueva = carpeta.ruta() / ".subidas" / "nueva.part";
    std::ofstream(vieja) << "x";
    std::ofstream(nueva) << "x";
    envejecer(vieja, 2h);
    const fs::path replica = almacenamiento.prepararReplica(kOtro);
    envejecer(replica, 2h);
    EXPECT_EQ(almacenamiento.limpiarTemporales(1h), 2u);
    EXPECT_FALSE(fs::exists(vieja));
    EXPECT_TRUE(fs::exists(nueva));
    EXPECT_FALSE(fs::exists(replica));
}

// --- Copia de paquetes con un par HTTP real -------------------------------------------

namespace {

// El "par": un ServidorHttp con los endpoints internos sobre su propia carpeta.
struct NodoPar {
    CarpetaTemporal carpeta{"par"};
    GestorAlmacenamiento almacenamiento{carpeta.ruta()};
    NiceMock<MockClienteMetadata> metadata;
    ParFalso sinUso;
    ReplicadorPaquetes replicador{almacenamiento, sinUso, metadata, "A"};
    ServidorHttp servidor{"streaming-api", "2.0", "http://localhost:5173", "A"};
    ControladorInterno controlador{almacenamiento, replicador, kToken};
    std::unique_ptr<pruebas::ServidorEnSegundoPlano> activo;

    NodoPar() {
        controlador.registrarRutas(servidor.rutas());
        activo = std::make_unique<pruebas::ServidorEnSegundoPlano>(servidor);
    }
};

class CopiaDePaquetesTest : public ::testing::Test {
protected:
    NodoPar par;
    CarpetaTemporal carpeta{"local"};
    GestorAlmacenamiento almacenamiento{carpeta.ruta()};
    NiceMock<MockClienteMetadata> metadata;
    std::unique_ptr<ClienteParHttp> cliente;
    std::unique_ptr<ReplicadorPaquetes> replicador;

    void SetUp() override {
        cliente = std::make_unique<ClienteParHttp>(par.activo->url(), kToken, 5);
        replicador = std::make_unique<ReplicadorPaquetes>(almacenamiento, *cliente, metadata, "B");
        ON_CALL(metadata, obtenerInterno(_)).WillByDefault(Return(infoVideo(kId, 7, "listo")));
    }
};

}  // namespace

TEST_F(CopiaDePaquetesTest, CopiaCompletaYAvisaAMetadata) {
    escribirPaquete(par.almacenamiento, kId);
    EXPECT_CALL(metadata, cambiarNodo(kId, "B", true));
    ASSERT_TRUE(replicador->copiar(kId));
    const auto copia = almacenamiento.paqueteCompleto(kId);
    ASSERT_TRUE(copia);
    EXPECT_EQ(copia->size(), 3u);
    std::ifstream segmento(almacenamiento.carpetaVideo(kId) / "seg-0-00001.m4s");
    std::string texto;
    segmento >> texto;
    EXPECT_EQ(texto, "0123456789");
    EXPECT_FALSE(fs::exists(carpeta.ruta() / ".replicando" / kId));
}

TEST_F(CopiaDePaquetesTest, SiElParNoLoTieneNoQuedaNada) {
    EXPECT_CALL(metadata, cambiarNodo(_, _, _)).Times(0);
    EXPECT_FALSE(replicador->copiar(kId));
    EXPECT_FALSE(replicador->copiar("no-es-un-id"));
    EXPECT_FALSE(almacenamiento.existeCarpeta(kId));
}

TEST_F(CopiaDePaquetesTest, SiElVideoSeBorroDuranteLaCopiaSeDescarta) {
    escribirPaquete(par.almacenamiento, kId);
    EXPECT_CALL(metadata, obtenerInterno(kId)).WillOnce(Return(std::nullopt));
    EXPECT_CALL(metadata, cambiarNodo(_, _, _)).Times(0);
    EXPECT_FALSE(replicador->copiar(kId));
    EXPECT_FALSE(almacenamiento.existeCarpeta(kId));
}

TEST_F(CopiaDePaquetesTest, SiYaLoTieneSoloAvisa) {
    escribirPaquete(almacenamiento, kId);
    EXPECT_CALL(metadata, cambiarNodo(kId, "B", true));
    EXPECT_TRUE(replicador->copiar(kId));
}

TEST_F(CopiaDePaquetesTest, ElHiloProcesaLaColaSinRepetir) {
    escribirPaquete(par.almacenamiento, kId);
    EXPECT_CALL(metadata, cambiarNodo(kId, "B", true)).Times(1);
    replicador->encolar(kId);
    replicador->encolar(kId);
    replicador->encolar("no-es-un-id");
    EXPECT_EQ(replicador->pendientes(), 1u);
    replicador->iniciar();
    replicador->iniciar();
    EXPECT_TRUE(esperar([&] { return almacenamiento.paqueteCompleto(kId).has_value(); }));
    EXPECT_TRUE(esperar([&] { return replicador->pendientes() == 0u; }));
    // Un error de Metadata en el hilo no lo detiene.
    escribirPaquete(par.almacenamiento, kOtro);
    EXPECT_CALL(metadata, cambiarNodo(kOtro, "B", true)).WillOnce(Throw(ErrorApi(TipoError::ServicioNoDisponible, "x")));
    replicador->encolar(kOtro);
    EXPECT_TRUE(esperar([&] { return almacenamiento.paqueteCompleto(kOtro).has_value(); }));
    replicador->detener();
}

TEST(CopiaDePaquetes, ArchivosIncompletosONombresInvalidosNoSePublican) {
    CarpetaTemporal carpeta("local");
    GestorAlmacenamiento almacenamiento(carpeta.ruta());
    NiceMock<MockClienteMetadata> metadata;
    ParFalso par;
    ReplicadorPaquetes replicador(almacenamiento, par, metadata, "B");
    EXPECT_CALL(metadata, cambiarNodo(_, _, _)).Times(0);

    par.paquete = std::vector<GestorAlmacenamiento::ArchivoPaquete>{{"manifest.mpd", 999}};  // tamaño distinto
    EXPECT_FALSE(replicador.copiar(kId));
    par.paquete = std::vector<GestorAlmacenamiento::ArchivoPaquete>{{"../../etc/passwd", 5}};
    EXPECT_FALSE(replicador.copiar(kId));
    par.paquete = std::vector<GestorAlmacenamiento::ArchivoPaquete>{};
    EXPECT_FALSE(replicador.copiar(kId));
    par.paquete = std::vector<GestorAlmacenamiento::ArchivoPaquete>{{"manifest.mpd", ParFalso::contenido("manifest.mpd").size()}};
    par.descargaOk = false;  // el par se cae a la mitad
    EXPECT_FALSE(replicador.copiar(kId));
    EXPECT_FALSE(almacenamiento.existeCarpeta(kId));
    EXPECT_FALSE(fs::exists(carpeta.ruta() / ".replicando" / kId));
}

TEST(ControladorInternoStreaming, EndpointsInternos) {
    NodoPar nodo;
    auto cliente = nodo.activo->cliente();
    const httplib::Headers token{{"X-Token-Interno", kToken}};
    EXPECT_EQ(cliente->Get("/interno/videos/" + kId + "/paquete")->status, 401);
    EXPECT_EQ(cliente->Get("/interno/videos/" + kId + "/paquete", token)->status, 404);
    EXPECT_EQ(cliente->Get("/interno/videos/zzz/paquete", token)->status, 404);
    escribirPaquete(nodo.almacenamiento, kId);
    auto res = cliente->Get("/interno/videos/" + kId + "/paquete", token);
    ASSERT_EQ(res->status, 200);
    EXPECT_EQ(json::parse(res->body)["archivos"].size(), 3u);
    EXPECT_EQ(cliente->Get("/interno/videos/" + kId + "/archivos/manifest.mpd", token)->body, "<MPD></MPD>");
    EXPECT_EQ(cliente->Get("/interno/videos/" + kId + "/archivos/passwd", token)->status, 404);
    EXPECT_EQ(cliente->Get("/interno/videos/" + kId + "/archivos/seg-9-00001.m4s", token)->status, 404);
    EXPECT_EQ(cliente->Post("/interno/videos/" + kId + "/replicar", token, "", "application/json")->status, 202);
    EXPECT_EQ(nodo.replicador.pendientes(), 1u);
    EXPECT_EQ(cliente->Delete("/interno/videos/" + kId, token)->status, 204);
    EXPECT_FALSE(nodo.almacenamiento.existeCarpeta(kId));
    EXPECT_EQ(cliente->Delete("/interno/videos/" + kId, token)->status, 204);  // aunque no existiera

    // El cliente del par contra el mismo servidor.
    ClienteParHttp par(nodo.activo->url(), kToken);
    EXPECT_TRUE(par.avisarReplicar(kOtro));
    EXPECT_FALSE(par.listarPaquete(kId));
    EXPECT_FALSE(par.leerArchivo(kId, "manifest.mpd"));
    escribirPaquete(nodo.almacenamiento, kId);
    EXPECT_EQ(par.leerArchivo(kId, "manifest.mpd"), "<MPD></MPD>");
    EXPECT_TRUE(par.eliminar(kId));
    CarpetaTemporal destino("destino");
    EXPECT_FALSE(par.descargarArchivo(kId, "manifest.mpd", destino.ruta() / "m"));
    EXPECT_FALSE(par.descargarArchivo(kId, "manifest.mpd", destino.ruta() / "no-existe" / "m"));

    ClienteParHttp caido("http://127.0.0.1:1", kToken);
    EXPECT_FALSE(caido.avisarReplicar(kId));
    EXPECT_FALSE(caido.eliminar(kId));
}

TEST(ClienteParHttpStreaming, RespuestasMalFormadas) {
    ServidorHttp falso("par-falso", "1.0", "*");
    falso.rutas().Get(R"(/interno/videos/(\w+)/paquete)", [](const httplib::Request& req, httplib::Response& res) {
        if (req.matches[1] == kId) return http::responderJson(res, 200, {{"otra", 1}});
        http::responderJson(res, 200, {{"archivos", json::array({json{{"nombre", 3}}})}});
    });
    pruebas::ServidorEnSegundoPlano activo(falso);
    ClienteParHttp par(activo.url(), kToken);
    EXPECT_FALSE(par.listarPaquete(kId));
    EXPECT_FALSE(par.listarPaquete(kOtro));
}

// --- Reconciliación -----------------------------------------------------------------------

namespace {

class ReconciliadorTest : public ::testing::Test {
protected:
    CarpetaTemporal carpeta{"reconciliacion"};
    GestorAlmacenamiento almacenamiento{carpeta.ruta()};
    NiceMock<MockClienteMetadata> metadata;
    NiceMock<MockClienteUsuarios> usuarios;
    ParFalso par;
    ReplicadorPaquetes replicador{almacenamiento, par, metadata, "B"};
    int64_t ahora = 1'700'000'000'000;
    Reconciliador reconciliador{almacenamiento, metadata, usuarios, replicador, "B", "A", [this] { return ahora; }};

    static InfoVideo enNodos(const std::string& id, std::vector<std::string> nodos) {
        InfoVideo v = infoVideo(id, 7, "listo");
        v.nodos = std::move(nodos);
        return v;
    }
};

}  // namespace

TEST_F(ReconciliadorTest, CopiaLosVideosQueFaltanSiElParLosTiene) {
    FiltroVideos pedido;
    EXPECT_CALL(metadata, listarInternos(_))
        .WillOnce(Invoke([&](const FiltroVideos& f) {
            pedido = f;
            return std::vector<InfoVideo>{enNodos(kId, {"A"}), enNodos(kOtro, {})};
        }));
    reconciliador.copiarFaltantes();
    EXPECT_EQ(pedido.estado, "listo");
    EXPECT_EQ(pedido.faltaNodo, "B");
    EXPECT_EQ(replicador.pendientes(), 1u);  // el segundo no está en ningún nodo
}

TEST_F(ReconciliadorTest, CopiaRecorreVariasPaginas) {
    std::vector<InfoVideo> llena(50, enNodos(kId, {"A"}));
    EXPECT_CALL(metadata, listarInternos(_))
        .WillOnce(Return(llena))
        .WillOnce(Return(std::vector<InfoVideo>{enNodos(kOtro, {"A"})}));
    reconciliador.copiarFaltantes();
    EXPECT_EQ(replicador.pendientes(), 2u);
}

TEST_F(ReconciliadorTest, BorraSoloLasCarpetasViejasQueYaNoExisten) {
    escribirPaquete(almacenamiento, kId);
    escribirPaquete(almacenamiento, kOtro);
    envejecer(almacenamiento.carpetaVideo(kId), 20min);
    envejecer(almacenamiento.carpetaVideo(kOtro), 20min);
    EXPECT_CALL(metadata, obtenerInterno(kId)).WillOnce(Return(std::nullopt));
    EXPECT_CALL(metadata, obtenerInterno(kOtro)).WillOnce(Return(infoVideo(kOtro, 7, "listo")));
    reconciliador.borrarHuerfanos();
    EXPECT_FALSE(almacenamiento.existeCarpeta(kId));
    EXPECT_TRUE(almacenamiento.existeCarpeta(kOtro));
}

TEST_F(ReconciliadorTest, CierraLasTranscodificacionesInterrumpidasUnaSolaVez) {
    escribirPaquete(almacenamiento, kId);
    FiltroVideos pedido;
    InfoVideo procesando = infoVideo(kId, 7, "procesando", 500);
    EXPECT_CALL(metadata, listarInternos(_))
        .WillOnce(Invoke([&](const FiltroVideos& f) {
            pedido = f;
            return std::vector<InfoVideo>{procesando, infoVideo(kOtro, 8, "procesando", 300)};
        }));
    EXPECT_CALL(metadata, marcarInterrumpido(kId, ahora - Reconciliador::kSinLatidoMs, Reconciliador::kMensajeInterrumpido))
        .WillOnce(Return(true));
    EXPECT_CALL(metadata, marcarInterrumpido(kOtro, _, _)).WillOnce(Return(false));  // otro nodo ya lo hizo
    EXPECT_CALL(usuarios, registrarUso(7, -500, "interrumpido-" + kId));
    EXPECT_CALL(usuarios, registrarUso(8, _, _)).Times(0);
    reconciliador.cerrarInterrumpidos();
    EXPECT_EQ(pedido.estado, "procesando");
    EXPECT_EQ(*pedido.latidoAntesMs, ahora - Reconciliador::kSinLatidoMs);
    EXPECT_FALSE(almacenamiento.existeCarpeta(kId));
}

TEST_F(ReconciliadorTest, SiNoSePuedeLiberarLaCuotaSigueConLosDemas) {
    std::vector<InfoVideo> pagina(50, infoVideo(kId, 7, "procesando"));
    EXPECT_CALL(metadata, listarInternos(_)).WillOnce(Return(pagina)).WillOnce(Return(std::vector<InfoVideo>{}));
    EXPECT_CALL(metadata, marcarInterrumpido(_, _, _)).WillRepeatedly(Return(true));
    EXPECT_CALL(usuarios, registrarUso(_, _, _)).WillRepeatedly(Throw(ErrorApi(TipoError::ServicioNoDisponible, "x")));
    reconciliador.cerrarInterrumpidos();
}

TEST_F(ReconciliadorTest, UnPasoQueFallaNoImpideLosDemas) {
    const fs::path vieja = carpeta.ruta() / ".subidas" / "vieja.part";
    std::ofstream(vieja) << "x";
    envejecer(vieja, 2h);
    escribirPaquete(almacenamiento, kId);
    envejecer(almacenamiento.carpetaVideo(kId), 20min);
    EXPECT_CALL(metadata, listarInternos(_)).WillRepeatedly(Throw(ErrorApi(TipoError::ServicioNoDisponible, "caído")));
    EXPECT_CALL(metadata, obtenerInterno(_)).WillRepeatedly(Throw(ErrorApi(TipoError::ServicioNoDisponible, "caído")));
    reconciliador.ejecutarUnaVez();
    EXPECT_FALSE(fs::exists(vieja));                    // el paso 4 sí corrió
    EXPECT_TRUE(almacenamiento.existeCarpeta(kId));     // sin respuesta de Metadata no se borra nada
}

TEST_F(ReconciliadorTest, ElHiloCorreAlArrancar) {
    std::atomic<int> llamadas{0};
    ON_CALL(metadata, listarInternos(_)).WillByDefault(Invoke([&](const FiltroVideos&) {
        ++llamadas;
        return std::vector<InfoVideo>{};
    }));
    reconciliador.iniciar(20ms);
    reconciliador.iniciar(20ms);
    EXPECT_TRUE(esperar([&] { return llamadas >= 4; }));
    reconciliador.detener();
    EXPECT_GT(Reconciliador::relojDelSistema(), 1'700'000'000'000);
}

// --- ServicioStreaming en modo V2 ----------------------------------------------------------

namespace {

class ServicioV2Test : public ::testing::Test {
protected:
    CarpetaTemporal carpeta{"servicio_v2"};
    GestorAlmacenamiento almacenamiento{carpeta.ruta()};
    NiceMock<MockClienteUsuarios> usuarios;
    NiceMock<MockClienteMetadata> metadata;
    NiceMock<MockTranscodificador> transcodificador;
    PoolTranscodificacion pool{1};
    ServicioStreaming servicio{almacenamiento, usuarios, metadata, transcodificador, pool, 1000};
    ParFalso par;

    void SetUp() override {
        ConfiguracionNodo configuracion;
        configuracion.nodo = "B";
        configuracion.par = "A";
        configuracion.clientePar = &par;
        configuracion.periodoLatido = 10ms;
        servicio.configurarNodo(configuracion);
        ON_CALL(usuarios, obtenerCuota(_)).WillByDefault(Return(cuotaLibre(5000)));
        ON_CALL(usuarios, obtenerNombre(_)).WillByDefault(Return("isaac"));
    }
    void TearDown() override { pool.esperarVacia(); }

    std::string subir() {
        auto subida = servicio.iniciarSubida(7, 100);
        subida->iniciarArchivo("clase.mp4");
        subida->escribir("video", 5);
        DatosSubida datos;
        datos.titulo = "Clase";
        return servicio.completarSubida(7, *subida, datos);
    }
};

}  // namespace

TEST_F(ServicioV2Test, SubidaConLatidoAgregarNodoYAvisoAlPar) {
    ASSERT_TRUE(servicio.esV2());
    EXPECT_CALL(metadata, crear(TieneCampo("nodo_procesando", "B"))).WillOnce(Return(kId));
    EXPECT_CALL(transcodificador, transcodificar(_, _)).WillOnce(Invoke([](const fs::path& o, const fs::path& c) {
        std::this_thread::sleep_for(80ms);  // varios latidos
        return escribirPaqueteFalso(o, c);
    }));
    EXPECT_CALL(metadata, latido(kId, "B")).Times(AtLeast(2)).WillRepeatedly(Return());
    EXPECT_CALL(metadata, actualizarProcesamiento(kId, ::testing::AllOf(TieneCampo("estado", "listo"),
                                                                          TieneCampo("agregar_nodo", "B"))));
    par.avisoOk = false;  // si el aviso se pierde, no es un error (lo recupera la reconciliación)
    EXPECT_EQ(subir(), kId);
    pool.esperarVacia();
    EXPECT_EQ(par.avisados, std::vector<std::string>{kId});
}

TEST_F(ServicioV2Test, ElLatidoSeDetieneSiFallaLaTranscodificacion) {
    EXPECT_CALL(metadata, crear(_)).WillOnce(Return(kId));
    EXPECT_CALL(transcodificador, transcodificar(_, _)).WillOnce(Invoke([](const fs::path&, const fs::path&) -> ResultadoTranscodificacion {
        std::this_thread::sleep_for(30ms);
        throw std::runtime_error("ffmpeg falló");
    }));
    EXPECT_CALL(metadata, latido(_, _)).WillRepeatedly(Throw(ErrorApi(TipoError::ServicioNoDisponible, "x")));
    EXPECT_CALL(metadata, actualizarProcesamiento(kId, TieneCampo("estado", "error")));
    subir();
    pool.esperarVacia();
    EXPECT_TRUE(par.avisados.empty());
}

TEST_F(ServicioV2Test, LeeDesdeElParMientrasNoLlegaLaCopia) {
    InfoVideo video = infoVideo(kId, 7, "listo");
    video.nodos = {"A"};
    ON_CALL(metadata, obtener(kId, 9)).WillByDefault(Return(video));
    ArchivoReproduccion archivo = servicio.reproducir(kId, "seg-0-00001.m4s", 9);
    ASSERT_TRUE(archivo.contenidoDelPar);
    EXPECT_EQ(*archivo.contenidoDelPar, ParFalso::contenido("seg-0-00001.m4s"));
    EXPECT_THROW(servicio.archivoParaReproducir(kId, "seg-0-00001.m4s", 9), PaqueteNoDisponible);

    par.lecturaOk = false;
    EXPECT_THROW(servicio.reproducir(kId, "manifest.mpd", 9), PaqueteNoDisponible);
    video.nodos = {};
    ON_CALL(metadata, obtener(kId, 9)).WillByDefault(Return(video));
    EXPECT_THROW(servicio.reproducir(kId, "manifest.mpd", 9), PaqueteNoDisponible);

    // Con el paquete local se sirve del disco.
    escribirPaquete(almacenamiento, kId);
    EXPECT_FALSE(servicio.reproducir(kId, "manifest.mpd", 9).contenidoDelPar);
    try {
        servicio.reproducir(kId, "seg-0-00099.m4s", 9);  // la carpeta existe pero el archivo no
        FAIL();
    } catch (const ErrorApi& e) {
        EXPECT_EQ(e.tipo(), TipoError::NoEncontrado);
    }
}

TEST_F(ServicioV2Test, AlEliminarTambienBorraLaCopiaDelPar) {
    ON_CALL(metadata, obtener(kId, 7)).WillByDefault(Return(infoVideo(kId, 7, "listo")));
    servicio.eliminar(kId, 7);
    par.eliminacionOk = false;
    servicio.eliminar(kId, 7);
    EXPECT_EQ(par.eliminados.size(), 2u);
}

TEST_F(ServicioV2Test, ControladorResponde503OLoQueLeyoDelPar) {
    InfoVideo video = infoVideo(kId, 7, "listo");
    video.nodos = {"A"};
    ON_CALL(metadata, obtener(kId, 9)).WillByDefault(Return(video));
    ServidorHttp servidor("streaming-api", "2.0", "http://localhost:5173", "B");
    ControladorStreaming controlador(servicio, 1000);
    controlador.registrarRutas(servidor.rutas());
    pruebas::ServidorEnSegundoPlano activo(servidor);
    auto cliente = activo.cliente();
    auto res = cliente->Get("/videos/" + kId + "/seg-0-00001.m4s", {{"X-Usuario-Id", "9"}});
    ASSERT_EQ(res->status, 200);
    EXPECT_EQ(res->body, ParFalso::contenido("seg-0-00001.m4s"));
    par.lecturaOk = false;
    res = cliente->Get("/videos/" + kId + "/manifest.mpd", {{"X-Usuario-Id", "9"}});
    EXPECT_EQ(res->status, 503);
    EXPECT_EQ(json::parse(res->body)["error"]["codigo"], "SERVICIO_NO_DISPONIBLE");
}

// --- Clientes HTTP de la V2.0 --------------------------------------------------------------

TEST(ClienteUsuariosV2, IdDeOperacionYReintentosConElMismoId) {
    ServidorHttp falso("usuarios-falso", "1.0", "*");
    std::vector<std::string> ids;
    int fallarVeces = 2;
    falso.rutas().Post(R"(/usuarios/(\d+)/uso)", [&](const httplib::Request& req, httplib::Response& res) {
        ids.push_back(req.get_header_value("X-Id-Operacion"));
        if (req.matches[1] == "9") {
            return http::responderJson(res, 413, {{"error", {{"codigo", "CUOTA_EXCEDIDA"}, {"mensaje", "no"}}}});
        }
        if (fallarVeces-- > 0) {
            return http::responderJson(res, 503, {{"error", {{"codigo", "NO_ES_PRIMARIO"}, {"mensaje", "x"}}}});
        }
        http::responderJson(res, 200, {{"usado_bytes", 1}});
    });
    pruebas::ServidorEnSegundoPlano activo(falso);
    ClienteUsuariosHttp cliente(activo.url(), "tok");
    std::vector<std::chrono::milliseconds> esperas;
    cliente.esperar = [&](std::chrono::milliseconds m) { esperas.push_back(m); };

    cliente.registrarUso(7, 10);
    ASSERT_EQ(ids.size(), 3u);
    EXPECT_EQ(ids[0], ids[1]);
    EXPECT_EQ(ids[1], ids[2]);
    EXPECT_TRUE(std::regex_match(ids[0], std::regex("[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}")));
    EXPECT_EQ(esperas, (std::vector<std::chrono::milliseconds>{200ms, 400ms}));

    ids.clear();
    cliente.registrarUso(7, -10, "interrumpido-x");
    EXPECT_EQ(ids, std::vector<std::string>{"interrumpido-x"});

    // Un 413 no se reintenta.
    ids.clear();
    EXPECT_THROW(cliente.registrarUso(9, 10), ErrorApi);
    EXPECT_EQ(ids.size(), 1u);

    // Siempre 503: se rinde después de 3 reintentos.
    ids.clear();
    esperas.clear();
    fallarVeces = 100;
    EXPECT_THROW(cliente.registrarUso(7, 10), ErrorApi);
    EXPECT_EQ(ids.size(), 4u);
    EXPECT_EQ(esperas.size(), 3u);

    // Sin servidor también reintenta y termina con SERVICIO_NO_DISPONIBLE.
    ClienteUsuariosHttp caido("http://127.0.0.1:1", "tok");
    caido.esperar = [](std::chrono::milliseconds) {};
    EXPECT_THROW(caido.registrarUso(7, 10), ErrorApi);
    EXPECT_NE(ClienteUsuariosHttp::nuevoIdOperacion(), ClienteUsuariosHttp::nuevoIdOperacion());
}

TEST(ClienteMetadataV2, EndpointsNuevos) {
    ServidorHttp falso("metadata-falso", "1.0", "*");
    std::vector<json> patches;
    std::string consulta;
    auto& rutas = falso.rutas();
    rutas.Get(R"(/videos/(\w+))", [&](const httplib::Request& req, httplib::Response& res) {
        if (req.has_header("X-Usuario-Id")) return http::responderJson(res, 500, json::object());
        if (req.matches[1] == kOtro) return http::responderJson(res, 404, json::object());
        http::responderJson(res, 200, {{"id", kId}, {"estado", "listo"}, {"nodos", json::array({"A", 3})}});
    });
    rutas.Get("/interno/videos", [&](const httplib::Request& req, httplib::Response& res) {
        consulta = req.get_param_value("falta_nodo") + "|" + req.get_param_value("estado") + "|" +
                   req.get_param_value("latido_antes");
        if (req.get_param_value("estado") == "roto") return http::responderJson(res, 200, {{"x", 1}});
        if (req.get_param_value("estado") == "error") return http::responderJson(res, 500, json::object());
        http::responderJson(res, 200, {{"videos", json::array({json{{"id", kId}, {"autor_id", 7}}, json(3)})}});
    });
    rutas.Patch(R"(/videos/(\w+))", [&](const httplib::Request& req, httplib::Response& res) {
        patches.push_back(json::parse(req.body));
        if (req.matches[1] == kOtro) return http::responderJson(res, 409, json::object());
        if (patches.back().contains("latido_antes") && patches.back()["mensaje_error"] == "roto") {
            return http::responderJson(res, 500, json::object());
        }
        http::responderJson(res, 200, json::object());
    });
    pruebas::ServidorEnSegundoPlano activo(falso);
    ClienteMetadataHttp cliente(activo.url(), "tok");

    const auto video = cliente.obtenerInterno(kId);
    ASSERT_TRUE(video);
    EXPECT_EQ(video->nodos, std::vector<std::string>{"A"});
    EXPECT_TRUE(video->estaEn("A"));
    EXPECT_FALSE(video->estaEn("B"));
    EXPECT_FALSE(cliente.obtenerInterno(kOtro));
    EXPECT_THROW(cliente.obtenerInterno("x"), ErrorApi);

    FiltroVideos filtro;
    filtro.estado = "listo";
    filtro.faltaNodo = "B";
    filtro.latidoAntesMs = 5;
    EXPECT_EQ(cliente.listarInternos(filtro).size(), 1u);
    EXPECT_EQ(consulta, "B|listo|5");
    filtro.estado = "roto";
    EXPECT_THROW(cliente.listarInternos(filtro), ErrorApi);
    filtro.estado = "error";
    EXPECT_THROW(cliente.listarInternos(filtro), ErrorApi);

    cliente.cambiarNodo(kId, "A", true);
    cliente.cambiarNodo(kId, "A", false);
    cliente.latido(kId, "B");
    EXPECT_TRUE(cliente.marcarInterrumpido(kId, 10, "m"));
    EXPECT_FALSE(cliente.marcarInterrumpido(kOtro, 10, "m"));
    EXPECT_THROW(cliente.marcarInterrumpido(kId, 10, "roto"), ErrorApi);
    ASSERT_EQ(patches.size(), 6u);
    EXPECT_EQ(patches[0], (json{{"agregar_nodo", "A"}}));
    EXPECT_EQ(patches[1], (json{{"quitar_nodo", "A"}}));
    EXPECT_EQ(patches[2], (json{{"latido", true}, {"nodo_procesando", "B"}}));
    EXPECT_EQ(patches[3]["latido_antes"], 10);
}

TEST(CacheAutorizacionV2, ElDecoradorReenviaLasOperacionesNuevas) {
    NiceMock<MockClienteMetadata> interno;
    CacheAutorizacion cache(5s);
    ClienteMetadataConCache conCache(interno, cache);
    EXPECT_CALL(interno, obtener(kId, 1)).Times(2).WillRepeatedly(Return(infoVideo(kId, 1, "listo")));
    conCache.obtener(kId, 1);
    conCache.cambiarNodo(kId, "A", true);  // invalida: la siguiente consulta va a Metadata
    conCache.obtener(kId, 1);
    EXPECT_CALL(interno, obtenerInterno(kId)).WillOnce(Return(std::nullopt));
    EXPECT_FALSE(conCache.obtenerInterno(kId));
    EXPECT_CALL(interno, listarInternos(_)).WillOnce(Return(std::vector<InfoVideo>{}));
    EXPECT_TRUE(conCache.listarInternos(FiltroVideos{}).empty());
    EXPECT_CALL(interno, latido(kId, "A"));
    conCache.latido(kId, "A");
    EXPECT_CALL(interno, marcarInterrumpido(kId, 1, "m")).WillOnce(Return(true));
    EXPECT_TRUE(conCache.marcarInterrumpido(kId, 1, "m"));
}

// Copia de paquetes DASH entre dos nodos (SPEC 19.1, 19.2, 19.3 y 19.5): dos instancias de
// Streaming con servidores HTTP reales y carpetas temporales distintas; Metadata y Usuarios
// simulados. También el GestorAlmacenamiento de la V2.0.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <thread>

#include "cliente_par_streaming.hpp"
#include "controlador_streaming.hpp"
#include "mocks_streaming.hpp"
#include "replicador_paquetes.hpp"
#include "servidor_en_segundo_plano.hpp"
#include "tecflix/utilidades_http.hpp"

using namespace tecflix;
using namespace tecflix::streaming;
using nlohmann::json;
using ::testing::_;
using ::testing::Invoke;
using ::testing::NiceMock;
using ::testing::Return;
namespace fs = std::filesystem;

namespace {

const std::string kId = "656f1a2b3c4d5e6f7a8b9c0d";
const char* kToken = "token-de-prueba";

MATCHER_P2(TieneCampo, campo, valor, "") { return arg.contains(campo) && arg.at(campo) == valor; }

std::string leerArchivo(const fs::path& ruta) {
    std::ifstream archivo(ruta, std::ios::binary);
    return {std::istreambuf_iterator<char>(archivo), std::istreambuf_iterator<char>()};
}

void envejecer(const fs::path& ruta, std::chrono::minutes cuanto) {
    fs::last_write_time(ruta, fs::file_time_type::clock::now() - cuanto);
}

// La URL del par solo se conoce cuando su servidor ya escucha.
class ParDiferido : public IClienteParStreaming {
public:
    void conectar(const std::string& url) { real_ = std::make_unique<ClienteParStreamingHttp>(url, kToken, std::chrono::seconds(5)); }
    void avisarReplicar(const std::string& id) override { real_->avisarReplicar(id); }
    std::optional<std::vector<ArchivoPaquete>> listarPaquete(const std::string& id) override { return real_->listarPaquete(id); }
    bool descargar(const std::string& id, const std::string& nombre, const fs::path& destino) override {
        return real_->descargar(id, nombre, destino);
    }
    std::optional<std::string> leer(const std::string& id, const std::string& nombre) override { return real_->leer(id, nombre); }
    void eliminar(const std::string& id) override { real_->eliminar(id); }

private:
    std::unique_ptr<ClienteParStreamingHttp> real_;
};

// Un nodo de Streaming completo (sin FFMPEG): servicio, controlador con rutas internas y replicador.
struct Nodo {
    explicit Nodo(const std::string& nombre) : carpeta("nodo" + nombre), nombre(nombre) {
        servicio.configurarRedundancia(nombre, &par);
        controlador.configurarInternos(kToken, &replicador);
        controlador.registrarRutas(servidor.rutas());
        activo = std::make_unique<tecflix::pruebas::ServidorEnSegundoPlano>(servidor);
    }

    CarpetaTemporal carpeta;
    std::string nombre;
    GestorAlmacenamiento almacenamiento{carpeta.ruta()};
    NiceMock<MockClienteUsuarios> usuarios;
    NiceMock<MockClienteMetadata> metadata;
    NiceMock<MockTranscodificador> transcodificador;
    PoolTranscodificacion pool{1};
    ServicioStreaming servicio{almacenamiento, usuarios, metadata, transcodificador, pool, 1000};
    ServidorHttp servidor{"streaming-api", "2.0", "*", nombre};
    ParDiferido par;
    ReplicadorPaquetes replicador{almacenamiento, par, metadata, nombre};
    ControladorStreaming controlador{servicio, 1000};
    std::unique_ptr<tecflix::pruebas::ServidorEnSegundoPlano> activo;
};

class ReplicacionPaquetesTest : public ::testing::Test {
protected:
    Nodo a{"A"};
    Nodo b{"B"};

    void SetUp() override {
        a.par.conectar(b.activo->url());
        b.par.conectar(a.activo->url());
        fs::create_directories(a.carpeta.ruta() / kId);
        escribirPaqueteFalso({}, a.carpeta.ruta() / kId);
    }

    void TearDown() override {
        a.replicador.detener();
        b.replicador.detener();
    }
};

}  // namespace

TEST_F(ReplicacionPaquetesTest, ElParCopiaElPaqueteCompletoYLoAnotaEnMetadata) {
    EXPECT_CALL(b.metadata, actualizarProcesamiento(kId, TieneCampo("agregar_nodo", "B")));
    ASSERT_TRUE(b.replicador.copiar(kId));
    for (const char* nombre : {"manifest.mpd", "init-0.m4s", "seg-0-00001.m4s"}) {
        EXPECT_EQ(leerArchivo(b.carpeta.ruta() / kId / nombre), leerArchivo(a.carpeta.ruta() / kId / nombre)) << nombre;
    }
    EXPECT_TRUE(b.almacenamiento.paqueteCompleto(kId));
    EXPECT_TRUE(fs::is_empty(b.carpeta.ruta() / ".replicando"));

    // Repetir es idempotente: ya lo tiene completo, solo vuelve a anotar el nodo.
    EXPECT_CALL(b.metadata, actualizarProcesamiento(kId, TieneCampo("agregar_nodo", "B")))
        .WillOnce(::testing::Throw(ErrorApi(TipoError::ServicioNoDisponible, "metadata caído")));
    EXPECT_TRUE(b.replicador.copiar(kId));
}

TEST_F(ReplicacionPaquetesTest, UnPaqueteIncompletoNoSeCopia) {
    std::ofstream(a.carpeta.ruta() / kId / "original.mp4") << "todavía transcodificando";
    EXPECT_FALSE(b.replicador.copiar(kId));
    EXPECT_FALSE(fs::exists(b.carpeta.ruta() / kId));
    EXPECT_FALSE(b.replicador.copiar("no-es-un-id"));
}

TEST_F(ReplicacionPaquetesTest, AvisoPorHttpYCopiaEnSegundoPlano) {
    EXPECT_CALL(b.metadata, actualizarProcesamiento(kId, TieneCampo("agregar_nodo", "B")));
    b.replicador.iniciar();
    b.replicador.iniciar();  // no crea un segundo hilo
    a.par.avisarReplicar(kId);
    for (int i = 0; i < 400 && !b.almacenamiento.paqueteCompleto(kId); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_TRUE(b.almacenamiento.paqueteCompleto(kId));
    b.replicador.encolar("no-es-un-id");  // se ignora
    for (int i = 0; i < 400 && b.replicador.pendientes() > 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_EQ(b.replicador.pendientes(), 0u);
}

TEST_F(ReplicacionPaquetesTest, RutasInternasExigenTokenYValidan) {
    auto cliente = a.activo->cliente();
    const httplib::Headers interno{{"X-Token-Interno", kToken}};
    EXPECT_EQ(cliente->Get("/interno/videos/" + kId + "/paquete")->status, 401);
    auto paquete = cliente->Get("/interno/videos/" + kId + "/paquete", interno);
    ASSERT_EQ(paquete->status, 200);
    EXPECT_EQ(json::parse(paquete->body)["archivos"].size(), 3u);
    EXPECT_EQ(cliente->Get("/interno/videos/aaaaaaaaaaaaaaaaaaaaaaaa/paquete", interno)->status, 404);
    EXPECT_EQ(cliente->Get("/interno/videos/" + kId + "/archivos/original.mp4", interno)->status, 404);
    EXPECT_EQ(cliente->Get("/interno/videos/" + kId + "/archivos/seg-7-00001.m4s", interno)->status, 404);
    EXPECT_EQ(cliente->Post("/interno/videos/malo/replicar", interno, "", "application/json")->status, 404);

    // DELETE borra la carpeta local; 204 aunque ya no exista (19.3).
    b.par.eliminar(kId);
    EXPECT_FALSE(fs::exists(a.carpeta.ruta() / kId));
    EXPECT_EQ(cliente->Delete("/interno/videos/" + kId, interno)->status, 204);
}

TEST_F(ReplicacionPaquetesTest, ReproducirEnUnNodoQueTodaviaNoTieneLaCopia) {
    // B todavía no copió el paquete: sirve el segmento leyéndolo de A (19.2).
    ON_CALL(b.metadata, obtener(kId, 7)).WillByDefault(Return(infoVideo(kId, 7, "listo")));
    auto res = b.activo->cliente()->Get("/videos/" + kId + "/seg-0-00001.m4s", {{"X-Usuario-Id", "7"}});
    ASSERT_EQ(res->status, 200);
    EXPECT_EQ(res->body, "0123456789");
    // Con Range, igual que con un archivo local.
    res = b.activo->cliente()->Get("/videos/" + kId + "/seg-0-00001.m4s", {{"X-Usuario-Id", "7"}, {"Range", "bytes=2-4"}});
    EXPECT_EQ(res->status, 206);
    EXPECT_EQ(res->body, "234");
}

TEST(ReplicadorPaquetesFallas, ArchivoTruncadoOParCaidoNoDejanNadaAMedias) {
    CarpetaTemporal carpeta("fallas");
    GestorAlmacenamiento almacenamiento(carpeta.ruta());
    NiceMock<MockClienteParStreaming> par;
    NiceMock<MockClienteMetadata> metadata;
    ReplicadorPaquetes replicador(almacenamiento, par, metadata, "B");
    EXPECT_CALL(metadata, actualizarProcesamiento(_, _)).Times(0);

    const std::vector<ArchivoPaquete> lista = {{"manifest.mpd", 5}, {"seg-0-00001.m4s", 10}};
    ON_CALL(par, listarPaquete(kId)).WillByDefault(Return(lista));
    auto escribe = [](const std::string& contenido) {
        return Invoke([contenido](const std::string&, const std::string&, const fs::path& destino) {
            std::ofstream(destino, std::ios::binary) << contenido;
            return true;
        });
    };

    // Truncado: el segundo archivo llega con menos bytes.
    EXPECT_CALL(par, descargar(kId, _, _)).WillOnce(escribe("<MPD>")).WillOnce(escribe("0123"));
    EXPECT_FALSE(replicador.copiar(kId));
    EXPECT_FALSE(fs::exists(carpeta.ruta() / kId));
    EXPECT_TRUE(fs::is_empty(carpeta.ruta() / ".replicando"));

    // El par se cae a la mitad.
    EXPECT_CALL(par, descargar(kId, _, _)).WillOnce(escribe("<MPD>")).WillOnce(Return(false));
    EXPECT_FALSE(replicador.copiar(kId));
    EXPECT_FALSE(fs::exists(carpeta.ruta() / kId));

    // Un nombre que no es de un paquete DASH (path traversal) se rechaza.
    EXPECT_CALL(par, listarPaquete(kId)).WillOnce(Return(std::vector<ArchivoPaquete>{{"../../etc/passwd", 1}}));
    EXPECT_FALSE(replicador.copiar(kId));

    // Sin respuesta del par o lista vacía.
    EXPECT_CALL(par, listarPaquete(kId)).WillOnce(Return(std::nullopt)).WillOnce(Return(std::vector<ArchivoPaquete>{}));
    EXPECT_FALSE(replicador.copiar(kId));
    EXPECT_FALSE(replicador.copiar(kId));
}

TEST(ClienteParStreamingHttp, ParCaidoONombresInvalidos) {
    ClienteParStreamingHttp caido("http://127.0.0.1:1", kToken, std::chrono::seconds(1));
    CarpetaTemporal carpeta("cliente_par");
    EXPECT_FALSE(caido.listarPaquete(kId).has_value());
    EXPECT_FALSE(caido.descargar(kId, "manifest.mpd", carpeta.ruta() / "x"));
    EXPECT_FALSE(caido.leer(kId, "manifest.mpd").has_value());
    EXPECT_NO_THROW(caido.avisarReplicar(kId));
    EXPECT_NO_THROW(caido.eliminar(kId));
    // Ids y nombres inválidos ni siquiera se envían.
    EXPECT_FALSE(caido.listarPaquete("malo").has_value());
    EXPECT_FALSE(caido.descargar(kId, "../x", carpeta.ruta() / "x"));
    EXPECT_FALSE(caido.descargar(kId, "manifest.mpd", carpeta.ruta() / "no-existe" / "x"));
    EXPECT_FALSE(caido.leer("malo", "manifest.mpd").has_value());
    EXPECT_NO_THROW(caido.avisarReplicar("malo"));
    EXPECT_NO_THROW(caido.eliminar("malo"));
}

TEST(ClienteParStreamingHttp, RespuestasMalFormadas) {
    ServidorHttp falso("streaming-falso", "2.0", "*");
    falso.rutas().Get(R"(/interno/videos/(\w+)/paquete)", [](const httplib::Request& req, httplib::Response& res) {
        if (req.matches[1] == kId) return http::responderJson(res, 200, {{"archivos", json::array({{{"nombre", 3}}})}});
        http::responderJson(res, 200, {{"otra", "cosa"}});
    });
    pruebas::ServidorEnSegundoPlano activo(falso);
    ClienteParStreamingHttp cliente(activo.url(), kToken);
    EXPECT_FALSE(cliente.listarPaquete(kId).has_value());
    EXPECT_FALSE(cliente.listarPaquete("aaaaaaaaaaaaaaaaaaaaaaaa").has_value());
}

TEST(GestorAlmacenamientoV2, ReplicaTemporalesYAntiguedad) {
    CarpetaTemporal carpeta("almacen_v2");
    GestorAlmacenamiento almacenamiento(carpeta.ruta());
    EXPECT_THROW(almacenamiento.prepararReplica("malo"), ErrorApi);

    // Publicar una copia sobre un resto incompleto lo reemplaza.
    fs::create_directories(carpeta.ruta() / kId);
    std::ofstream(carpeta.ruta() / kId / "original.mp4") << "x";
    EXPECT_FALSE(almacenamiento.paqueteCompleto(kId));
    escribirPaqueteFalso({}, almacenamiento.prepararReplica(kId));
    almacenamiento.publicarReplica(kId);
    EXPECT_TRUE(almacenamiento.paqueteCompleto(kId));
    EXPECT_FALSE(fs::exists(carpeta.ruta() / kId / "original.mp4"));

    // Si ya hay un paquete completo, se queda ese y la copia se descarta.
    std::ofstream(almacenamiento.prepararReplica(kId) / "manifest.mpd") << "otra";
    almacenamiento.publicarReplica(kId);
    EXPECT_EQ(leerArchivo(carpeta.ruta() / kId / "manifest.mpd"), "<MPD></MPD>");
    EXPECT_TRUE(fs::is_empty(carpeta.ruta() / ".replicando"));

    EXPECT_EQ(almacenamiento.idsLocales(), std::vector<std::string>{kId});
    EXPECT_LT(almacenamiento.antiguedad(kId), std::chrono::seconds(60));
    envejecer(carpeta.ruta() / kId, std::chrono::minutes(20));
    EXPECT_GE(almacenamiento.antiguedad(kId), std::chrono::seconds(1100));

    // Temporales: solo los viejos.
    std::ofstream(carpeta.ruta() / ".subidas" / "vieja.part") << "x";
    std::ofstream(carpeta.ruta() / ".subidas" / "nueva.part") << "x";
    envejecer(carpeta.ruta() / ".subidas" / "vieja.part", std::chrono::minutes(90));
    fs::create_directories(carpeta.ruta() / ".replicando" / kId);
    envejecer(carpeta.ruta() / ".replicando" / kId, std::chrono::minutes(90));
    EXPECT_EQ(almacenamiento.limpiarTemporales(std::chrono::seconds(3600)), 2u);
    EXPECT_TRUE(fs::exists(carpeta.ruta() / ".subidas" / "nueva.part"));
    EXPECT_EQ(almacenamiento.archivosPaquete(kId).size(), 3u);
}

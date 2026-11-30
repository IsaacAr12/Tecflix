#include <gtest/gtest.h>
#include <zlib.h>

#include <chrono>
#include <cstdlib>
#include <thread>

#include "servidor_en_segundo_plano.hpp"
#include "tecflix/configuracion.hpp"
#include "tecflix/errores.hpp"
#include "tecflix/utilidades_http.hpp"

using namespace tecflix;
using nlohmann::json;

namespace {

class ServidorHttpTest : public ::testing::Test {
protected:
    ServidorHttp servidor{"servicio-prueba", "1.0", "http://localhost:5173"};
    bool mongoResponde = true;

    void SetUp() override {
        servidor.agregarVerificacionSalud("mongodb", [this] { return mongoResponde; });
        auto& rutas = servidor.rutas();
        rutas.Get("/error-api", [](const httplib::Request&, httplib::Response&) {
            throw ErrorApi(TipoError::Conflicto, "estado incorrecto");
        });
        rutas.Get("/error-interno", [](const httplib::Request&, httplib::Response&) {
            throw std::runtime_error("detalle secreto");
        });
        rutas.Get("/error-desconocido", [](const httplib::Request&, httplib::Response&) { throw 42; });
        rutas.Get("/dependencia-caida", [](const httplib::Request&, httplib::Response&) {
            throw ErrorApi(TipoError::ServicioNoDisponible, "mongo no responde");
        });
        rutas.Post("/eco", [](const httplib::Request& req, httplib::Response& res) {
            http::responderJson(res, 200, http::parsearObjetoJson(req.body));
        });
        rutas.set_payload_max_length(100);
    }

    static json cuerpo(const httplib::Result& res) { return json::parse(res->body); }
};

}  // namespace

TEST_F(ServidorHttpTest, SaludReportaDependencias) {
    pruebas::ServidorEnSegundoPlano activo(servidor);
    auto cliente = activo.cliente();
    auto res = cliente->Get("/salud");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);
    EXPECT_EQ(cuerpo(res), json({{"estado", "ok"},
                                  {"servicio", "servicio-prueba"},
                                  {"version", "1.0"},
                                  {"dependencias", {{"mongodb", "ok"}}}}));

    mongoResponde = false;
    res = cliente->Get("/salud");
    EXPECT_EQ(res->status, 503);
    EXPECT_EQ(cuerpo(res)["estado"], "degradado");
    EXPECT_EQ(cuerpo(res)["dependencias"]["mongodb"], "sin conexion");
}

TEST_F(ServidorHttpTest, UnaVerificacionQueLanzaCuentaComoCaida) {
    servidor.agregarVerificacionSalud("otra", []() -> bool { throw std::runtime_error("x"); });
    pruebas::ServidorEnSegundoPlano activo(servidor);
    auto res = activo.cliente()->Get("/salud");
    EXPECT_EQ(res->status, 503);
    EXPECT_EQ(cuerpo(res)["dependencias"]["otra"], "sin conexion");
}

TEST_F(ServidorHttpTest, CorsConElOrigenDeLaWeb) {
    pruebas::ServidorEnSegundoPlano activo(servidor);
    auto res = activo.cliente()->Options("/videos");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 204);
    EXPECT_EQ(res->get_header_value("Access-Control-Allow-Origin"), "http://localhost:5173");
    EXPECT_NE(res->get_header_value("Access-Control-Allow-Headers").find("X-Usuario-Id"), std::string::npos);
    EXPECT_EQ(res->get_header_value("Access-Control-Allow-Headers").find("X-Token-Interno"), std::string::npos);
}

TEST_F(ServidorHttpTest, TraduceExcepcionesAlFormatoDelSpec) {
    pruebas::ServidorEnSegundoPlano activo(servidor);
    auto cliente = activo.cliente();

    auto res = cliente->Get("/error-api");
    EXPECT_EQ(res->status, 409);
    EXPECT_EQ(cuerpo(res)["error"]["codigo"], "CONFLICTO");
    EXPECT_EQ(cuerpo(res)["error"]["mensaje"], "estado incorrecto");

    res = cliente->Get("/error-interno");
    EXPECT_EQ(res->status, 500);
    EXPECT_EQ(cuerpo(res)["error"]["codigo"], "ERROR_INTERNO");
    EXPECT_EQ(res->body.find("detalle secreto"), std::string::npos);  // el detalle no sale

    EXPECT_EQ(cliente->Get("/error-desconocido")->status, 500);
    EXPECT_EQ(cliente->Get("/dependencia-caida")->status, 502);
}

TEST_F(ServidorHttpTest, ErroresPropiosDeHttplibTambienSonJson) {
    pruebas::ServidorEnSegundoPlano activo(servidor);
    auto cliente = activo.cliente();

    auto res = cliente->Get("/no-existe");
    EXPECT_EQ(res->status, 404);
    EXPECT_EQ(cuerpo(res)["error"]["codigo"], "NO_ENCONTRADO");

    res = cliente->Post("/eco", std::string(200, 'x'), "application/json");
    EXPECT_EQ(res->status, 413);
    EXPECT_EQ(cuerpo(res)["error"]["codigo"], "ARCHIVO_DEMASIADO_GRANDE");

    res = cliente->Post("/eco", "[1]", "application/json");
    EXPECT_EQ(res->status, 400);
    EXPECT_EQ(cuerpo(res)["error"]["codigo"], "DATOS_INVALIDOS");

    res = cliente->Post("/eco", R"({"a":1})", "application/json");
    EXPECT_EQ(res->status, 200);

    // 405 de httplib (método no soportado) se reporta como error interno genérico.
    httplib::Request req;
    req.method = "BREW";
    req.path = "/salud";
    auto raro = cliente->send(req);
    ASSERT_TRUE(raro);
    EXPECT_GE(raro->status, 400);
}

// ---------------------------------------------------------------------------
// V2.0: nodo y dependencias secundarias en /salud (14.4), hilos (O5) y gzip (O7)
// ---------------------------------------------------------------------------

namespace {

std::string descomprimirGzip(const std::string& datos) {
    z_stream flujo{};
    inflateInit2(&flujo, 15 + 16);
    std::string salida(64 * 1024, '\0');
    flujo.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(datos.data()));
    flujo.avail_in = static_cast<uInt>(datos.size());
    flujo.next_out = reinterpret_cast<Bytef*>(salida.data());
    flujo.avail_out = static_cast<uInt>(salida.size());
    inflate(&flujo, Z_FINISH);
    salida.resize(flujo.total_out);
    inflateEnd(&flujo);
    return salida;
}

}  // namespace

TEST(ServidorHttpV2, SaludPublicaElNodoYSoloFallaPorDependenciasCriticas) {
    ServidorHttp servidor{"streaming-api", "2.0", "*", "B"};
    bool discoOk = true;
    servidor.agregarVerificacionSalud("almacenamiento", [&discoOk] { return discoOk; });
    servidor.agregarVerificacionSalud("ffmpeg", [] { return false; }, false);
    pruebas::ServidorEnSegundoPlano activo(servidor);
    auto cliente = activo.cliente();

    auto res = cliente->Get("/salud");
    EXPECT_EQ(res->status, 200);  // ffmpeg no es crítica: la instancia sigue sirviendo videos
    json cuerpo = json::parse(res->body);
    EXPECT_EQ(cuerpo["nodo"], "B");
    EXPECT_EQ(cuerpo["version"], "2.0");
    EXPECT_EQ(cuerpo["estado"], "degradado");
    EXPECT_EQ(cuerpo["dependencias"]["ffmpeg"], "sin conexion");

    discoOk = false;
    EXPECT_EQ(cliente->Get("/salud")->status, 503);
}

TEST(ServidorHttpV2, SaludIncluyeLosDatosExtraActuales) {
    ServidorHttp servidor{"user-api", "2.0", "*", "A"};
    std::string rol = "replica";
    servidor.agregarDatoSalud("rol", [&rol] { return nlohmann::json(rol); });
    pruebas::ServidorEnSegundoPlano activo(servidor);
    auto cliente = activo.cliente();
    EXPECT_EQ(json::parse(cliente->Get("/salud")->body)["rol"], "replica");
    rol = "primario";  // se evalúa en cada consulta
    EXPECT_EQ(json::parse(cliente->Get("/salud")->body)["rol"], "primario");
}

TEST(ServidorHttpV2, SinNodoNoSePublica) {
    ServidorHttp servidor{"metadata-api", "1.0", "*"};
    pruebas::ServidorEnSegundoPlano activo(servidor);
    EXPECT_FALSE(json::parse(activo.cliente()->Get("/salud")->body).contains("nodo"));
}

TEST(ServidorHttpV2, ComprimeSoloJsonGrandeSiElClienteAceptaGzip) {
    ServidorHttp servidor{"metadata-api", "2.0", "*"};
    const std::string texto(4000, 'a');
    servidor.rutas().Get("/grande", [&texto](const httplib::Request&, httplib::Response& res) {
        http::responderJson(res, 200, {{"texto", texto}});
    });
    servidor.rutas().Get("/pequeno", [](const httplib::Request&, httplib::Response& res) {
        http::responderJson(res, 200, {{"ok", true}});
    });
    servidor.rutas().Get("/binario", [&texto](const httplib::Request&, httplib::Response& res) {
        res.set_content(texto, "video/mp4");
    });
    pruebas::ServidorEnSegundoPlano activo(servidor);
    auto cliente = activo.cliente();
    cliente->set_decompress(false);  // se verifica el cuerpo gzip tal como llega
    const httplib::Headers aceptaGzip{{"Accept-Encoding", "gzip, deflate"}};

    // Apagada (valor por defecto, comportamiento de la V1.0): nunca comprime.
    auto res = cliente->Get("/grande", aceptaGzip);
    EXPECT_FALSE(res->has_header("Content-Encoding"));

    servidor.configurarCompresion(true);
    res = cliente->Get("/grande", aceptaGzip);
    ASSERT_TRUE(res) << httplib::to_string(res.error());
    ASSERT_EQ(res->get_header_value("Content-Encoding"), "gzip");
    EXPECT_LT(res->body.size(), texto.size() / 10);
    EXPECT_EQ(json::parse(descomprimirGzip(res->body))["texto"], texto);

    EXPECT_FALSE(cliente->Get("/grande")->has_header("Content-Encoding"));            // no lo pidió
    EXPECT_FALSE(cliente->Get("/pequeno", aceptaGzip)->has_header("Content-Encoding")); // < 1 KB
    EXPECT_FALSE(cliente->Get("/binario", aceptaGzip)->has_header("Content-Encoding")); // no es JSON
}

TEST(ServidorHttpV2, CompresionGzipValida) {
    std::string salida;
    ASSERT_TRUE(http::comprimirGzip("hola hola hola", salida));
    EXPECT_EQ(descomprimirGzip(salida), "hola hola hola");
}

TEST(ServidorHttpV2, ConfigurarHilosLimitaLasPeticionesSimultaneas) {
    ServidorHttp servidor{"user-api", "2.0", "*"};
    servidor.configurarHilos(0);  // 0 = valor por defecto de httplib, no cambia nada
    servidor.configurarHilos(1);
    servidor.rutas().Get("/lento", [](const httplib::Request&, httplib::Response& res) {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        res.status = 204;
    });
    pruebas::ServidorEnSegundoPlano activo(servidor);
    const auto inicio = std::chrono::steady_clock::now();
    std::thread otra([&activo] { activo.cliente()->Get("/lento"); });
    activo.cliente()->Get("/lento");
    otra.join();
    // Con un solo hilo, la segunda petición espera a que termine la primera.
    EXPECT_GE(std::chrono::steady_clock::now() - inicio, std::chrono::milliseconds(550));
}

TEST(ServidorHttpV2, OpcionesDelEntorno) {
    ServidorHttp servidor{"user-api", "2.0", "*"};
    setenv("HILOS_HTTP", "-1", 1);
    EXPECT_THROW(servidor.aplicarOpcionesDelEntorno(), ErrorConfiguracion);
    setenv("HILOS_HTTP", "4", 1);
    setenv("COMPRIMIR_RESPUESTAS", "0", 1);
    EXPECT_NO_THROW(servidor.aplicarOpcionesDelEntorno());
    unsetenv("HILOS_HTTP");
    unsetenv("COMPRIMIR_RESPUESTAS");
    EXPECT_NO_THROW(servidor.aplicarOpcionesDelEntorno());
}

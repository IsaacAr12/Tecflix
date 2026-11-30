#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

#include "servidor_en_segundo_plano.hpp"
#include "tecflix/cliente_http_interno.hpp"
#include "tecflix/configuracion.hpp"
#include "tecflix/utilidades_http.hpp"

using namespace tecflix;
using nlohmann::json;

namespace {

class ClienteHttpInternoTest : public ::testing::Test {
protected:
    ServidorHttp destino{"destino", "1.0", "*"};

    void SetUp() override {
        auto& rutas = destino.rutas();
        rutas.Get("/usuario", [](const httplib::Request& req, httplib::Response& res) {
            http::responderJson(res, 200, {{"usuario", req.get_header_value("X-Usuario-Id")}});
        });
        rutas.Post("/eco", [](const httplib::Request& req, httplib::Response& res) {
            http::responderJson(res, 201, http::parsearObjetoJson(req.body));
        });
        rutas.Patch("/eco", [](const httplib::Request& req, httplib::Response& res) {
            http::responderJson(res, 200, http::parsearObjetoJson(req.body));
        });
        rutas.Delete("/eco", [](const httplib::Request&, httplib::Response& res) { res.status = 204; });
    }
};

}  // namespace

TEST_F(ClienteHttpInternoTest, MetodosHttp) {
    pruebas::ServidorEnSegundoPlano activo(destino);
    ClienteHttpInterno cliente(activo.url(), "tok", "API de prueba", 2);
    EXPECT_EQ(cliente.nombreServicio(), "API de prueba");
    EXPECT_EQ(json::parse(cliente.get("/usuario", {{"X-Usuario-Id", "7"}}).body)["usuario"], "7");
    EXPECT_EQ(cliente.post("/eco", {{"a", 1}}).status, 201);
    EXPECT_EQ(json::parse(cliente.patch("/eco", {{"b", 2}}).body)["b"], 2);
    EXPECT_EQ(cliente.eliminar("/eco").status, 204);
}

TEST(ClienteHttpInterno, SinRespuestaEsServicioNoDisponible) {
    ClienteHttpInterno cliente("http://127.0.0.1:1", "tok", "API caída", 1);
    try {
        cliente.get("/x");
        FAIL();
    } catch (const ErrorApi& e) {
        EXPECT_EQ(e.tipo(), TipoError::ServicioNoDisponible);
        EXPECT_NE(std::string(e.what()).find("API caída no respondió"), std::string::npos);
    }
    EXPECT_THROW(cliente.post("/x", json::object()), ErrorApi);
    EXPECT_THROW(cliente.patch("/x", json::object()), ErrorApi);
    EXPECT_THROW(cliente.eliminar("/x"), ErrorApi);
}

TEST(ClienteHttpInterno, TraduceLasRespuestasDeError) {
    ClienteHttpInterno cliente("http://x", "tok", "API de usuarios");
    auto respuesta = [](int estado, const std::string& cuerpo) {
        httplib::Response r;
        r.status = estado;
        r.body = cuerpo;
        return r;
    };
    // Se conserva el codigo y el mensaje del SPEC que envía el otro API.
    ErrorApi cuota = cliente.errorDeRespuesta(
        respuesta(413, R"({"error":{"codigo":"CUOTA_EXCEDIDA","mensaje":"Sin espacio"}})"), "reservar");
    EXPECT_EQ(cuota.tipo(), TipoError::CuotaExcedida);
    EXPECT_STREQ(cuota.what(), "Sin espacio");

    ErrorApi grande = cliente.errorDeRespuesta(
        respuesta(413, R"({"error":{"codigo":"ARCHIVO_DEMASIADO_GRANDE","mensaje":"x"}})"), "op");
    EXPECT_EQ(grande.tipo(), TipoError::ArchivoDemasiadoGrande);

    // Sin cuerpo con formato del SPEC, el tipo sale del código HTTP.
    EXPECT_EQ(cliente.errorDeRespuesta(respuesta(400, "texto"), "op").tipo(), TipoError::DatosInvalidos);
    EXPECT_EQ(cliente.errorDeRespuesta(respuesta(403, ""), "op").tipo(), TipoError::SinPermiso);
    EXPECT_EQ(cliente.errorDeRespuesta(respuesta(404, ""), "op").tipo(), TipoError::NoEncontrado);
    EXPECT_EQ(cliente.errorDeRespuesta(respuesta(409, ""), "op").tipo(), TipoError::Conflicto);
    EXPECT_EQ(cliente.errorDeRespuesta(respuesta(413, ""), "op").tipo(), TipoError::CuotaExcedida);
    EXPECT_EQ(cliente.errorDeRespuesta(respuesta(418, R"({"error":{"codigo":"RARO"}})"), "op").tipo(),
              TipoError::ServicioNoDisponible);

    // Un 5xx del otro API es "servicio no disponible", aunque traiga un codigo.
    ErrorApi caido = cliente.errorDeRespuesta(
        respuesta(500, R"({"error":{"codigo":"DATOS_INVALIDOS","mensaje":"x"}})"), "op");
    EXPECT_EQ(caido.tipo(), TipoError::ServicioNoDisponible);
    EXPECT_NE(std::string(caido.what()).find("respondió 500"), std::string::npos);

    // 401 entre APIs = TOKEN_INTERNO mal configurado.
    EXPECT_EQ(cliente.errorDeRespuesta(respuesta(401, ""), "op").tipo(), TipoError::ErrorInterno);
}

// ---------------------------------------------------------------------------
// V2.0: failover entre URL (SPEC 15.3) y conexiones persistentes (O2)
// ---------------------------------------------------------------------------

namespace {

constexpr const char* kUrlCaida = "http://127.0.0.1:1";

// Servidor que cuenta las peticiones que recibe y anota el puerto de origen de cada una.
class ServidorContador {
public:
    explicit ServidorContador(int estadoRespuesta = 200, int demoraLentoMs = 1500) {
        auto& rutas = servidor.rutas();
        rutas.Get("/x", [this, estadoRespuesta](const httplib::Request& req, httplib::Response& res) {
            ++peticiones;
            ultimoPuerto = req.remote_port;
            http::responderJson(res, estadoRespuesta, {{"ok", true}});
        });
        rutas.Post("/x", [this](const httplib::Request&, httplib::Response& res) {
            ++peticiones;
            http::responderJson(res, 200, {{"ok", true}});
        });
        rutas.Patch("/x", [this](const httplib::Request&, httplib::Response& res) {
            ++peticiones;
            http::responderJson(res, 200, {{"ok", true}});
        });
        rutas.Delete("/x", [this](const httplib::Request&, httplib::Response& res) {
            ++peticiones;
            res.status = 204;
        });
        // Acepta la conexión pero tarda más que el timeout del cliente (1 s).
        auto lento = [this, demoraLentoMs](const httplib::Request&, httplib::Response& res) {
            ++peticiones;
            std::this_thread::sleep_for(std::chrono::milliseconds(demoraLentoMs));
            res.status = 204;
        };
        rutas.Get("/lento", lento);
        rutas.Post("/lento", lento);
        rutas.Patch("/lento", lento);
        activo = std::make_unique<pruebas::ServidorEnSegundoPlano>(servidor);
    }

    std::string url() const { return activo->url(); }

    ServidorHttp servidor{"contador", "2.0", "*"};
    std::atomic<int> peticiones{0};
    std::atomic<int> ultimoPuerto{0};
    std::unique_ptr<pruebas::ServidorEnSegundoPlano> activo;
};

ClienteHttpInterno::Opciones opciones(bool persistentes, ClienteHttpInterno::Reloj reloj = {}) {
    ClienteHttpInterno::Opciones o;
    o.timeoutSegundos = 1;
    o.conexionesPersistentes = persistentes;
    o.reloj = std::move(reloj);
    return o;
}

}  // namespace

TEST(ClienteHttpInternoFailover, SepararUrls) {
    EXPECT_EQ(ClienteHttpInterno::separarUrls("http://a:1"), (std::vector<std::string>{"http://a:1"}));
    EXPECT_EQ(ClienteHttpInterno::separarUrls(" http://a:1 , http://b:2,,"),
              (std::vector<std::string>{"http://a:1", "http://b:2"}));
    EXPECT_TRUE(ClienteHttpInterno::separarUrls(" , ").empty());
    EXPECT_THROW(ClienteHttpInterno(" , ", "tok", "API"), ErrorConfiguracion);
}

TEST(ClienteHttpInternoFailover, UnaUrlCaidaPasaALaSiguienteYLaRecuerda) {
    ServidorContador b;
    for (const bool persistentes : {false, true}) {
        ClienteHttpInterno cliente(std::string(kUrlCaida) + "," + b.url(), "tok", "API", opciones(persistentes));
        EXPECT_EQ(cliente.urls().size(), 2u);
        EXPECT_EQ(cliente.urlActiva(), kUrlCaida);
        EXPECT_EQ(cliente.get("/x").status, 200);
        EXPECT_EQ(cliente.urlActiva(), b.url());  // la siguiente petición va directo a B
        EXPECT_EQ(cliente.eliminar("/x").status, 204);
    }
    EXPECT_EQ(b.peticiones.load(), 4);
}

TEST(ClienteHttpInternoFailover, VuelveAProbarLaPrimeraDespuesDelPlazo) {
    ServidorContador b;
    auto tiempo = std::make_shared<std::chrono::steady_clock::time_point>(std::chrono::steady_clock::now());
    ClienteHttpInterno cliente(std::string(kUrlCaida) + "," + b.url(), "tok", "API",
                               opciones(false, [tiempo] { return *tiempo; }));
    cliente.get("/x");
    ASSERT_EQ(cliente.urlActiva(), b.url());

    *tiempo += std::chrono::seconds(29);
    EXPECT_EQ(cliente.urlActiva(), b.url());
    *tiempo += std::chrono::seconds(1);
    EXPECT_EQ(cliente.urlActiva(), kUrlCaida);  // pasaron 30 s: se vuelve a intentar la local

    // Sigue caída: la petición termina en B y el plazo vuelve a empezar.
    EXPECT_EQ(cliente.get("/x").status, 200);
    EXPECT_EQ(cliente.urlActiva(), b.url());
}

TEST(ClienteHttpInternoFailover, UnaRespuestaDeErrorNoCambiaDeUrl) {
    ServidorContador a(500);
    ServidorContador b;
    ClienteHttpInterno cliente(a.url() + "," + b.url(), "tok", "API", opciones(false));
    EXPECT_EQ(cliente.get("/x").status, 500);
    EXPECT_EQ(cliente.urlActiva(), a.url());
    EXPECT_EQ(b.peticiones.load(), 0);
}

TEST(ClienteHttpInternoFailover, TodasCaidasEsServicioNoDisponible) {
    ClienteHttpInterno cliente(std::string(kUrlCaida) + ",http://127.0.0.1:2", "tok", "API de prueba", opciones(true));
    try {
        cliente.get("/x");
        FAIL();
    } catch (const ErrorApi& e) {
        EXPECT_EQ(e.tipo(), TipoError::ServicioNoDisponible);
        EXPECT_NE(std::string(e.what()).find("127.0.0.1:2"), std::string::npos);
    }
}

TEST(ClienteHttpInternoFailover, PostYPatchSoloSeRepitenSiNoSeConecto) {
    ServidorContador b(200, 0);
    ClienteHttpInterno haciaCaida(std::string(kUrlCaida) + "," + b.url(), "tok", "API", opciones(false));
    // La conexión con la primera ni se abrió: el servidor no recibió nada, se puede repetir.
    EXPECT_EQ(haciaCaida.post("/x", json::object()).status, 200);
    EXPECT_EQ(b.peticiones.load(), 1);

    ServidorContador a;  // responde /lento después del timeout del cliente
    ClienteHttpInterno cliente(a.url() + "," + b.url(), "tok", "API", opciones(false));
    // La petición sí llegó a A (puede haberse aplicado): un POST o PATCH no se repite en B.
    EXPECT_THROW(cliente.post("/lento", json::object()), ErrorApi);
    EXPECT_THROW(cliente.patch("/lento", json::object()), ErrorApi);
    EXPECT_EQ(b.peticiones.load(), 1);
    // Un GET o un POST con X-Id-Operacion (idempotentes) sí se repiten.
    EXPECT_EQ(cliente.get("/lento").status, 204);
    EXPECT_EQ(cliente.post("/lento", json::object(), {{"X-Id-Operacion", "op-1"}}).status, 204);
    EXPECT_EQ(b.peticiones.load(), 3);
}

TEST(ClienteHttpInternoFailover, ConexionesPersistentesReutilizanElSocket) {
    ServidorContador destino;
    ClienteHttpInterno persistente(destino.url(), "tok", "API", opciones(true));
    persistente.get("/x");
    const int puerto = destino.ultimoPuerto.load();
    persistente.get("/x");
    EXPECT_EQ(destino.ultimoPuerto.load(), puerto);  // misma conexión TCP

    ClienteHttpInterno sinPersistencia(destino.url(), "tok", "API", opciones(false));
    sinPersistencia.get("/x");
    const int otroPuerto = destino.ultimoPuerto.load();
    sinPersistencia.get("/x");
    EXPECT_NE(destino.ultimoPuerto.load(), otroPuerto);  // una conexión nueva por llamada
}

TEST(ClienteHttpInternoFailover, ConexionPersistenteRotaSeReabre) {
    auto destino = std::make_unique<ServidorContador>();
    const std::string url = destino->url();
    ClienteHttpInterno cliente(url, "tok", "API", opciones(true));
    EXPECT_EQ(cliente.get("/x").status, 200);
    destino.reset();  // el servidor se detiene: la conexión guardada queda rota
    EXPECT_THROW(cliente.get("/x"), ErrorApi);
    ServidorContador nuevo;
    ClienteHttpInterno otro(nuevo.url(), "tok", "API", opciones(true));
    EXPECT_EQ(otro.get("/x").status, 200);
}

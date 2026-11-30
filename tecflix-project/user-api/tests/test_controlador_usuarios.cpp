#include <gtest/gtest.h>

#include "controlador_usuarios.hpp"
#include "hasher_falso.hpp"
#include "repositorio_en_memoria.hpp"
#include "servidor_en_segundo_plano.hpp"
#include "tecflix/errores.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;
using namespace tecflix::usuarios::pruebas;
using nlohmann::json;

namespace {

constexpr uint64_t kCuota = 1000;
const char* kToken = "token-de-prueba";

// Controlador real + servicio real + repositorio en memoria, probados por HTTP.
class ControladorUsuariosTest : public ::testing::Test {
protected:
    RepositorioEnMemoria repositorio;
    HasherFalso hasher;
    ServicioUsuarios servicio{repositorio, hasher, kCuota, [] { return 1700000000; }};
    ServidorHttp servidor{"user-api", "1.0", "http://localhost:5173"};
    ControladorUsuarios controlador{servicio, kToken};
    std::unique_ptr<tecflix::pruebas::ServidorEnSegundoPlano> activo;
    std::unique_ptr<httplib::Client> cliente;

    void SetUp() override {
        servidor.agregarVerificacionSalud("almacenamiento", [this] { return servicio.almacenamientoDisponible(); });
        controlador.registrarRutas(servidor.rutas());
        activo = std::make_unique<tecflix::pruebas::ServidorEnSegundoPlano>(servidor);
        cliente = activo->cliente();
    }

    static httplib::Headers usuario(const std::string& id) { return {{"X-Usuario-Id", id}}; }
    static httplib::Headers interno() { return {{"X-Token-Interno", kToken}}; }
    static json cuerpo(const httplib::Result& res) { return json::parse(res->body); }
    static std::string codigo(const httplib::Result& res) { return cuerpo(res)["error"]["codigo"]; }

    static json datos(const std::string& nombre) {
        return {{"nombre_usuario", nombre}, {"email", nombre + "@correo.com"}, {"clave", "clave-segura-1"}};
    }

    httplib::Result registrar(const std::string& nombre) {
        return cliente->Post("/usuarios", datos(nombre).dump(), "application/json");
    }
    httplib::Result enviarJson(const char* metodo, const std::string& ruta, const json& datos, httplib::Headers cabeceras = {}) {
        const std::string texto = datos.dump();
        if (std::string(metodo) == "PUT") return cliente->Put(ruta, cabeceras, texto, "application/json");
        return cliente->Post(ruta, cabeceras, texto, "application/json");
    }
};

}  // namespace

TEST_F(ControladorUsuariosTest, Salud) {
    auto res = cliente->Get("/salud");

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);
    EXPECT_EQ(cuerpo(res)["servicio"], "user-api");
    EXPECT_EQ(cuerpo(res)["dependencias"]["almacenamiento"], "ok");

    repositorio.simularFalloDeDisco(true);
    res = cliente->Get("/salud");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 503);
    EXPECT_EQ(cuerpo(res)["estado"], "degradado");
}

// ---------------------------------------------------------------- registro

TEST_F(ControladorUsuariosTest, RegistrarResponde201ConElUsuarioSinCredenciales) {
    auto res = registrar("ana");

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 201);
    const json usuario = cuerpo(res);
    EXPECT_EQ(usuario["id"], 1);
    EXPECT_EQ(usuario["nombre_usuario"], "ana");
    EXPECT_EQ(usuario["email"], "ana@correo.com");
    EXPECT_EQ(usuario["cuota_bytes"], kCuota);
    EXPECT_EQ(usuario["usado_bytes"], 0);
    EXPECT_EQ(usuario["disponible_bytes"], kCuota);
    for (const char* secreto : {"clave", "hash", "hash_clave", "sal", "credenciales"}) {
        EXPECT_FALSE(usuario.contains(secreto)) << secreto;
    }
    EXPECT_EQ(res->body.find("clave-segura-1"), std::string::npos);
}

TEST_F(ControladorUsuariosTest, RegistrarNoNecesitaEncabezados) {
    // Es público: no pide X-Usuario-Id ni token.
    EXPECT_EQ(registrar("ana")->status, 201);
}

TEST_F(ControladorUsuariosTest, RegistrarConDatosInvalidosResponde400) {
    auto res = cliente->Post("/usuarios", "esto no es json", "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 400);
    EXPECT_EQ(codigo(res), "DATOS_INVALIDOS");

    EXPECT_EQ(codigo(cliente->Post("/usuarios", "[1,2]", "application/json")), "DATOS_INVALIDOS");
    EXPECT_EQ(codigo(cliente->Post("/usuarios", "{}", "application/json")), "DATOS_INVALIDOS");

    json conCuota = datos("ana");
    conCuota["cuota_bytes"] = 999999999;
    res = cliente->Post("/usuarios", conCuota.dump(), "application/json");
    EXPECT_EQ(res->status, 400) << "no se puede elegir la cuota al registrarse";
}

TEST_F(ControladorUsuariosTest, RegistrarRepetidoResponde409) {
    ASSERT_EQ(registrar("ana")->status, 201);

    auto res = registrar("ana");

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 409);
    EXPECT_EQ(codigo(res), "CONFLICTO");
}

// ---------------------------------------------------------------- login

TEST_F(ControladorUsuariosTest, LoginCorrectoDevuelveElUsuario) {
    registrar("ana");

    auto res = cliente->Post("/usuarios/login", json{{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}}.dump(), "application/json");

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);
    EXPECT_EQ(cuerpo(res)["id"], 1);
    EXPECT_FALSE(cuerpo(res).contains("hash"));
}

TEST_F(ControladorUsuariosTest, LoginIncorrectoResponde401) {
    registrar("ana");

    auto claveMala = cliente->Post("/usuarios/login", json{{"nombre_usuario", "ana"}, {"clave", "equivocada-123"}}.dump(), "application/json");
    auto sinUsuario = cliente->Post("/usuarios/login", json{{"nombre_usuario", "nadie"}, {"clave", "equivocada-123"}}.dump(), "application/json");

    ASSERT_TRUE(claveMala);
    ASSERT_TRUE(sinUsuario);
    EXPECT_EQ(claveMala->status, 401);
    EXPECT_EQ(codigo(claveMala), "NO_AUTENTICADO");
    EXPECT_EQ(sinUsuario->status, 401);
    EXPECT_EQ(sinUsuario->body, claveMala->body) << "la respuesta no revela si el usuario existe";
}

TEST_F(ControladorUsuariosTest, LoginConCuerpoInvalidoResponde400) {
    EXPECT_EQ(cliente->Post("/usuarios/login", "basura", "application/json")->status, 400);
    EXPECT_EQ(cliente->Post("/usuarios/login", "{}", "application/json")->status, 400);
}

// ---------------------------------------------------------------- GET /usuarios/{id}

TEST_F(ControladorUsuariosTest, ObtenerComoElPropioUsuario) {
    registrar("ana");

    auto res = cliente->Get("/usuarios/1", usuario("1"));

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);
    EXPECT_EQ(cuerpo(res)["nombre_usuario"], "ana");  // lo que Streaming copia como autor_nombre
}

TEST_F(ControladorUsuariosTest, ObtenerComoApiInterno) {
    registrar("ana");

    auto res = cliente->Get("/usuarios/1", interno());

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);
    EXPECT_EQ(cuerpo(res)["id"], 1);
}

TEST_F(ControladorUsuariosTest, ObtenerSinIdentificarseResponde401) {
    registrar("ana");

    auto sinNada = cliente->Get("/usuarios/1");
    auto idInvalido = cliente->Get("/usuarios/1", usuario("abc"));
    auto tokenMalo = cliente->Get("/usuarios/1", {{"X-Token-Interno", "otro-token"}});

    EXPECT_EQ(sinNada->status, 401);
    EXPECT_EQ(codigo(sinNada), "NO_AUTENTICADO");
    EXPECT_EQ(idInvalido->status, 401);
    EXPECT_EQ(tokenMalo->status, 401) << "un token incorrecto no sirve y no hay X-Usuario-Id";
}

TEST_F(ControladorUsuariosTest, ObtenerConTokenMaloPeroConSuPropioIdFunciona) {
    registrar("ana");

    auto res = cliente->Get("/usuarios/1", {{"X-Token-Interno", "otro-token"}, {"X-Usuario-Id", "1"}});

    EXPECT_EQ(res->status, 200);
}

TEST_F(ControladorUsuariosTest, ObtenerAOtroUsuarioResponde403) {
    registrar("ana");
    registrar("beto");

    auto res = cliente->Get("/usuarios/1", usuario("2"));

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 403);
    EXPECT_EQ(codigo(res), "SIN_PERMISO");
}

TEST_F(ControladorUsuariosTest, ObtenerUnIdInexistenteResponde404) {
    auto res = cliente->Get("/usuarios/99", interno());

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 404);
    EXPECT_EQ(codigo(res), "NO_ENCONTRADO");
}

TEST_F(ControladorUsuariosTest, UnIdMalFormadoResponde400) {
    for (const char* id : {"abc", "0", "-1", "4294967296", "1.5", "1e3", "login"}) {
        auto res = cliente->Get(std::string("/usuarios/") + id, interno());
        ASSERT_TRUE(res) << id;
        EXPECT_EQ(res->status, 400) << id;
        EXPECT_EQ(codigo(res), "DATOS_INVALIDOS") << id;
    }
}

TEST_F(ControladorUsuariosTest, ElIdMaximoEsValido) {
    auto res = cliente->Get("/usuarios/4294967295", interno());

    EXPECT_EQ(res->status, 404);  // el formato es válido; simplemente no existe
}

// ---------------------------------------------------------------- cuota

TEST_F(ControladorUsuariosTest, CuotaDelPropioUsuarioYDeUnApiInterno) {
    registrar("ana");

    for (const auto& cabeceras : {usuario("1"), interno()}) {
        auto res = cliente->Get("/usuarios/1/cuota", cabeceras);
        ASSERT_TRUE(res);
        EXPECT_EQ(res->status, 200);
        EXPECT_EQ(cuerpo(res), (json{{"cuota_bytes", kCuota}, {"usado_bytes", 0}, {"disponible_bytes", kCuota}}));
    }
}

TEST_F(ControladorUsuariosTest, CuotaDeOtroUsuarioOSinIdentificarse) {
    registrar("ana");
    registrar("beto");

    EXPECT_EQ(cliente->Get("/usuarios/1/cuota", usuario("2"))->status, 403);
    EXPECT_EQ(cliente->Get("/usuarios/1/cuota")->status, 401);
    EXPECT_EQ(cliente->Get("/usuarios/x/cuota", interno())->status, 400);
    EXPECT_EQ(cliente->Get("/usuarios/99/cuota", interno())->status, 404);
}

// ---------------------------------------------------------------- uso

TEST_F(ControladorUsuariosTest, UsoReservaYDevuelveLaCuota) {
    registrar("ana");

    auto res = enviarJson("POST", "/usuarios/1/uso", {{"delta_bytes", 400}}, interno());

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);
    EXPECT_EQ(cuerpo(res), (json{{"cuota_bytes", kCuota}, {"usado_bytes", 400}, {"disponible_bytes", 600}}));
    EXPECT_EQ(cuerpo(cliente->Get("/usuarios/1/cuota", usuario("1")))["usado_bytes"], 400);
}

TEST_F(ControladorUsuariosTest, UsoLiberaConUnDeltaNegativo) {
    registrar("ana");
    enviarJson("POST", "/usuarios/1/uso", {{"delta_bytes", 400}}, interno());

    auto res = enviarJson("POST", "/usuarios/1/uso", {{"delta_bytes", -150}}, interno());

    EXPECT_EQ(cuerpo(res)["usado_bytes"], 250);
}

TEST_F(ControladorUsuariosTest, UsoQueSuperaLaCuotaResponde413) {
    registrar("ana");

    auto res = enviarJson("POST", "/usuarios/1/uso", {{"delta_bytes", kCuota + 1}}, interno());

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 413);
    EXPECT_EQ(codigo(res), "CUOTA_EXCEDIDA");
    EXPECT_EQ(cuerpo(cliente->Get("/usuarios/1/cuota", usuario("1")))["usado_bytes"], 0);
}

TEST_F(ControladorUsuariosTest, UsoEsSoloInterno) {
    registrar("ana");
    const json delta = {{"delta_bytes", 10}};

    auto sinNada = enviarJson("POST", "/usuarios/1/uso", delta);
    auto comoUsuario = enviarJson("POST", "/usuarios/1/uso", delta, usuario("1"));
    auto tokenMalo = enviarJson("POST", "/usuarios/1/uso", delta, {{"X-Token-Interno", "otro-token"}});

    EXPECT_EQ(sinNada->status, 401);
    EXPECT_EQ(codigo(sinNada), "NO_AUTENTICADO");
    EXPECT_EQ(comoUsuario->status, 401) << "un usuario no puede cambiarse su propio uso de cuota";
    EXPECT_EQ(tokenMalo->status, 401);
    EXPECT_EQ(cuerpo(cliente->Get("/usuarios/1/cuota", usuario("1")))["usado_bytes"], 0);
}

TEST_F(ControladorUsuariosTest, UsoValidaElCuerpo) {
    registrar("ana");

    for (const char* texto : {"{}", "[]", "no-es-json", R"({"delta_bytes": "10"})", R"({"delta_bytes": 1.5})",
                              R"({"delta_bytes": null})", R"({"delta_bytes": 10, "otro": 1})",
                              R"({"delta_bytes": 9223372036854775808})", R"({"delta_bytes": 18446744073709551615})"}) {
        auto res = cliente->Post("/usuarios/1/uso", interno(), texto, "application/json");
        ASSERT_TRUE(res) << texto;
        EXPECT_EQ(res->status, 400) << texto;
        EXPECT_EQ(codigo(res), "DATOS_INVALIDOS") << texto;
    }
}

TEST_F(ControladorUsuariosTest, UsoAceptaLosExtremosDeInt64) {
    registrar("ana");

    EXPECT_EQ(cliente->Post("/usuarios/1/uso", interno(), R"({"delta_bytes": 9223372036854775807})", "application/json")->status, 413);
    EXPECT_EQ(cliente->Post("/usuarios/1/uso", interno(), R"({"delta_bytes": -9223372036854775808})", "application/json")->status, 200);
}

TEST_F(ControladorUsuariosTest, UsoDeUnUsuarioInexistenteResponde404) {
    EXPECT_EQ(enviarJson("POST", "/usuarios/99/uso", {{"delta_bytes", 1}}, interno())->status, 404);
    EXPECT_EQ(enviarJson("POST", "/usuarios/abc/uso", {{"delta_bytes", 1}}, interno())->status, 400);
}

// ---------------------------------------------------------------- PUT

TEST_F(ControladorUsuariosTest, ActualizarCambiaElEmail) {
    registrar("ana");

    auto res = enviarJson("PUT", "/usuarios/1", {{"email", "nuevo@correo.com"}}, usuario("1"));

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);
    EXPECT_EQ(cuerpo(res)["email"], "nuevo@correo.com");
    EXPECT_EQ(cuerpo(cliente->Get("/usuarios/1", usuario("1")))["email"], "nuevo@correo.com");
}

TEST_F(ControladorUsuariosTest, ActualizarCambiaLaClave) {
    registrar("ana");

    auto res = enviarJson("PUT", "/usuarios/1", {{"clave", "otra-clave-nueva"}, {"clave_actual", "clave-segura-1"}}, usuario("1"));

    EXPECT_EQ(res->status, 200);
    EXPECT_EQ(cliente->Post("/usuarios/login", json{{"nombre_usuario", "ana"}, {"clave", "otra-clave-nueva"}}.dump(), "application/json")->status, 200);
    EXPECT_EQ(cliente->Post("/usuarios/login", json{{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}}.dump(), "application/json")->status, 401);
}

TEST_F(ControladorUsuariosTest, ActualizarConClaveActualIncorrectaResponde401) {
    registrar("ana");

    auto res = enviarJson("PUT", "/usuarios/1", {{"clave", "otra-clave-nueva"}, {"clave_actual", "equivocada-123"}}, usuario("1"));

    EXPECT_EQ(res->status, 401);
    EXPECT_EQ(codigo(res), "NO_AUTENTICADO");
}

TEST_F(ControladorUsuariosTest, ActualizarErroresDeValidacionYPermiso) {
    registrar("ana");
    registrar("beto");

    EXPECT_EQ(enviarJson("PUT", "/usuarios/1", json::object(), usuario("1"))->status, 400);
    EXPECT_EQ(enviarJson("PUT", "/usuarios/1", {{"nombre_usuario", "otro"}}, usuario("1"))->status, 400);
    EXPECT_EQ(enviarJson("PUT", "/usuarios/1", {{"cuota_bytes", 5}, {"email", "x@correo.com"}}, usuario("1"))->status, 400);
    EXPECT_EQ(enviarJson("PUT", "/usuarios/1", {{"email", "beto@correo.com"}}, usuario("1"))->status, 409);
    EXPECT_EQ(enviarJson("PUT", "/usuarios/1", {{"email", "x@correo.com"}}, usuario("2"))->status, 403);
    EXPECT_EQ(enviarJson("PUT", "/usuarios/1", {{"email", "x@correo.com"}})->status, 401);
    EXPECT_EQ(enviarJson("PUT", "/usuarios/zzz", {{"email", "x@correo.com"}}, usuario("1"))->status, 400);
    EXPECT_EQ(enviarJson("PUT", "/usuarios/99", {{"email", "x@correo.com"}}, usuario("99"))->status, 404);
}

TEST_F(ControladorUsuariosTest, ActualizarConUnTokenInternoValidoResponde403) {
    registrar("ana");

    auto res = enviarJson("PUT", "/usuarios/1", {{"email", "x@correo.com"}}, interno());

    EXPECT_EQ(res->status, 403);
    EXPECT_EQ(codigo(res), "SIN_PERMISO");
}

TEST_F(ControladorUsuariosTest, ActualizarConCuerpoQueNoEsJsonResponde400) {
    registrar("ana");

    auto res = cliente->Put("/usuarios/1", usuario("1"), "no-es-json", "application/json");

    EXPECT_EQ(res->status, 400);
}

// ---------------------------------------------------------------- DELETE

TEST_F(ControladorUsuariosTest, EliminarResponde204YElUsuarioDejaDeExistir) {
    registrar("ana");

    auto res = cliente->Delete("/usuarios/1", usuario("1"));

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 204);
    EXPECT_TRUE(res->body.empty());
    EXPECT_EQ(cliente->Get("/usuarios/1", interno())->status, 404);
    EXPECT_EQ(cliente->Delete("/usuarios/1", usuario("1"))->status, 404);
    EXPECT_EQ(cliente->Post("/usuarios/login", json{{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}}.dump(), "application/json")->status, 401);
    EXPECT_EQ(registrar("ana")->status, 201) << "el nombre quedó libre";
}

TEST_F(ControladorUsuariosTest, EliminarConVideosResponde409) {
    registrar("ana");
    enviarJson("POST", "/usuarios/1/uso", {{"delta_bytes", 10}}, interno());

    auto res = cliente->Delete("/usuarios/1", usuario("1"));

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 409);
    EXPECT_EQ(codigo(res), "CONFLICTO");
    EXPECT_EQ(cliente->Get("/usuarios/1", usuario("1"))->status, 200);
}

TEST_F(ControladorUsuariosTest, EliminarErroresDeIdentidadYPermiso) {
    registrar("ana");
    registrar("beto");

    EXPECT_EQ(cliente->Delete("/usuarios/1")->status, 401);
    EXPECT_EQ(cliente->Delete("/usuarios/1", usuario("2"))->status, 403);
    EXPECT_EQ(cliente->Delete("/usuarios/1", interno())->status, 403);
    EXPECT_EQ(cliente->Delete("/usuarios/x", usuario("1"))->status, 400);
    EXPECT_EQ(cliente->Get("/usuarios/1", usuario("1"))->status, 200);
}

// ---------------------------------------------------------------- errores y CORS

TEST_F(ControladorUsuariosTest, UnFalloDelAlmacenamientoResponde500SinDetalles) {
    registrar("ana");
    repositorio.simularFalloDeDisco(true);

    auto res = cliente->Get("/usuarios/1", usuario("1"));

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 500);
    EXPECT_EQ(codigo(res), "ERROR_INTERNO");
    EXPECT_EQ(res->body.find("disco roto"), std::string::npos) << "el detalle va al log, no a la respuesta";
}

TEST_F(ControladorUsuariosTest, ResponderAlPreflightDeCors) {
    auto res = cliente->Options("/usuarios/1", {{"Origin", "http://localhost:5173"}, {"Access-Control-Request-Method", "PUT"}});

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 204);
    EXPECT_EQ(res->get_header_value("Access-Control-Allow-Origin"), "http://localhost:5173");
    EXPECT_NE(res->get_header_value("Access-Control-Allow-Headers").find("X-Usuario-Id"), std::string::npos);
    EXPECT_NE(res->get_header_value("Access-Control-Allow-Methods").find("DELETE"), std::string::npos);
}

TEST_F(ControladorUsuariosTest, UnaRutaQueNoExisteResponde404ConElFormatoDelSpec) {
    auto res = cliente->Get("/otra-cosa");

    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 404);
    EXPECT_EQ(codigo(res), "NO_ENCONTRADO");
}

// ---------------------------------------------------------------- V2.0 (SPEC 17), una sola instancia

TEST_F(ControladorUsuariosTest, SinReplicacionLaInstanciaSiempreEsLaQueEscribe) {
    auto res = cliente->Get("/salud/escritura");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);
    EXPECT_EQ(cuerpo(res)["rol"], "primario");
}

TEST_F(ControladorUsuariosTest, SinReplicacionLosEndpointsInternosNoExisten) {
    EXPECT_EQ(cliente->Post("/interno/replicacion", interno(), "{}", "application/json")->status, 404);
    EXPECT_EQ(cliente->Get("/interno/instantanea", interno())->status, 404);
    EXPECT_EQ(cliente->Post("/interno/instantanea/confirmar", interno(), "{}", "application/json")->status, 404);
    EXPECT_EQ(cliente->Post("/interno/replicacion", "{}", "application/json")->status, 401);
}

TEST_F(ControladorUsuariosTest, UsoConElMismoIdOperacionSeAplicaUnaSolaVez) {
    registrar("ana");
    httplib::Headers cabeceras = interno();
    cabeceras.emplace("X-Id-Operacion", "6f1c-reserva");

    auto primera = enviarJson("POST", "/usuarios/1/uso", {{"delta_bytes", 300}}, cabeceras);
    auto reintento = enviarJson("POST", "/usuarios/1/uso", {{"delta_bytes", 300}}, cabeceras);

    ASSERT_TRUE(primera && reintento);
    EXPECT_EQ(primera->status, 200);
    EXPECT_EQ(reintento->status, 200);
    EXPECT_EQ(cuerpo(reintento), cuerpo(primera));
    EXPECT_EQ(cuerpo(reintento)["usado_bytes"], 300);
    EXPECT_EQ(repositorio.obtenerPorId(1)->usadoBytes, 300u);

    // Sin el encabezado se aplica cada vez, como en la V1.0.
    enviarJson("POST", "/usuarios/1/uso", {{"delta_bytes", 100}}, interno());
    enviarJson("POST", "/usuarios/1/uso", {{"delta_bytes", 100}}, interno());
    EXPECT_EQ(repositorio.obtenerPorId(1)->usadoBytes, 500u);
}

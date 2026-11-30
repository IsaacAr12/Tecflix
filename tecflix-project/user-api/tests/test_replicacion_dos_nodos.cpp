// Prueba de integración de la SPEC 17: dos instancias completas de Usuarios (archivos reales en
// carpetas temporales, servidor HTTP real, ClienteParHttp real) que comparten un almacén de
// liderazgo en memoria. Escribir en una, leer en la otra, caída del primario, cambio de líder,
// resincronización y cuota con reintentos del mismo X-Id-Operacion.
#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "almacen_liderazgo_memoria.hpp"
#include "carpeta_temporal.hpp"
#include "cliente_par.hpp"
#include "controlador_usuarios.hpp"
#include "hasher_falso.hpp"
#include "registro_usuario.hpp"
#include "replicador.hpp"
#include "repositorio_archivo.hpp"
#include "servidor_en_segundo_plano.hpp"
#include "tecflix/utilidades_http.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;
using namespace tecflix::usuarios::pruebas;
using nlohmann::json;
using std::chrono::seconds;

namespace {

constexpr const char* kToken = "token-de-prueba";
constexpr uint64_t kCuota = 1000;

// La URL del par solo se conoce cuando su servidor ya escucha; hasta entonces "no responde".
class ParDiferido : public IClientePar {
public:
    void conectar(const std::string& url) { real_ = std::make_unique<ClienteParHttp>(url, kToken); }
    void desconectar() { real_.reset(); }

    ResultadoReplicacion enviarReplicacion(const json& mensaje) override {
        return real_ ? real_->enviarReplicacion(mensaje) : ResultadoReplicacion::Fallo;
    }
    std::optional<json> pedirInstantanea() override { return real_ ? real_->pedirInstantanea() : std::nullopt; }
    bool confirmarInstantanea(const std::string& nodo, uint64_t secuencia) override {
        return real_ ? real_->confirmarInstantanea(nodo, secuencia) : false;
    }

private:
    std::unique_ptr<ClienteParHttp> real_;
};

GestorLiderazgo::Opciones opcionesLiderazgo(RelojManual& reloj) {
    GestorLiderazgo::Opciones opciones;
    opciones.reloj = reloj.funcion();
    return opciones;
}

// Una instancia de Usuarios como la arma main.cpp, sobre una carpeta que sobrevive a la instancia.
struct Instancia {
    Instancia(const std::string& carpeta, const std::string& nodo, const std::string& par,
              AlmacenLiderazgoMemoria& almacen, RelojManual& reloj)
        : repositorio(carpeta),
          gestor(almacen, nodo, par, opcionesLiderazgo(reloj)),
          replicador(gestor, clientePar, servicio, repositorio, carpeta),
          servidor("user-api", "2.0", "*", nodo),
          controlador(servicio, kToken, &replicador) {
        servidor.agregarVerificacionSalud("almacenamiento", [this] { return servicio.almacenamientoDisponible(); });
        servidor.agregarDatoSalud("rol", [this] { return gestor.rol(); });
        controlador.registrarRutas(servidor.rutas());
        activo = std::make_unique<tecflix::pruebas::ServidorEnSegundoPlano>(servidor);
        gestor.arrancar();
    }

    std::unique_ptr<httplib::Client> cliente() const { return activo->cliente(); }

    RepositorioArchivo repositorio;
    HasherFalso hasher;
    ServicioUsuarios servicio{repositorio, hasher, kCuota, [] { return 1700000000; }};
    GestorLiderazgo gestor;
    ParDiferido clientePar;
    Replicador replicador;
    ServidorHttp servidor;
    ControladorUsuarios controlador;
    std::unique_ptr<tecflix::pruebas::ServidorEnSegundoPlano> activo;
};

class ReplicacionDosNodosTest : public ::testing::Test {
protected:
    RelojManual reloj;
    AlmacenLiderazgoMemoria almacen{reloj};
    CarpetaTemporal carpetaA;
    CarpetaTemporal carpetaB;
    std::unique_ptr<Instancia> a;
    std::unique_ptr<Instancia> b;

    void SetUp() override {
        a = std::make_unique<Instancia>(carpetaA.ruta().string(), "A", "B", almacen, reloj);
        b = std::make_unique<Instancia>(carpetaB.ruta().string(), "B", "A", almacen, reloj);
        a->clientePar.conectar(b->activo->url());
        b->clientePar.conectar(a->activo->url());
        ASSERT_TRUE(a->gestor.esPrimario());
        ASSERT_TRUE(b->replicador.resincronizar());
    }

    static json datos(const std::string& nombre) {
        return {{"nombre_usuario", nombre}, {"email", nombre + "@correo.com"}, {"clave", "clave-segura-1"}};
    }
    static httplib::Result registrar(Instancia& instancia, const std::string& nombre) {
        return instancia.cliente()->Post("/usuarios", datos(nombre).dump(), "application/json");
    }
    static json cuerpo(const httplib::Result& res) { return json::parse(res->body); }
};

}  // namespace

TEST_F(ReplicacionDosNodosTest, EscribirEnElPrimarioYLeerEnLaReplica) {
    auto res = registrar(*a, "ana");
    ASSERT_EQ(res->status, 201);
    const int id = cuerpo(res)["id"];

    auto lectura = b->cliente()->Get("/usuarios/" + std::to_string(id), {{"X-Usuario-Id", std::to_string(id)}});
    ASSERT_EQ(lectura->status, 200);
    EXPECT_EQ(cuerpo(lectura)["nombre_usuario"], "ana");
    auto login = b->cliente()->Post("/usuarios/login", R"({"nombre_usuario":"ana","clave":"clave-segura-1"})",
                                    "application/json");
    EXPECT_EQ(login->status, 200);

    // La réplica rechaza escrituras con 503 NO_ES_PRIMARIO: HAProxy la reintenta en el primario.
    auto rechazada = registrar(*b, "beto");
    EXPECT_EQ(rechazada->status, 503);
    EXPECT_EQ(cuerpo(rechazada)["error"]["codigo"], "NO_ES_PRIMARIO");
}

TEST_F(ReplicacionDosNodosTest, SaludDeEscrituraYRolParaHaproxy) {
    EXPECT_EQ(a->cliente()->Get("/salud/escritura")->status, 200);
    EXPECT_EQ(b->cliente()->Get("/salud/escritura")->status, 503);
    EXPECT_EQ(cuerpo(a->cliente()->Get("/salud"))["rol"], "primario");
    EXPECT_EQ(cuerpo(b->cliente()->Get("/salud"))["rol"], "replica");
    EXPECT_EQ(cuerpo(b->cliente()->Get("/salud"))["nodo"], "B");
}

TEST_F(ReplicacionDosNodosTest, CuotaConReintentosDelMismoIdOperacionSeCuentaUnaVez) {
    const int id = cuerpo(registrar(*a, "ana"))["id"];
    const std::string ruta = "/usuarios/" + std::to_string(id) + "/uso";

    // 8 hilos repiten la misma reserva (como los reintentos de Streaming): se aplica una sola vez.
    std::vector<std::thread> hilos;
    for (int i = 0; i < 8; ++i) {
        hilos.emplace_back([&] {
            auto res = a->cliente()->Post(ruta, {{"X-Token-Interno", kToken}, {"X-Id-Operacion", "op-unica"}},
                                          R"({"delta_bytes":100})", "application/json");
            EXPECT_EQ(res->status, 200);
            EXPECT_EQ(json::parse(res->body)["usado_bytes"], 100);
        });
    }
    for (auto& hilo : hilos) hilo.join();

    // Reservas distintas que juntas superan la cuota: nunca se pasa de 1000.
    hilos.clear();
    std::atomic<int> aceptadas{0};
    for (int i = 0; i < 8; ++i) {
        hilos.emplace_back([&, i] {
            auto res = a->cliente()->Post(ruta, {{"X-Token-Interno", kToken}, {"X-Id-Operacion", "op-" + std::to_string(i)}},
                                          R"({"delta_bytes":200})", "application/json");
            if (res->status == 200) ++aceptadas;
        });
    }
    for (auto& hilo : hilos) hilo.join();
    EXPECT_EQ(aceptadas, 4);
    EXPECT_EQ(a->repositorio.obtenerPorId(id)->usadoBytes, 900u);
    EXPECT_EQ(b->repositorio.obtenerPorId(id)->usadoBytes, 900u);
}

TEST_F(ReplicacionDosNodosTest, CaeElPrimarioLaReplicaTomaElLiderazgoYAlVolverSeResincroniza) {
    const int ana = cuerpo(registrar(*a, "ana"))["id"];

    // A se detiene. Su lease vence (o lo libera al apagarse) y B lo toma con una época nueva.
    b->clientePar.desconectar();
    a.reset();
    reloj.avanzar(seconds(11));
    b->gestor.renovar();
    ASSERT_TRUE(b->gestor.esPrimario());
    EXPECT_EQ(b->cliente()->Get("/salud/escritura")->status, 200);
    auto res = registrar(*b, "beto");
    ASSERT_EQ(res->status, 201);  // A no responde: sale de al_dia y la escritura sigue
    const int beto = cuerpo(res)["id"];
    EXPECT_FALSE(almacen.estado().estaAlDia("A"));

    // A vuelve con sus archivos viejos: es réplica y se resincroniza con una instantánea de B.
    a = std::make_unique<Instancia>(carpetaA.ruta().string(), "A", "B", almacen, reloj);
    a->clientePar.conectar(b->activo->url());
    b->clientePar.conectar(a->activo->url());
    EXPECT_FALSE(a->gestor.esPrimario());
    ASSERT_TRUE(a->replicador.resincronizar());
    EXPECT_TRUE(almacen.estado().estaAlDia("A"));
    EXPECT_TRUE(a->repositorio.obtenerPorId(beto).has_value());
    EXPECT_TRUE(a->repositorio.obtenerPorId(ana).has_value());
    EXPECT_EQ(a->repositorio.siguienteId(), 3u);  // el índice se reconstruyó desde usuarios.dat

    // Desde ahora B replica en A.
    const int caro = cuerpo(registrar(*b, "caro"))["id"];
    EXPECT_TRUE(a->repositorio.obtenerPorId(caro).has_value());
}

TEST_F(ReplicacionDosNodosTest, EndpointsInternosExigenTokenYValidanElCuerpo) {
    auto cliente = b->cliente();
    EXPECT_EQ(cliente->Post("/interno/replicacion", "{}", "application/json")->status, 401);
    EXPECT_EQ(cliente->Get("/interno/instantanea")->status, 401);
    EXPECT_EQ(cliente->Post("/interno/instantanea/confirmar", "{}", "application/json")->status, 401);

    const httplib::Headers interno{{"X-Token-Interno", kToken}};
    EXPECT_EQ(cliente->Post("/interno/replicacion", interno, R"({"epoca":1})", "application/json")->status, 400);
    // La réplica no da instantáneas.
    auto instantanea = cliente->Get("/interno/instantanea", interno);
    EXPECT_EQ(instantanea->status, 503);
    EXPECT_EQ(cuerpo(instantanea)["error"]["codigo"], "NO_ES_PRIMARIO");
    EXPECT_EQ(a->cliente()->Post("/interno/instantanea/confirmar", interno, R"({"nodo":"B"})", "application/json")->status,
              400);
}

TEST_F(ReplicacionDosNodosTest, ClienteParTraduceLasRespuestasDeLaReplica) {
    ClienteParHttp alPar(b->activo->url(), kToken);
    // Época vieja -> EpocaObsoleta; salto de secuencia -> Conflicto.
    Usuario usuario;
    usuario.id = 1;
    const RegistroUsuario registro = aRegistro(usuario);
    const std::string base64 =
        http::codificarBase64(std::string(reinterpret_cast<const char*>(&registro), sizeof(registro)));
    EXPECT_EQ(alPar.enviarReplicacion({{"epoca", 0}, {"secuencia", 1}, {"registro", base64}}),
              ResultadoReplicacion::EpocaObsoleta);
    EXPECT_EQ(alPar.enviarReplicacion({{"epoca", a->gestor.epoca()}, {"secuencia", 50}, {"registro", base64}}),
              ResultadoReplicacion::Conflicto);
    // Cuerpo inválido -> 400 -> Fallo.
    EXPECT_EQ(alPar.enviarReplicacion({{"nada", 1}}), ResultadoReplicacion::Fallo);
    EXPECT_FALSE(alPar.pedirInstantanea().has_value());           // B no es primario
    EXPECT_FALSE(alPar.confirmarInstantanea("A", 0));             // ni confirma

    ClienteParHttp caido("http://127.0.0.1:1", kToken);
    EXPECT_EQ(caido.enviarReplicacion({}), ResultadoReplicacion::Fallo);
    EXPECT_FALSE(caido.pedirInstantanea().has_value());
}

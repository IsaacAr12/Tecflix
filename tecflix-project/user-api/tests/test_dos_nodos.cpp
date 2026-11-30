// Dos instancias reales del API de Usuarios (servicio, controlador y archivos en carpetas
// temporales) conectadas por HTTP real (SPEC 17.8). El liderazgo usa el almacén en memoria en
// lugar de MongoDB, con relojes manuales para provocar el vencimiento del lease sin esperar.
#include <gtest/gtest.h>

#include <memory>
#include <thread>
#include <vector>

#include "almacen_liderazgo_en_memoria.hpp"
#include "carpeta_temporal.hpp"
#include "cliente_par.hpp"
#include "controlador_usuarios.hpp"
#include "hasher_falso.hpp"
#include "replicador.hpp"
#include "repositorio_archivo.hpp"
#include "servidor_en_segundo_plano.hpp"
#include "tecflix/utilidades_http.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;
using namespace tecflix::usuarios::pruebas;
using nlohmann::json;

namespace {

const char* kToken = "token-dos-nodos";

// El primario agrega a la réplica a al_dia cuando httplib termina de enviar la instantánea,
// en su propio hilo: puede pasar un instante después de que la réplica la recibió.
template <typename Condicion>
bool esperar(Condicion condicion) {
    for (int i = 0; i < 300; ++i) {
        if (condicion()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return condicion();
}

// Permite conectar los dos nodos después de que cada uno tenga su puerto.
class ParDiferido : public IClientePar {
public:
    void conectar(const std::string& url) { real_ = std::make_unique<ClienteParHttp>(url, kToken); }
    Respuesta enviarReplicacion(const json& mensaje, std::chrono::milliseconds limite) override {
        return real_ ? real_->enviarReplicacion(mensaje, limite) : Respuesta::SinRespuesta;
    }
    std::optional<std::string> pedirInstantanea() override {
        return real_ ? real_->pedirInstantanea() : std::nullopt;
    }

private:
    std::unique_ptr<ClienteParHttp> real_;
};

struct Instancia {
    Instancia(const CarpetaTemporal& carpeta, AlmacenLiderazgoEnMemoria& almacen, RelojManual& reloj,
              const std::string& nodo, const std::string& par)
        : repositorio(carpeta.ruta().string(), 8),
          gestor(almacen, [&] {
              GestorLiderazgo::Opciones o;
              o.nodo = nodo;
              o.par = par;
              o.reloj = reloj.funcion();
              return o;
          }()),
          servicio(repositorio, hasher, 1000, [] { return 1700000000; }),
          replicador(repositorio, gestor, clientePar, servicio.operaciones(), carpeta.ruta()),
          servidor("user-api", "2.0", "http://localhost:5173", nodo),
          controlador(servicio, kToken, [this] { return gestor.puedeEscribir(); },
                      [this](bool exito) { replicador.terminarEnvioInstantanea(exito); }) {
        servicio.configurarReplicacion(&replicador);
        gestor.alCambiarRol([this](bool primario, uint64_t epoca) { replicador.alCambiarRol(primario, epoca); });
        controlador.registrarRutas(servidor.rutas());
        activo = std::make_unique<tecflix::pruebas::ServidorEnSegundoPlano>(servidor);
        cliente = activo->cliente();
    }

    // Lo que hace el hilo del gestor en cada ciclo (main.cpp).
    void ciclo() {
        if (!gestor.esPrimario() && replicador.necesitaInstantanea()) {
            gestor.pausarToma(true);
            replicador.sincronizar();
            gestor.pausarToma(false);
        }
        gestor.renovarAhora();
    }

    std::string url() const { return activo->url(); }

    RepositorioArchivo repositorio;
    HasherFalso hasher;
    GestorLiderazgo gestor;
    ParDiferido clientePar;
    ServicioUsuarios servicio;
    Replicador replicador;
    ServidorHttp servidor;
    ControladorUsuarios controlador;
    std::unique_ptr<tecflix::pruebas::ServidorEnSegundoPlano> activo;
    std::unique_ptr<httplib::Client> cliente;
};

class DosNodosTest : public ::testing::Test {
protected:
    AlmacenLiderazgoEnMemoria almacen;
    RelojManual reloj;
    CarpetaTemporal carpetaA;
    CarpetaTemporal carpetaB;
    std::unique_ptr<Instancia> a;
    std::unique_ptr<Instancia> b;

    void SetUp() override {
        a = std::make_unique<Instancia>(carpetaA, almacen, reloj, "A", "B");
        b = std::make_unique<Instancia>(carpetaB, almacen, reloj, "B", "A");
        a->clientePar.conectar(b->url());
        b->clientePar.conectar(a->url());
        a->ciclo();  // A no consigue instantánea (B no es primario) y toma el liderazgo
        b->ciclo();  // B se resincroniza con A y queda como réplica al día
        ASSERT_TRUE(a->gestor.esPrimario());
        ASSERT_FALSE(b->gestor.esPrimario());
        ASSERT_FALSE(b->replicador.necesitaInstantanea());
        ASSERT_TRUE(esperar([this] { return almacen.documento().estaAlDia("B") && a->gestor.parAlDia(); }));
    }

    static httplib::Result registrar(httplib::Client& cliente, const std::string& nombre) {
        const json datos{{"nombre_usuario", nombre}, {"email", nombre + "@correo.com"}, {"clave", "clave-segura-1"}};
        return cliente.Post("/usuarios", datos.dump(), "application/json");
    }
    static httplib::Result usar(httplib::Client& cliente, uint32_t id, int64_t delta, const std::string& operacion) {
        httplib::Headers h{{"X-Token-Interno", kToken}};
        if (!operacion.empty()) h.emplace("X-Id-Operacion", operacion);
        return cliente.Post("/usuarios/" + std::to_string(id) + "/uso", h, json{{"delta_bytes", delta}}.dump(),
                            "application/json");
    }
    static httplib::Result leer(httplib::Client& cliente, uint32_t id) {
        return cliente.Get("/usuarios/" + std::to_string(id), {{"X-Token-Interno", kToken}});
    }
};

}  // namespace

TEST_F(DosNodosTest, LoQueSeEscribeEnElPrimarioSeLeeEnLaReplica) {
    auto res = registrar(*a->cliente, "ana");
    ASSERT_EQ(res->status, 201);
    const uint32_t id = json::parse(res->body)["id"];
    ASSERT_EQ(usar(*a->cliente, id, 250, "op-1")->status, 200);

    res = leer(*b->cliente, id);
    ASSERT_EQ(res->status, 200);
    EXPECT_EQ(json::parse(res->body)["nombre_usuario"], "ana");
    EXPECT_EQ(json::parse(res->body)["usado_bytes"], 250);
    // El inicio de sesión funciona en la réplica.
    const json login{{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}};
    EXPECT_EQ(b->cliente->Post("/usuarios/login", login.dump(), "application/json")->status, 200);
}

TEST_F(DosNodosTest, LaReplicaRespondeNoEsPrimarioYSaludDeEscrituraLoDistingue) {
    auto res = registrar(*b->cliente, "beto");
    ASSERT_EQ(res->status, 503);
    EXPECT_EQ(json::parse(res->body)["error"]["codigo"], "NO_ES_PRIMARIO");
    EXPECT_EQ(a->cliente->Get("/salud/escritura")->status, 200);
    EXPECT_EQ(b->cliente->Get("/salud/escritura")->status, 503);
    // Las rutas internas piden el token.
    EXPECT_EQ(b->cliente->Post("/interno/replicacion", "{}", "application/json")->status, 401);
    EXPECT_EQ(a->cliente->Get("/interno/instantanea")->status, 401);
    // Solo el primario envía instantáneas.
    EXPECT_EQ(b->cliente->Get("/interno/instantanea", {{"X-Token-Interno", kToken}})->status, 503);
}

TEST_F(DosNodosTest, RespuestasDeReplicacionPorHttp) {
    ClienteParHttp haciaB(b->url(), kToken);
    const RegistroUsuario r{};
    json mensaje{{"epoca", 0},
                 {"secuencia", 99},
                 {"registro", http::codificarBase64(std::string(reinterpret_cast<const char*>(&r), sizeof(r)))}};
    EXPECT_EQ(haciaB.enviarReplicacion(mensaje, std::chrono::milliseconds(500)), IClientePar::Respuesta::EpocaObsoleta);
    mensaje["epoca"] = 1;
    EXPECT_EQ(haciaB.enviarReplicacion(mensaje, std::chrono::milliseconds(500)), IClientePar::Respuesta::Conflicto);
    EXPECT_TRUE(b->replicador.necesitaInstantanea());
    mensaje["epoca"] = "texto";
    EXPECT_EQ(haciaB.enviarReplicacion(mensaje, std::chrono::milliseconds(500)), IClientePar::Respuesta::SinRespuesta);
    ClienteParHttp haciaNadie("http://127.0.0.1:1", kToken);
    EXPECT_EQ(haciaNadie.enviarReplicacion(mensaje, std::chrono::milliseconds(200)), IClientePar::Respuesta::SinRespuesta);
    EXPECT_FALSE(haciaNadie.pedirInstantanea());
}

TEST_F(DosNodosTest, CambioDeLiderYResincronizacionDelNodoQueVuelve) {
    const uint32_t ana = json::parse(registrar(*a->cliente, "ana")->body)["id"];

    // Cae A (su servidor y su proceso) con el lease todavía a su nombre.
    a.reset();
    almacen.vencerLease();
    b->ciclo();
    ASSERT_TRUE(b->gestor.esPrimario());
    EXPECT_EQ(b->gestor.epoca(), 2u);

    // B escribe; A no responde, así que B lo saca de al_dia y sigue.
    ASSERT_EQ(registrar(*b->cliente, "beto")->status, 201);
    ASSERT_EQ(usar(*b->cliente, ana, 100, "op-b")->status, 200);
    EXPECT_FALSE(almacen.documento().estaAlDia("A"));

    // A vuelve con sus archivos viejos: no puede ser líder (no está al día) y se resincroniza.
    a = std::make_unique<Instancia>(carpetaA, almacen, reloj, "A", "B");
    a->clientePar.conectar(b->url());
    b->clientePar.conectar(a->url());
    EXPECT_FALSE(a->repositorio.obtenerPorNombre("beto"));
    a->ciclo();
    EXPECT_FALSE(a->gestor.esPrimario());
    EXPECT_FALSE(a->replicador.necesitaInstantanea());
    EXPECT_TRUE(a->repositorio.obtenerPorNombre("beto"));
    EXPECT_EQ(a->repositorio.obtenerPorId(ana)->usadoBytes, 100u);
    EXPECT_TRUE(esperar([this] { return almacen.documento().estaAlDia("A") && b->gestor.parAlDia(); }));

    // Ya al día, recibe las escrituras nuevas y reconoce la operación repetida.
    ASSERT_EQ(registrar(*b->cliente, "ceci")->status, 201);
    EXPECT_TRUE(a->repositorio.obtenerPorNombre("ceci"));
    EXPECT_TRUE(a->servicio.operaciones().buscar("op-b"));
}

TEST_F(DosNodosTest, ReintentosConcurrentesConElMismoIdNuncaCuentanDosVeces) {
    const uint32_t id = json::parse(registrar(*a->cliente, "ana")->body)["id"];
    std::vector<std::thread> hilos;
    for (int i = 0; i < 8; ++i) {
        hilos.emplace_back([this, id, i] {
            httplib::Client cliente(a->url());
            // Cada operación se "reintenta" 3 veces con el mismo id.
            for (int intento = 0; intento < 3; ++intento) usar(cliente, id, 10, "op-" + std::to_string(i));
        });
    }
    for (auto& hilo : hilos) hilo.join();
    EXPECT_EQ(a->repositorio.obtenerPorId(id)->usadoBytes, 80u);
    EXPECT_EQ(b->repositorio.obtenerPorId(id)->usadoBytes, 80u);
}

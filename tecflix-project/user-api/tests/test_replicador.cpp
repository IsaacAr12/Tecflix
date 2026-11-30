// Pruebas del Replicador (SPEC 17.3 y 17.4) con dos nodos en el mismo proceso. El "par" de cada
// uno llama directamente al Replicador del otro, y se le pueden forzar fallas (caído, época
// obsoleta, conflicto). Los tiempos de liderazgo usan un reloj manual.
#include <gtest/gtest.h>

#include <memory>
#include <thread>

#include "almacen_liderazgo_memoria.hpp"
#include "carpeta_temporal.hpp"
#include "hasher_falso.hpp"
#include "registro_usuario.hpp"
#include "replicador.hpp"
#include "repositorio_en_memoria.hpp"
#include "tecflix/errores.hpp"
#include "tecflix/utilidades_http.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;
using namespace tecflix::usuarios::pruebas;
using nlohmann::json;
using std::chrono::milliseconds;
using std::chrono::seconds;

namespace {

constexpr uint64_t kCuota = 1000;

// IClientePar que entrega cada llamada al Replicador del otro nodo, en el mismo proceso.
class ParEnProceso : public IClientePar {
public:
    Replicador* destino = nullptr;
    bool caido = false;
    bool fallarConfirmacion = false;
    std::optional<ResultadoReplicacion> forzar;
    int enviadas = 0;

    ResultadoReplicacion enviarReplicacion(const json& mensaje) override {
        ++enviadas;
        if (caido || destino == nullptr) return ResultadoReplicacion::Fallo;
        if (forzar) return *forzar;
        return destino->aplicarReplicacion(mensaje);
    }
    std::optional<json> pedirInstantanea() override {
        if (caido || destino == nullptr) return std::nullopt;
        try {
            return destino->crearInstantanea();
        } catch (const ErrorApi&) {
            return std::nullopt;
        }
    }
    bool confirmarInstantanea(const std::string& nodo, uint64_t secuencia) override {
        if (caido || fallarConfirmacion || destino == nullptr) return false;
        try {
            destino->confirmarInstantanea(nodo, secuencia);
            return true;
        } catch (const ErrorApi&) {
            return false;
        }
    }
};

GestorLiderazgo::Opciones opcionesLiderazgo(RelojManual& reloj) {
    GestorLiderazgo::Opciones opciones;
    opciones.lease = seconds(10);
    opciones.renovar = seconds(2);
    opciones.reloj = reloj.funcion();
    return opciones;
}

struct Nodo {
    Nodo(const std::string& nombre, const std::string& par, AlmacenLiderazgoMemoria& almacen, RelojManual& reloj,
         Replicador::Opciones opciones = {})
        : gestor(almacen, nombre, par, opcionesLiderazgo(reloj)) {
        replicador = std::make_unique<Replicador>(gestor, clientePar, servicio, repositorio, carpeta.ruta().string(),
                                                  opciones);
    }

    CarpetaTemporal carpeta;
    RepositorioEnMemoria repositorio;
    HasherFalso hasher;
    ServicioUsuarios servicio{repositorio, hasher, kCuota, [] { return 1700000000; }};
    GestorLiderazgo gestor;
    ParEnProceso clientePar;
    std::unique_ptr<Replicador> replicador;
};

json datos(const std::string& nombre) {
    return {{"nombre_usuario", nombre}, {"email", nombre + "@correo.com"}, {"clave", "clave-segura-1"}};
}

TipoError tipoDe(const std::function<void()>& accion) {
    try {
        accion();
    } catch (const ErrorApi& e) {
        return e.tipo();
    }
    ADD_FAILURE() << "se esperaba un ErrorApi";
    return TipoError::ErrorInterno;
}

class ReplicadorTest : public ::testing::Test {
protected:
    RelojManual reloj;
    AlmacenLiderazgoMemoria almacen{reloj};
    std::unique_ptr<Nodo> a;
    std::unique_ptr<Nodo> b;

    void crear(Replicador::Opciones opciones = {}) {
        a = std::make_unique<Nodo>("A", "B", almacen, reloj, opciones);
        b = std::make_unique<Nodo>("B", "A", almacen, reloj, opciones);
        a->clientePar.destino = b->replicador.get();
        b->clientePar.destino = a->replicador.get();
    }

    // A primario y B réplica al día.
    void SetUp() override {
        crear();
        a->gestor.arrancar();
        b->gestor.arrancar();
        ASSERT_TRUE(a->gestor.esPrimario());
        ASSERT_TRUE(b->replicador->resincronizar());
    }

    // Mensaje de replicación válido con el registro de `usuario`.
    static json mensaje(int64_t epoca, uint64_t secuencia, const Usuario& usuario) {
        const RegistroUsuario registro = aRegistro(usuario);
        return {{"epoca", epoca},
                {"secuencia", secuencia},
                {"registro", http::codificarBase64(std::string(reinterpret_cast<const char*>(&registro), sizeof(registro)))}};
    }
};

}  // namespace

TEST_F(ReplicadorTest, CadaEscrituraDelPrimarioLlegaALaReplicaEnOrden) {
    const Usuario ana = a->servicio.registrar(datos("ana"));
    a->servicio.actualizar(ana.id, Solicitante::deUsuario(ana.id), {{"email", "nuevo@correo.com"}});
    a->servicio.registrarUso(ana.id, 300);
    const Usuario beto = a->servicio.registrar(datos("beto"));
    a->servicio.eliminar(beto.id, Solicitante::deUsuario(beto.id));

    EXPECT_EQ(a->replicador->secuencia(), 5u);
    EXPECT_EQ(b->replicador->secuencia(), 5u);
    const auto copia = b->repositorio.obtenerPorId(ana.id);
    ASSERT_TRUE(copia.has_value());
    EXPECT_EQ(copia->email, "nuevo@correo.com");
    EXPECT_EQ(copia->usadoBytes, 300u);
    EXPECT_EQ(copia->credenciales.hash, ana.credenciales.hash);  // registro binario completo, sin recalcular
    EXPECT_FALSE(b->repositorio.obtenerPorId(beto.id).has_value());
    EXPECT_FALSE(b->repositorio.crudo(beto.id)->activo);
    // La réplica responde lecturas y el login con lo replicado.
    EXPECT_EQ(b->servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}}).id, ana.id);
}

TEST_F(ReplicadorTest, LaReplicaRechazaEscriturasSinAplicarNada) {
    EXPECT_EQ(tipoDe([&] { b->servicio.registrar(datos("ana")); }), TipoError::NoEsPrimario);
    EXPECT_EQ(b->repositorio.cantidadActivos(), 0u);
    EXPECT_FALSE(b->replicador->puedeEscribir());
}

TEST_F(ReplicadorTest, LaTablaDeOperacionesViajaConLaReplicacion) {
    const Usuario ana = a->servicio.registrar(datos("ana"));
    const json primera = a->servicio.registrarUso(ana.id, 100, "op-1");
    const json repetida = a->servicio.registrarUso(ana.id, 100, "op-1");
    EXPECT_EQ(primera, repetida);
    EXPECT_EQ(a->repositorio.obtenerPorId(ana.id)->usadoBytes, 100u);  // se contó una sola vez
    ASSERT_TRUE(b->servicio.operaciones().buscar("op-1").has_value());
    EXPECT_EQ(*b->servicio.operaciones().buscar("op-1"), primera);
}

TEST_F(ReplicadorTest, SiLaReplicaNoRespondeSaleDeAlDiaYLasEscriturasSiguen) {
    b->clientePar.caido = false;
    a->clientePar.caido = true;
    a->servicio.registrar(datos("ana"));
    EXPECT_FALSE(almacen.estado().estaAlDia("B"));
    EXPECT_FALSE(a->gestor.estaAlDia("B"));

    // Mientras no esté al día no se le envía nada.
    const int enviadas = a->clientePar.enviadas;
    a->servicio.registrar(datos("beto"));
    EXPECT_EQ(a->clientePar.enviadas, enviadas);
    EXPECT_EQ(a->repositorio.cantidadActivos(), 2u);
}

TEST_F(ReplicadorTest, UnSaltoDeSecuenciaTambienSacaALaReplica) {
    a->clientePar.forzar = ResultadoReplicacion::Conflicto;
    a->servicio.registrar(datos("ana"));
    EXPECT_FALSE(almacen.estado().estaAlDia("B"));
}

TEST_F(ReplicadorTest, EpocaObsoletaHaceQueElPrimarioRenuncie) {
    a->clientePar.forzar = ResultadoReplicacion::EpocaObsoleta;
    EXPECT_EQ(tipoDe([&] { a->servicio.registrar(datos("ana")); }), TipoError::NoEsPrimario);
    EXPECT_FALSE(a->gestor.esPrimario());
}

TEST_F(ReplicadorTest, SiTampocoPuedeSacarlaDeAlDiaDejaDeSerPrimario) {
    a->clientePar.caido = true;
    almacen.simularCaida(true);
    EXPECT_EQ(tipoDe([&] { a->servicio.registrar(datos("ana")); }), TipoError::NoEsPrimario);
    EXPECT_FALSE(a->gestor.esPrimario());
}

TEST_F(ReplicadorTest, LaReplicaValidaEpocaYSecuencia) {
    Usuario usuario;
    usuario.id = 1;
    usuario.nombreUsuario = "ana";
    usuario.email = "ana@correo.com";
    usuario.cuotaBytes = kCuota;
    const int64_t epoca = a->gestor.epoca();

    EXPECT_EQ(b->replicador->aplicarReplicacion(mensaje(epoca, 1, usuario)), ResultadoReplicacion::Aceptada);
    // Repetida (mismo mandato y secuencia): ya la tenía, no se aplica dos veces.
    EXPECT_EQ(b->replicador->aplicarReplicacion(mensaje(epoca, 1, usuario)), ResultadoReplicacion::Aceptada);
    EXPECT_EQ(b->replicador->secuencia(), 1u);
    // Época vieja.
    EXPECT_EQ(b->replicador->aplicarReplicacion(mensaje(epoca - 1, 2, usuario)), ResultadoReplicacion::EpocaObsoleta);
    // Salto: necesita instantánea y rechaza todo hasta tenerla.
    EXPECT_EQ(b->replicador->aplicarReplicacion(mensaje(epoca, 3, usuario)), ResultadoReplicacion::Conflicto);
    EXPECT_FALSE(b->replicador->sincronizado());
    EXPECT_EQ(b->replicador->aplicarReplicacion(mensaje(epoca, 2, usuario)), ResultadoReplicacion::Conflicto);
    ASSERT_TRUE(b->replicador->resincronizar());
    EXPECT_TRUE(b->replicador->sincronizado());
}

TEST_F(ReplicadorTest, MensajesInvalidosSon400) {
    Usuario usuario;
    usuario.id = 1;
    json valido = mensaje(1, 1, usuario);
    for (const char* campo : {"epoca", "secuencia", "registro"}) {
        json malo = valido;
        malo.erase(campo);
        EXPECT_EQ(tipoDe([&] { b->replicador->aplicarReplicacion(malo); }), TipoError::DatosInvalidos) << campo;
    }
    json corto = valido;
    corto["registro"] = http::codificarBase64("muy corto");
    EXPECT_EQ(tipoDe([&] { b->replicador->aplicarReplicacion(corto); }), TipoError::DatosInvalidos);
    json negativo = valido;
    negativo["secuencia"] = -1;
    EXPECT_EQ(tipoDe([&] { b->replicador->aplicarReplicacion(negativo); }), TipoError::DatosInvalidos);
}

TEST_F(ReplicadorTest, UnPrimarioQueRecibeUnaEpocaMayorRenuncia) {
    Usuario usuario;
    usuario.id = 1;
    // De su misma época: el que envía es el obsoleto.
    EXPECT_EQ(a->replicador->aplicarReplicacion(mensaje(a->gestor.epoca(), 1, usuario)),
              ResultadoReplicacion::EpocaObsoleta);
    EXPECT_TRUE(a->gestor.esPrimario());
    // De una época mayor: hay un primario más nuevo.
    EXPECT_EQ(a->replicador->aplicarReplicacion(mensaje(a->gestor.epoca() + 1, 1, usuario)),
              ResultadoReplicacion::Conflicto);
    EXPECT_FALSE(a->gestor.esPrimario());
    EXPECT_FALSE(a->replicador->sincronizado());
}

TEST_F(ReplicadorTest, SoloElPrimarioCreaYConfirmaInstantaneas) {
    EXPECT_EQ(tipoDe([&] { b->replicador->crearInstantanea(); }), TipoError::NoEsPrimario);
    EXPECT_EQ(tipoDe([&] { b->replicador->confirmarInstantanea("A", 0); }), TipoError::NoEsPrimario);
    EXPECT_EQ(tipoDe([&] { a->replicador->confirmarInstantanea("C", 0); }), TipoError::DatosInvalidos);
    EXPECT_EQ(tipoDe([&] { a->replicador->confirmarInstantanea("B", 99); }), TipoError::Conflicto);

    const json instantanea = a->replicador->crearInstantanea();
    EXPECT_EQ(instantanea["epoca"], a->gestor.epoca());
    EXPECT_TRUE(instantanea["datos"].is_string());
}

TEST_F(ReplicadorTest, AlConfirmarRecibeLoQueSeEscribioDespuesDeLaInstantanea) {
    a->clientePar.caido = true;
    a->servicio.registrar(datos("ana"));  // B sale de al_dia
    a->clientePar.caido = false;

    // B pide la instantánea; antes de confirmar, A escribe dos veces más (no se las envía: B no está al día).
    const json instantanea = a->replicador->crearInstantanea();
    a->servicio.registrar(datos("beto"));
    a->servicio.registrar(datos("caro"));
    ASSERT_TRUE(b->replicador->resincronizar());  // pide otra instantánea, ya con las tres
    EXPECT_TRUE(almacen.estado().estaAlDia("B"));
    EXPECT_EQ(b->repositorio.cantidadActivos(), 3u);

    // Confirmar una secuencia vieja envía las pendientes, en orden (la réplica ya las tiene: las acepta igual).
    EXPECT_NO_THROW(a->replicador->confirmarInstantanea("B", instantanea["secuencia"].get<uint64_t>()));
    EXPECT_EQ(b->replicador->secuencia(), a->replicador->secuencia());
}

TEST_F(ReplicadorTest, SiLaBitacoraYaNoAlcanzaHayQuePedirOtraInstantanea) {
    Replicador::Opciones pequena;
    pequena.maximoBitacora = 1;
    crear(pequena);
    a->gestor.arrancar();
    b->gestor.arrancar();
    ASSERT_TRUE(b->replicador->resincronizar());

    a->servicio.registrar(datos("ana"));
    a->servicio.registrar(datos("beto"));
    a->servicio.registrar(datos("caro"));
    EXPECT_EQ(tipoDe([&] { a->replicador->confirmarInstantanea("B", 0); }), TipoError::Conflicto);
}

TEST_F(ReplicadorTest, ConfirmarFallaSiLaReplicaNoAceptaLasPendientes) {
    a->clientePar.caido = true;
    a->servicio.registrar(datos("ana"));
    a->clientePar.caido = false;
    a->clientePar.forzar = ResultadoReplicacion::Fallo;
    EXPECT_EQ(tipoDe([&] { a->replicador->confirmarInstantanea("B", 0); }), TipoError::ServicioNoDisponible);
}

TEST_F(ReplicadorTest, ResincronizarFallaSinPrimarioOConInstantaneaInvalida) {
    b->clientePar.caido = true;
    EXPECT_FALSE(b->replicador->resincronizar());

    // Un par que responde una instantánea mal formada.
    class ParRoto : public ParEnProceso {
    public:
        std::optional<json> pedirInstantanea() override { return json{{"epoca", 1}, {"secuencia", 1}, {"datos", "%%"}}; }
    } roto;
    Replicador::Opciones opciones;
    CarpetaTemporal carpeta;
    RepositorioEnMemoria repositorio;
    HasherFalso hasher;
    ServicioUsuarios servicio{repositorio, hasher, kCuota};
    GestorLiderazgo gestor(almacen, "B", "A", opcionesLiderazgo(reloj));
    Replicador replicador(gestor, roto, servicio, repositorio, carpeta.ruta().string(), opciones);
    EXPECT_FALSE(replicador.resincronizar());

    // Datos que no son un usuarios.dat válido: no se reemplaza nada.
    class ParBasura : public ParEnProceso {
    public:
        std::optional<json> pedirInstantanea() override {
            return json{{"epoca", 1}, {"secuencia", 1}, {"datos", http::codificarBase64("no es un archivo de usuarios")}};
        }
    } basura;
    Replicador otro(gestor, basura, servicio, repositorio, carpeta.ruta().string(), opciones);
    EXPECT_FALSE(otro.resincronizar());
}

TEST_F(ReplicadorTest, ElPrimarioNoNecesitaResincronizarse) {
    EXPECT_TRUE(a->replicador->resincronizar());
    EXPECT_TRUE(a->replicador->sincronizado());
}

TEST_F(ReplicadorTest, SiNoPuedeConfirmarQuedaSinSincronizar) {
    a->clientePar.caido = true;
    a->servicio.registrar(datos("ana"));  // B sale de al_dia
    b->clientePar.fallarConfirmacion = true;
    EXPECT_FALSE(b->replicador->resincronizar());
    EXPECT_FALSE(b->replicador->sincronizado());
    EXPECT_FALSE(almacen.estado().estaAlDia("B"));
}

TEST_F(ReplicadorTest, LaSecuenciaYLaEpocaSobrevivenUnReinicio) {
    a->servicio.registrar(datos("ana"));
    a->servicio.registrar(datos("beto"));
    const std::string carpeta = b->carpeta.ruta().string();
    {
        GestorLiderazgo gestor(almacen, "B", "A", opcionesLiderazgo(reloj));
        ParEnProceso par;
        RepositorioEnMemoria repositorio;
        HasherFalso hasher;
        ServicioUsuarios servicio{repositorio, hasher, kCuota};
        Replicador reiniciado(gestor, par, servicio, repositorio, carpeta);
        EXPECT_EQ(reiniciado.secuencia(), 2u);
        EXPECT_EQ(reiniciado.epocaConocida(), a->gestor.epoca());
        EXPECT_FALSE(reiniciado.sincronizado());  // nunca confía en sus archivos al arrancar
    }
}

TEST_F(ReplicadorTest, FailoverLaReplicaTomaElLiderazgoYElViejoPrimarioSeResincroniza) {
    const Usuario ana = a->servicio.registrar(datos("ana"));

    // A se cae (deja de renovar). Al vencer el lease, B lo toma con época nueva y escribe.
    reloj.avanzar(seconds(11));
    b->gestor.renovar();
    ASSERT_TRUE(b->gestor.esPrimario());
    EXPECT_EQ(b->gestor.epoca(), 2);
    EXPECT_TRUE(b->replicador->sincronizado());
    a->clientePar.caido = true;
    b->clientePar.caido = true;  // A está caído
    const Usuario beto = b->servicio.registrar(datos("beto"));
    EXPECT_FALSE(almacen.estado().estaAlDia("A"));

    // A vuelve: se entera de que es réplica, no puede escribir, y se resincroniza con B.
    a->clientePar.caido = false;
    b->clientePar.caido = false;
    a->gestor.renovar();
    EXPECT_FALSE(a->gestor.esPrimario());
    EXPECT_FALSE(a->replicador->sincronizado());
    EXPECT_EQ(tipoDe([&] { a->servicio.registrar(datos("caro")); }), TipoError::NoEsPrimario);
    ASSERT_TRUE(a->replicador->resincronizar());
    EXPECT_TRUE(a->repositorio.obtenerPorId(beto.id).has_value());
    EXPECT_TRUE(a->repositorio.obtenerPorId(ana.id).has_value());
    EXPECT_TRUE(almacen.estado().estaAlDia("A"));

    // Desde ahora B replica en A.
    const Usuario caro = b->servicio.registrar(datos("caro"));
    EXPECT_TRUE(a->repositorio.obtenerPorId(caro.id).has_value());
}

TEST_F(ReplicadorTest, ElHiloResincronizaSoloALaReplica) {
    Replicador::Opciones rapidas;
    rapidas.esperaResincronizacion = milliseconds(5);
    crear(rapidas);
    a->gestor.arrancar();
    b->gestor.arrancar();
    a->servicio.registrar(datos("ana"));  // B no está sincronizado: sale de al_dia
    b->replicador->iniciar();
    b->replicador->iniciar();  // una segunda llamada no crea otro hilo
    for (int i = 0; i < 400 && !(b->replicador->sincronizado() && almacen.estado().estaAlDia("B")); ++i) {
        std::this_thread::sleep_for(milliseconds(5));
    }
    b->replicador->detener();
    EXPECT_TRUE(b->replicador->sincronizado());
    EXPECT_EQ(b->repositorio.cantidadActivos(), 1u);
}

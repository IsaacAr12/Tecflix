#include <gtest/gtest.h>

#include <cstring>
#include <fstream>
#include <sstream>

#include "almacen_liderazgo_en_memoria.hpp"
#include "carpeta_temporal.hpp"
#include "hasher_falso.hpp"
#include "replicador.hpp"
#include "repositorio_archivo.hpp"
#include "servicio_usuarios.hpp"
#include "tecflix/errores.hpp"
#include "tecflix/utilidades_http.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;
using namespace tecflix::usuarios::pruebas;
using nlohmann::json;

namespace {

// Par que guarda lo que recibe y responde lo que se le indique.
class ParFalso : public IClientePar {
public:
    Respuesta enviarReplicacion(const json& mensaje, std::chrono::milliseconds limite) override {
        recibidos.push_back(mensaje);
        limites.push_back(limite);
        if (alRecibir) return alRecibir(mensaje);
        return respuesta;
    }
    std::optional<std::string> pedirInstantanea() override {
        ++pedidas;
        return instantanea;
    }

    Respuesta respuesta = Respuesta::Aceptada;
    std::function<Respuesta(const json&)> alRecibir;
    std::vector<json> recibidos;
    std::vector<std::chrono::milliseconds> limites;
    std::optional<std::string> instantanea;
    int pedidas = 0;
};

Usuario usuarioDePrueba(uint32_t id, const std::string& nombre) {
    Usuario u;
    u.id = id;
    u.nombreUsuario = nombre;
    u.email = nombre + "@correo.com";
    u.cuotaBytes = 1000;
    u.usadoBytes = 0;
    u.fechaRegistro = 1700000000;
    u.activo = true;
    return u;
}

GestorLiderazgo::Opciones opcionesGestor(const std::string& nodo, const std::string& par, RelojManual& reloj) {
    GestorLiderazgo::Opciones o;
    o.nodo = nodo;
    o.par = par;
    o.reloj = reloj.funcion();
    return o;
}

// Un nodo completo sin HTTP: repositorio en archivos, gestor, replicador y servicio.
struct Nodo {
    Nodo(AlmacenLiderazgoEnMemoria& almacen, RelojManual& reloj, const std::string& id, const std::string& par)
        : repositorio(carpeta.ruta().string()),
          gestor(almacen, opcionesGestor(id, par, reloj)),
          servicio(repositorio, hasher, 1000, [] { return 1700000000; }),
          replicador(repositorio, gestor, clientePar, servicio.operaciones(), carpeta.ruta()) {
        servicio.configurarReplicacion(&replicador);
        gestor.alCambiarRol([this](bool primario, uint64_t epoca) { replicador.alCambiarRol(primario, epoca); });
    }

    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio;
    HasherFalso hasher;
    GestorLiderazgo gestor;
    ParFalso clientePar;
    ServicioUsuarios servicio;
    Replicador replicador;
};

json registro(const std::string& nombre) {
    return {{"nombre_usuario", nombre}, {"email", nombre + "@correo.com"}, {"clave", "clave-segura-1"}};
}

json mensaje(uint64_t epoca, uint64_t secuencia, const Usuario& usuario, const std::string& idOperacion = "") {
    const RegistroUsuario r = aRegistro(usuario);
    return {{"epoca", epoca},
            {"secuencia", secuencia},
            {"registro", http::codificarBase64(std::string(reinterpret_cast<const char*>(&r), sizeof(r)))},
            {"id_operacion", idOperacion},
            {"respuesta_operacion", usuario.cuotaAJson()}};
}

class ReplicadorTest : public ::testing::Test {
protected:
    AlmacenLiderazgoEnMemoria almacen;
    RelojManual reloj;
    Nodo a{almacen, reloj, "A", "B"};
    Nodo b{almacen, reloj, "B", "A"};
};

}  // namespace

TEST_F(ReplicadorTest, LaReplicaRechazaEscriturasConNoEsPrimario) {
    try {
        b.servicio.registrar(registro("alguien"));
        FAIL() << "debía lanzar";
    } catch (const ErrorApi& e) {
        EXPECT_EQ(e.tipo(), TipoError::NoEsPrimario);
        EXPECT_EQ(e.codigoHttp(), 503);
    }
    EXPECT_FALSE(b.repositorio.obtenerPorNombre("alguien"));
}

TEST_F(ReplicadorTest, ElPrimarioEnviaElRegistroCompletoNumerado) {
    a.gestor.renovarAhora();
    const Usuario creado = a.servicio.registrar(registro("ana"));
    a.servicio.registrarUso(creado.id, 100);

    ASSERT_EQ(a.clientePar.recibidos.size(), 2u);
    const json& primero = a.clientePar.recibidos[0];
    EXPECT_EQ(primero["epoca"], 1);
    EXPECT_EQ(primero["secuencia"], 1);
    EXPECT_EQ(a.clientePar.recibidos[1]["secuencia"], 2);
    EXPECT_EQ(a.clientePar.limites[0], Replicador::kLimiteReplicacion);
    std::string bytes;
    ASSERT_TRUE(http::decodificarBase64(primero["registro"], bytes));
    ASSERT_EQ(bytes.size(), sizeof(RegistroUsuario));
    RegistroUsuario r;
    std::memcpy(&r, bytes.data(), sizeof(r));
    EXPECT_EQ(desdeRegistro(r).nombreUsuario, "ana");
    EXPECT_EQ(a.replicador.secuencia(), 2u);
}

TEST_F(ReplicadorTest, LaReplicaAplicaEnOrdenYLasEscriturasSeLeenEnElla) {
    a.gestor.renovarAhora();
    b.replicador.alCambiarRol(false, 1);
    b.replicador.sincronizar();  // sin instantánea configurada: falla
    EXPECT_TRUE(b.replicador.necesitaInstantanea());
    b.clientePar.instantanea = a.servicio.generarInstantanea();
    a.replicador.terminarEnvioInstantanea(true);
    ASSERT_TRUE(b.replicador.sincronizar());
    EXPECT_FALSE(b.replicador.necesitaInstantanea());
    EXPECT_TRUE(almacen.documento().estaAlDia("B"));

    // El par falso de A entrega todo a B.
    a.clientePar.alRecibir = [this](const json& m) {
        switch (b.servicio.aplicarReplicacion(m)) {
            case Replicador::Resultado::Aceptada:      return IClientePar::Respuesta::Aceptada;
            case Replicador::Resultado::EpocaObsoleta: return IClientePar::Respuesta::EpocaObsoleta;
            case Replicador::Resultado::Conflicto:     return IClientePar::Respuesta::Conflicto;
        }
        return IClientePar::Respuesta::SinRespuesta;
    };
    const Usuario ana = a.servicio.registrar(registro("ana"));
    a.servicio.registrarUsoIdempotente(ana.id, 300, "op-1");
    a.servicio.actualizar(ana.id, Solicitante::deUsuario(ana.id), json{{"email", "nuevo@correo.com"}});

    const auto enB = b.repositorio.obtenerPorId(ana.id);
    ASSERT_TRUE(enB);
    EXPECT_EQ(enB->usadoBytes, 300u);
    EXPECT_EQ(enB->email, "nuevo@correo.com");
    EXPECT_TRUE(b.repositorio.obtenerPorEmail("nuevo@correo.com"));
    EXPECT_FALSE(b.repositorio.obtenerPorEmail("ana@correo.com"));
    EXPECT_TRUE(b.servicio.operaciones().buscar("op-1"));
    EXPECT_EQ(b.replicador.secuencia(), 3u);

    // Si B toma el liderazgo, reconoce la operación que aplicó A.
    almacen.vencerLease();
    b.gestor.renovarAhora();
    ASSERT_TRUE(b.gestor.esPrimario());
    EXPECT_EQ(b.servicio.registrarUsoIdempotente(ana.id, 300, "op-1")["usado_bytes"], 300);
    EXPECT_EQ(b.repositorio.obtenerPorId(ana.id)->usadoBytes, 300u);
}

TEST_F(ReplicadorTest, SiLaReplicaNoRespondeSaleDeAlDiaYNoSeLeEnviaMas) {
    a.gestor.renovarAhora();
    a.clientePar.respuesta = IClientePar::Respuesta::SinRespuesta;
    EXPECT_NO_THROW(a.servicio.registrar(registro("ana")));
    EXPECT_FALSE(almacen.documento().estaAlDia("B"));
    EXPECT_FALSE(a.gestor.parAlDia());
    a.servicio.registrar(registro("beto"));
    EXPECT_EQ(a.clientePar.recibidos.size(), 1u);
    EXPECT_EQ(a.replicador.secuencia(), 2u);
}

TEST_F(ReplicadorTest, ConflictoDeSecuenciaTambienSacaALaReplica) {
    a.gestor.renovarAhora();
    a.clientePar.respuesta = IClientePar::Respuesta::Conflicto;
    a.servicio.registrar(registro("ana"));
    EXPECT_FALSE(almacen.documento().estaAlDia("B"));
}

TEST_F(ReplicadorTest, SiNoPuedeSacarALaReplicaRespondeNoEsPrimario) {
    a.gestor.renovarAhora();
    a.clientePar.respuesta = IClientePar::Respuesta::SinRespuesta;
    almacen.caido = true;
    try {
        a.servicio.registrar(registro("ana"));
        FAIL() << "debía lanzar";
    } catch (const ErrorApi& e) {
        EXPECT_EQ(e.tipo(), TipoError::NoEsPrimario);
    }
    EXPECT_FALSE(a.gestor.esPrimario());
    EXPECT_TRUE(a.replicador.necesitaInstantanea());  // su escritura local se descartará
}

TEST_F(ReplicadorTest, EpocaObsoletaHaceQueElPrimarioSeDeclareReplica) {
    a.gestor.renovarAhora();
    a.clientePar.respuesta = IClientePar::Respuesta::EpocaObsoleta;
    EXPECT_THROW(a.servicio.registrar(registro("ana")), ErrorApi);
    EXPECT_FALSE(a.gestor.esPrimario());
}

TEST_F(ReplicadorTest, LaReplicaValidaEpocaYSecuencia) {
    b.replicador.alCambiarRol(true, 3);  // conoce la época 3 y no necesita instantánea
    almacen.asegurarDocumento({"A", "B"});
    const Usuario ana = usuarioDePrueba(1, "ana");
    EXPECT_EQ(b.replicador.aplicar(mensaje(2, 1, ana)), Replicador::Resultado::EpocaObsoleta);
    EXPECT_EQ(b.replicador.aplicar(mensaje(3, 1, ana, "op-x")), Replicador::Resultado::Aceptada);
    EXPECT_EQ(b.replicador.aplicar(mensaje(3, 1, ana)), Replicador::Resultado::Aceptada);  // repetida: no hace nada
    EXPECT_EQ(b.replicador.secuencia(), 1u);
    EXPECT_TRUE(b.servicio.operaciones().buscar("op-x"));
    EXPECT_EQ(b.replicador.aplicar(mensaje(4, 2, usuarioDePrueba(2, "beto"))), Replicador::Resultado::Aceptada);
    EXPECT_EQ(b.replicador.epoca(), 4u);
    // Salto de secuencia: pide instantánea y rechaza todo hasta tenerla.
    EXPECT_EQ(b.replicador.aplicar(mensaje(4, 5, usuarioDePrueba(3, "ceci"))), Replicador::Resultado::Conflicto);
    EXPECT_TRUE(b.replicador.necesitaInstantanea());
    EXPECT_EQ(b.replicador.aplicar(mensaje(4, 3, usuarioDePrueba(3, "ceci"))), Replicador::Resultado::Conflicto);
    EXPECT_TRUE(b.repositorio.obtenerPorNombre("beto"));
    EXPECT_FALSE(b.repositorio.obtenerPorNombre("ceci"));
}

TEST_F(ReplicadorTest, UnRegistroEliminadoLiberaElNombreEnLaReplica) {
    b.replicador.alCambiarRol(true, 1);
    Usuario ana = usuarioDePrueba(1, "ana");
    ASSERT_EQ(b.replicador.aplicar(mensaje(1, 1, ana)), Replicador::Resultado::Aceptada);
    ana.activo = false;
    ASSERT_EQ(b.replicador.aplicar(mensaje(1, 2, ana)), Replicador::Resultado::Aceptada);
    EXPECT_FALSE(b.repositorio.obtenerPorNombre("ana"));
    EXPECT_FALSE(b.repositorio.obtenerPorId(1));
    EXPECT_EQ(b.repositorio.siguienteId(), 2u);
}

TEST_F(ReplicadorTest, MensajesInvalidosSonDatosInvalidos) {
    EXPECT_THROW(b.replicador.aplicar(json::array()), ErrorApi);
    EXPECT_THROW(b.replicador.aplicar(json{{"secuencia", 1}}), ErrorApi);
    EXPECT_THROW(b.replicador.aplicar(json{{"epoca", 1}, {"secuencia", 1}, {"registro", "no es base64"}}), ErrorApi);
    EXPECT_THROW(b.replicador.aplicar(json{{"epoca", 1}, {"secuencia", 1}, {"registro", "Zm9v"}}), ErrorApi);
}

TEST_F(ReplicadorTest, UnPrimarioQueRecibeUnaEpocaMasNuevaPasaAReplica) {
    a.gestor.renovarAhora();
    EXPECT_EQ(a.replicador.aplicar(mensaje(1, 1, usuarioDePrueba(1, "x"))), Replicador::Resultado::EpocaObsoleta);
    EXPECT_TRUE(a.gestor.esPrimario());
    EXPECT_EQ(a.replicador.aplicar(mensaje(5, 1, usuarioDePrueba(1, "x"))), Replicador::Resultado::Conflicto);
    EXPECT_FALSE(a.gestor.esPrimario());
    EXPECT_TRUE(a.replicador.necesitaInstantanea());
}

TEST_F(ReplicadorTest, DuranteLaInstantaneaLasEscriturasSeEncolanYSeEnvianEnOrden) {
    a.gestor.renovarAhora();
    a.servicio.registrar(registro("ana"));
    const std::string instantanea = a.servicio.generarInstantanea();
    EXPECT_FALSE(almacen.documento().estaAlDia("B"));  // sale mientras se pone al día
    a.servicio.registrar(registro("beto"));
    a.servicio.registrar(registro("ceci"));
    EXPECT_EQ(a.clientePar.recibidos.size(), 1u);  // solo la de antes

    b.clientePar.instantanea = instantanea;
    ASSERT_TRUE(b.replicador.sincronizar());
    EXPECT_TRUE(b.repositorio.obtenerPorNombre("ana"));
    EXPECT_FALSE(b.repositorio.obtenerPorNombre("beto"));
    EXPECT_EQ(b.replicador.secuencia(), 1u);

    a.clientePar.alRecibir = [this](const json& m) {
        return b.replicador.aplicar(m) == Replicador::Resultado::Aceptada ? IClientePar::Respuesta::Aceptada
                                                                          : IClientePar::Respuesta::Conflicto;
    };
    a.replicador.terminarEnvioInstantanea(true);
    EXPECT_EQ(a.clientePar.recibidos.size(), 3u);
    EXPECT_EQ(a.clientePar.limites.back(), Replicador::kLimiteCola);
    EXPECT_TRUE(b.repositorio.obtenerPorNombre("ceci"));
    EXPECT_EQ(b.replicador.secuencia(), 3u);
    EXPECT_TRUE(almacen.documento().estaAlDia("B"));

    a.servicio.registrar(registro("dani"));  // ahora se envía directo
    EXPECT_TRUE(b.repositorio.obtenerPorNombre("dani"));
    a.replicador.terminarEnvioInstantanea(true);  // sin instantánea en curso no hace nada
}

TEST_F(ReplicadorTest, SiFallaElEnvioDeLaInstantaneaLaColaSeDescarta) {
    a.gestor.renovarAhora();
    a.servicio.generarInstantanea();
    a.servicio.registrar(registro("ana"));
    a.replicador.terminarEnvioInstantanea(false);
    EXPECT_TRUE(a.clientePar.recibidos.empty());
    EXPECT_FALSE(almacen.documento().estaAlDia("B"));

    // Si la réplica no confirma una de la cola, tampoco vuelve a al_dia.
    a.servicio.generarInstantanea();
    a.servicio.registrar(registro("beto"));
    a.clientePar.respuesta = IClientePar::Respuesta::EpocaObsoleta;
    a.replicador.terminarEnvioInstantanea(true);
    EXPECT_FALSE(almacen.documento().estaAlDia("B"));
    EXPECT_FALSE(a.gestor.esPrimario());
}

TEST_F(ReplicadorTest, SoloElPrimarioGeneraInstantaneas) {
    EXPECT_THROW(b.servicio.generarInstantanea(), ErrorApi);
    a.gestor.renovarAhora();
    almacen.caido = true;  // no puede sacar a B de al_dia
    EXPECT_THROW(a.servicio.generarInstantanea(), ErrorApi);
}

TEST_F(ReplicadorTest, InstantaneasInvalidasNoCambianNada) {
    b.clientePar.instantanea = std::string("XXXX");
    EXPECT_FALSE(b.replicador.sincronizar());
    std::string incompleta = "TFXS";
    const uint64_t valores[3] = {1, 1, 1000};
    incompleta.append(reinterpret_cast<const char*>(valores), sizeof(valores));
    b.clientePar.instantanea = incompleta;
    EXPECT_FALSE(b.replicador.sincronizar());
    EXPECT_TRUE(b.replicador.necesitaInstantanea());
}

TEST_F(ReplicadorTest, LaEpocaYLaSecuenciaSobrevivenAlReinicio) {
    a.gestor.renovarAhora();
    a.servicio.registrar(registro("ana"));
    a.servicio.registrar(registro("beto"));
    ParFalso otroPar;
    Replicador reabierto(a.repositorio, a.gestor, otroPar, a.servicio.operaciones(), a.carpeta.ruta());
    EXPECT_EQ(reabierto.epoca(), 1u);
    EXPECT_EQ(reabierto.secuencia(), 2u);
    EXPECT_TRUE(reabierto.necesitaInstantanea());  // al arrancar siempre se resincroniza
    reabierto.marcarNecesitaInstantanea();
}

TEST_F(ReplicadorTest, SinReplicadorElServicioNoTieneRutasInternas) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    HasherFalso hasher;
    ServicioUsuarios solo(repositorio, hasher, 1000);
    EXPECT_THROW(solo.generarInstantanea(), ErrorApi);
    EXPECT_THROW(solo.aplicarReplicacion(json::object()), ErrorApi);
    // Sin replicador, /uso con id de operación también es idempotente.
    const Usuario u = solo.registrar(registro("ana"));
    solo.registrarUsoIdempotente(u.id, 10, "op");
    solo.registrarUsoIdempotente(u.id, 10, "op");
    EXPECT_EQ(solo.registrarUsoIdempotente(u.id, 5, "")["usado_bytes"], 15);
}

TEST(RepositorioArchivoV2, ExportarYReemplazarConReconstruyeElIndice) {
    CarpetaTemporal origen;
    CarpetaTemporal destino;
    RepositorioArchivo a(origen.ruta().string(), 16);
    for (int i = 0; i < 50; ++i) a.crear(usuarioDePrueba(0, "usuario" + std::to_string(i)));
    Usuario eliminado = *a.obtenerPorNombre("usuario7");
    eliminado.activo = false;
    a.actualizar(eliminado);

    std::ostringstream copia;
    a.exportar(copia);
    RepositorioArchivo b(destino.ruta().string(), 16);
    b.crear(usuarioDePrueba(0, "se-pierde"));
    const auto nuevo = destino.ruta() / "usuarios.dat.nuevo";
    std::ofstream(nuevo, std::ios::binary) << copia.str();
    b.reemplazarCon(nuevo);
    EXPECT_FALSE(std::filesystem::exists(nuevo));
    EXPECT_FALSE(b.obtenerPorNombre("se-pierde"));
    EXPECT_TRUE(b.obtenerPorNombre("usuario49"));
    EXPECT_FALSE(b.obtenerPorNombre("usuario7"));
    EXPECT_EQ(b.siguienteId(), 51u);
    EXPECT_EQ(b.registrosRecuperados(), 50u);  // índice reconstruido desde usuarios.dat
    EXPECT_TRUE(b.disponible());
    EXPECT_THROW(b.reemplazarCon(destino.ruta() / "no-existe"), ErrorAlmacenamiento);
}

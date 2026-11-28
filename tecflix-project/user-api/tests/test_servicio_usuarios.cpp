#include <gtest/gtest.h>

#include <atomic>
#include <limits>
#include <thread>
#include <vector>

#include "carpeta_temporal.hpp"
#include "hasher_falso.hpp"
#include "repositorio_archivo.hpp"
#include "repositorio_en_memoria.hpp"
#include "servicio_usuarios.hpp"
#include "tecflix/errores.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;
using namespace tecflix::usuarios::pruebas;
using nlohmann::json;

namespace {

constexpr uint64_t kCuota = 1000;
constexpr int64_t kAhora = 1700000000;

json datosDeAna() {
    return {{"nombre_usuario", "ana"}, {"email", "ana@correo.com"}, {"clave", "clave-segura-1"}};
}

json datosDe(const std::string& nombre) {
    return {{"nombre_usuario", nombre}, {"email", nombre + "@correo.com"}, {"clave", "clave-segura-1"}};
}

// Ejecuta la acción y devuelve el tipo de ErrorApi que lanzó (falla la prueba si no lanzó ninguno).
template <typename Accion>
TipoError errorDe(Accion&& accion) {
    try {
        accion();
    } catch (const ErrorApi& error) {
        return error.tipo();
    }
    ADD_FAILURE() << "se esperaba un ErrorApi y no se lanzó ninguno";
    return TipoError::ErrorInterno;
}

class ServicioUsuariosTest : public ::testing::Test {
protected:
    RepositorioEnMemoria repositorio;
    HasherFalso hasher;
    ServicioUsuarios servicio{repositorio, hasher, kCuota, [] { return kAhora; }};

    Usuario registrarAna() { return servicio.registrar(datosDeAna()); }
    static Solicitante como(uint32_t id) { return Solicitante::deUsuario(id); }
};

}  // namespace

// ---------------------------------------------------------------- registro

TEST_F(ServicioUsuariosTest, RegistrarCreaElUsuarioConLaCuotaPorDefecto) {
    const Usuario ana = registrarAna();

    EXPECT_EQ(ana.id, 1U);
    EXPECT_EQ(ana.nombreUsuario, "ana");
    EXPECT_EQ(ana.email, "ana@correo.com");
    EXPECT_EQ(ana.cuotaBytes, kCuota);
    EXPECT_EQ(ana.usadoBytes, 0U);
    EXPECT_EQ(ana.fechaRegistro, kAhora);
    EXPECT_TRUE(ana.activo);
    EXPECT_EQ(repositorio.cantidadActivos(), 1U);
}

TEST_F(ServicioUsuariosTest, RegistrarGuardaElHashYNoLaClave) {
    const Usuario ana = registrarAna();

    EXPECT_TRUE(hasher.verificar("clave-segura-1", ana.credenciales));
    EXPECT_FALSE(hasher.verificar("otra-clave-123", ana.credenciales));
    EXPECT_EQ(hasher.generadas, 2) << "una al construir el servicio (credenciales falsas) y otra al registrar";
}

TEST_F(ServicioUsuariosTest, RegistrarAsignaIdsConsecutivos) {
    EXPECT_EQ(servicio.registrar(datosDe("ana")).id, 1U);
    EXPECT_EQ(servicio.registrar(datosDe("beto")).id, 2U);
    EXPECT_EQ(servicio.registrar(datosDe("carla")).id, 3U);
}

TEST_F(ServicioUsuariosTest, RegistrarUsaElRelojPorDefectoSiNoSeInyecta) {
    ServicioUsuarios conRelojReal(repositorio, hasher, kCuota);

    EXPECT_GT(conRelojReal.registrar(datosDe("zoe")).fechaRegistro, 1700000000);
}

TEST_F(ServicioUsuariosTest, RegistrarAceptaLosLargosLimite) {
    json datos = datosDeAna();
    datos["nombre_usuario"] = "abc";  // mínimo
    EXPECT_NO_THROW(servicio.registrar(datos));

    datos["nombre_usuario"] = std::string(31, 'n');  // máximo
    datos["email"] = "otro@correo.com";
    EXPECT_NO_THROW(servicio.registrar(datos));

    datos["nombre_usuario"] = "tercero";
    datos["email"] = "tercero@correo.com";
    datos["clave"] = std::string(8, 'c');  // mínimo
    EXPECT_NO_THROW(servicio.registrar(datos));

    datos["nombre_usuario"] = "cuarto";
    datos["email"] = "cuarto@correo.com";
    datos["clave"] = std::string(128, 'c');  // máximo
    EXPECT_NO_THROW(servicio.registrar(datos));

    datos["nombre_usuario"] = "quinto.user_1-x";  // todos los caracteres permitidos
    datos["email"] = std::string(63 - std::string("@x.co").size(), 'e') + "@x.co";  // 63 caracteres
    ASSERT_EQ(datos["email"].get<std::string>().size(), 63U);
    EXPECT_NO_THROW(servicio.registrar(datos));
}

TEST_F(ServicioUsuariosTest, RegistrarRechazaNombresInvalidos) {
    for (const std::string& nombre : {std::string("ab"), std::string(32, 'n'), std::string("ana perez"),
                                      std::string("añ"), std::string("ana@x"), std::string(""),
                                      std::string("a/b"), std::string("ana\n")}) {
        json datos = datosDeAna();
        datos["nombre_usuario"] = nombre;
        EXPECT_EQ(errorDe([&] { servicio.registrar(datos); }), TipoError::DatosInvalidos) << "nombre '" << nombre << "'";
    }
    EXPECT_EQ(repositorio.cantidadActivos(), 0U);
}

TEST_F(ServicioUsuariosTest, RegistrarRechazaEmailsInvalidos) {
    for (const std::string& email :
         {std::string(""), std::string("sin-arroba"), std::string("@dominio.com"), std::string("a@@b.com"),
          std::string("a@b@c.com"), std::string("a b@c.com"), std::string("a@b"), std::string("a@.com"),
          std::string("a@com."), std::string("a@x."), std::string(64, 'e'),
          std::string(60, 'e') + "@x.co", std::string("a\t@b.com"), std::string("a@b.com\x7f")}) {
        json datos = datosDeAna();
        datos["email"] = email;
        EXPECT_EQ(errorDe([&] { servicio.registrar(datos); }), TipoError::DatosInvalidos) << "email '" << email << "'";
    }
}

TEST_F(ServicioUsuariosTest, RegistrarRechazaClavesInvalidas) {
    for (const std::string& clave : {std::string(""), std::string(7, 'c'), std::string(129, 'c')}) {
        json datos = datosDeAna();
        datos["clave"] = clave;
        EXPECT_EQ(errorDe([&] { servicio.registrar(datos); }), TipoError::DatosInvalidos) << "largo " << clave.size();
    }
}

TEST_F(ServicioUsuariosTest, RegistrarExigeLosTresCampos) {
    for (const char* campo : {"nombre_usuario", "email", "clave"}) {
        json datos = datosDeAna();
        datos.erase(campo);
        EXPECT_EQ(errorDe([&] { servicio.registrar(datos); }), TipoError::DatosInvalidos) << campo;
    }
}

TEST_F(ServicioUsuariosTest, RegistrarExigeTextoEnLosTresCampos) {
    for (const char* campo : {"nombre_usuario", "email", "clave"}) {
        for (const json& valor : {json(123), json(true), json(nullptr), json::array(), json::object()}) {
            json datos = datosDeAna();
            datos[campo] = valor;
            EXPECT_EQ(errorDe([&] { servicio.registrar(datos); }), TipoError::DatosInvalidos) << campo << " = " << valor;
        }
    }
}

TEST_F(ServicioUsuariosTest, RegistrarNoPermiteElegirLaCuotaNiElId) {
    for (const char* campo : {"id", "cuota_bytes", "usado_bytes", "activo", "disponible_bytes", "fecha_registro", "otro"}) {
        json datos = datosDeAna();
        datos[campo] = 5;
        EXPECT_EQ(errorDe([&] { servicio.registrar(datos); }), TipoError::DatosInvalidos) << campo;
    }
    EXPECT_EQ(repositorio.cantidadActivos(), 0U);
}

TEST_F(ServicioUsuariosTest, RegistrarRechazaNombreRepetidoSinDistinguirMayusculas) {
    registrarAna();
    json datos = datosDe("ANA");
    datos["email"] = "otra@correo.com";

    EXPECT_EQ(errorDe([&] { servicio.registrar(datos); }), TipoError::Conflicto);
    EXPECT_EQ(repositorio.cantidadActivos(), 1U);
}

TEST_F(ServicioUsuariosTest, RegistrarRechazaEmailRepetidoSinDistinguirMayusculas) {
    registrarAna();
    json datos = datosDe("beto");
    datos["email"] = "ANA@Correo.COM";

    EXPECT_EQ(errorDe([&] { servicio.registrar(datos); }), TipoError::Conflicto);
    EXPECT_EQ(repositorio.cantidadActivos(), 1U);
}

// ---------------------------------------------------------------- inicio de sesión

TEST_F(ServicioUsuariosTest, LoginConCredencialesCorrectasDevuelveElUsuario) {
    const Usuario ana = registrarAna();

    const Usuario sesion = servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}});

    EXPECT_EQ(sesion.id, ana.id);
}

TEST_F(ServicioUsuariosTest, LoginNoDistingueMayusculasEnElNombre) {
    registrarAna();

    EXPECT_EQ(servicio.iniciarSesion({{"nombre_usuario", "ANA"}, {"clave", "clave-segura-1"}}).id, 1U);
}

TEST_F(ServicioUsuariosTest, LoginConClaveIncorrectaEsNoAutenticado) {
    registrarAna();

    EXPECT_EQ(errorDe([&] { servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "clave-equivocada"}}); }),
              TipoError::NoAutenticado);
    // La clave distingue mayúsculas.
    EXPECT_EQ(errorDe([&] { servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "CLAVE-SEGURA-1"}}); }),
              TipoError::NoAutenticado);
}

TEST_F(ServicioUsuariosTest, LoginDeUnUsuarioInexistenteDaElMismoErrorYElMismoTrabajo) {
    registrarAna();
    std::string mensajeInexistente;
    std::string mensajeClaveMala;
    try {
        servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "clave-equivocada"}});
    } catch (const ErrorApi& error) {
        mensajeClaveMala = error.what();
    }
    const int verificacionesAntes = hasher.verificaciones;

    try {
        servicio.iniciarSesion({{"nombre_usuario", "nadie"}, {"clave", "clave-equivocada"}});
        ADD_FAILURE() << "debió fallar";
    } catch (const ErrorApi& error) {
        EXPECT_EQ(error.tipo(), TipoError::NoAutenticado);
        mensajeInexistente = error.what();
    }

    EXPECT_EQ(mensajeInexistente, mensajeClaveMala) << "el mensaje no debe revelar si el usuario existe";
    EXPECT_EQ(hasher.verificaciones, verificacionesAntes + 1) << "también se calcula el hash cuando no existe";
}

TEST_F(ServicioUsuariosTest, LoginExigeLosCamposYRechazaLosDemas) {
    registrarAna();

    EXPECT_EQ(errorDe([&] { servicio.iniciarSesion({{"nombre_usuario", "ana"}}); }), TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] { servicio.iniciarSesion({{"clave", "clave-segura-1"}}); }), TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] { servicio.iniciarSesion({{"nombre_usuario", 5}, {"clave", "clave-segura-1"}}); }),
              TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] {
                  servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}, {"extra", 1}});
              }),
              TipoError::DatosInvalidos);
}

TEST_F(ServicioUsuariosTest, UnUsuarioEliminadoNoPuedeIniciarSesion) {
    const Usuario ana = registrarAna();
    servicio.eliminar(ana.id, como(ana.id));

    EXPECT_EQ(errorDe([&] { servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}}); }),
              TipoError::NoAutenticado);
}

// ---------------------------------------------------------------- consulta

TEST_F(ServicioUsuariosTest, ObtenerPermiteAlPropioUsuarioYAUnApiInterno) {
    const Usuario ana = registrarAna();

    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).nombreUsuario, "ana");
    EXPECT_EQ(servicio.obtener(ana.id, Solicitante::deApiInterno()).nombreUsuario, "ana");
}

TEST_F(ServicioUsuariosTest, ObtenerNoPermiteVerAOtroUsuario) {
    const Usuario ana = registrarAna();
    const Usuario beto = servicio.registrar(datosDe("beto"));

    EXPECT_EQ(errorDe([&] { servicio.obtener(ana.id, como(beto.id)); }), TipoError::SinPermiso);
}

TEST_F(ServicioUsuariosTest, ObtenerVerificaElPermisoAntesDeLaExistencia) {
    // Un usuario no averigua si otro id existe: pide el 99 y recibe 403 igual que si existiera.
    const Usuario ana = registrarAna();

    EXPECT_EQ(errorDe([&] { servicio.obtener(99, como(ana.id)); }), TipoError::SinPermiso);
}

TEST_F(ServicioUsuariosTest, ObtenerUnUsuarioInexistenteEsNoEncontrado) {
    EXPECT_EQ(errorDe([&] { servicio.obtener(99, Solicitante::deApiInterno()); }), TipoError::NoEncontrado);
    EXPECT_EQ(errorDe([&] { servicio.obtener(99, como(99)); }), TipoError::NoEncontrado);
}

// ---------------------------------------------------------------- actualización

TEST_F(ServicioUsuariosTest, ActualizarCambiaElEmail) {
    const Usuario ana = registrarAna();

    const Usuario actualizado = servicio.actualizar(ana.id, como(ana.id), {{"email", "nuevo@correo.com"}});

    EXPECT_EQ(actualizado.email, "nuevo@correo.com");
    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).email, "nuevo@correo.com");
    EXPECT_EQ(actualizado.nombreUsuario, "ana");
    EXPECT_EQ(actualizado.cuotaBytes, kCuota);
}

TEST_F(ServicioUsuariosTest, ActualizarPermiteConservarElMismoEmail) {
    const Usuario ana = registrarAna();

    EXPECT_NO_THROW(servicio.actualizar(ana.id, como(ana.id), {{"email", "ANA@correo.com"}}));
}

TEST_F(ServicioUsuariosTest, ActualizarRechazaElEmailDeOtroUsuario) {
    const Usuario ana = registrarAna();
    servicio.registrar(datosDe("beto"));

    EXPECT_EQ(errorDe([&] { servicio.actualizar(ana.id, como(ana.id), {{"email", "beto@correo.com"}}); }),
              TipoError::Conflicto);
    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).email, "ana@correo.com");
}

TEST_F(ServicioUsuariosTest, ActualizarCambiaLaClave) {
    const Usuario ana = registrarAna();

    servicio.actualizar(ana.id, como(ana.id), {{"clave", "otra-clave-nueva"}, {"clave_actual", "clave-segura-1"}});

    EXPECT_EQ(servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "otra-clave-nueva"}}).id, ana.id);
    EXPECT_EQ(errorDe([&] { servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}}); }),
              TipoError::NoAutenticado);
}

TEST_F(ServicioUsuariosTest, ActualizarEmailYClaveAlMismoTiempo) {
    const Usuario ana = registrarAna();

    const Usuario actualizado = servicio.actualizar(
        ana.id, como(ana.id), {{"email", "nuevo@correo.com"}, {"clave", "otra-clave-nueva"}, {"clave_actual", "clave-segura-1"}});

    EXPECT_EQ(actualizado.email, "nuevo@correo.com");
    EXPECT_EQ(servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "otra-clave-nueva"}}).id, ana.id);
}

TEST_F(ServicioUsuariosTest, CambiarLaClaveExigeLaClaveActual) {
    const Usuario ana = registrarAna();

    EXPECT_EQ(errorDe([&] { servicio.actualizar(ana.id, como(ana.id), {{"clave", "otra-clave-nueva"}}); }),
              TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] {
                  servicio.actualizar(ana.id, como(ana.id),
                                      {{"clave", "otra-clave-nueva"}, {"clave_actual", "equivocada-123"}});
              }),
              TipoError::NoAutenticado);
    // No cambió nada.
    EXPECT_EQ(servicio.iniciarSesion({{"nombre_usuario", "ana"}, {"clave", "clave-segura-1"}}).id, ana.id);
}

TEST_F(ServicioUsuariosTest, ActualizarValidaLosCampos) {
    const Usuario ana = registrarAna();
    auto actualizar = [&](const json& cambios) { servicio.actualizar(ana.id, como(ana.id), cambios); };

    EXPECT_EQ(errorDe([&] { actualizar({{"email", "malo"}}); }), TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] { actualizar({{"email", 5}}); }), TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] { actualizar({{"clave", "corta"}, {"clave_actual", "clave-segura-1"}}); }),
              TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] { actualizar({{"clave", "otra-clave-nueva"}, {"clave_actual", 7}}); }),
              TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] { actualizar(json::object()); }), TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] { actualizar({{"clave_actual", "clave-segura-1"}}); }), TipoError::DatosInvalidos);
    EXPECT_EQ(errorDe([&] { actualizar({{"email", "ok@correo.com"}, {"clave_actual", "clave-segura-1"}}); }),
              TipoError::DatosInvalidos);
}

TEST_F(ServicioUsuariosTest, ActualizarNoPermiteCambiarNombreNiCuota) {
    const Usuario ana = registrarAna();

    for (const char* campo : {"nombre_usuario", "cuota_bytes", "usado_bytes", "id", "activo"}) {
        json cambios = {{"email", "nuevo@correo.com"}};
        cambios[campo] = 1;
        EXPECT_EQ(errorDe([&] { servicio.actualizar(ana.id, como(ana.id), cambios); }), TipoError::DatosInvalidos) << campo;
    }
    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).email, "ana@correo.com");
}

TEST_F(ServicioUsuariosTest, ActualizarSoloLoPuedeHacerElPropioUsuario) {
    const Usuario ana = registrarAna();
    const Usuario beto = servicio.registrar(datosDe("beto"));
    const json cambios = {{"email", "nuevo@correo.com"}};

    EXPECT_EQ(errorDe([&] { servicio.actualizar(ana.id, como(beto.id), cambios); }), TipoError::SinPermiso);
    EXPECT_EQ(errorDe([&] { servicio.actualizar(ana.id, Solicitante::deApiInterno(), cambios); }), TipoError::SinPermiso);
}

TEST_F(ServicioUsuariosTest, ActualizarUnUsuarioInexistenteEsNoEncontrado) {
    EXPECT_EQ(errorDe([&] { servicio.actualizar(99, como(99), {{"email", "x@correo.com"}}); }), TipoError::NoEncontrado);
}

// ---------------------------------------------------------------- eliminación

TEST_F(ServicioUsuariosTest, EliminarEsLogicoYLiberaNombreYEmail) {
    const Usuario ana = registrarAna();

    servicio.eliminar(ana.id, como(ana.id));

    EXPECT_EQ(errorDe([&] { servicio.obtener(ana.id, como(ana.id)); }), TipoError::NoEncontrado);
    const auto crudo = repositorio.crudo(ana.id);
    ASSERT_TRUE(crudo.has_value()) << "el registro sigue existiendo, solo está marcado como eliminado";
    EXPECT_FALSE(crudo->activo);
    // El nombre y el email quedan libres, y el id nuevo es distinto.
    EXPECT_EQ(servicio.registrar(datosDeAna()).id, 2U);
}

TEST_F(ServicioUsuariosTest, EliminarSeRechazaSiTodaviaTieneVideos) {
    const Usuario ana = registrarAna();
    servicio.registrarUso(ana.id, 10);

    EXPECT_EQ(errorDe([&] { servicio.eliminar(ana.id, como(ana.id)); }), TipoError::Conflicto);
    EXPECT_NO_THROW(servicio.obtener(ana.id, como(ana.id)));

    servicio.registrarUso(ana.id, -10);  // borró sus videos: la cuota volvió a 0
    EXPECT_NO_THROW(servicio.eliminar(ana.id, como(ana.id)));
}

TEST_F(ServicioUsuariosTest, EliminarSoloLoPuedeHacerElPropioUsuario) {
    const Usuario ana = registrarAna();
    const Usuario beto = servicio.registrar(datosDe("beto"));

    EXPECT_EQ(errorDe([&] { servicio.eliminar(ana.id, como(beto.id)); }), TipoError::SinPermiso);
    EXPECT_EQ(errorDe([&] { servicio.eliminar(ana.id, Solicitante::deApiInterno()); }), TipoError::SinPermiso);
    EXPECT_EQ(repositorio.cantidadActivos(), 2U);
}

TEST_F(ServicioUsuariosTest, EliminarDosVecesEsNoEncontrado) {
    const Usuario ana = registrarAna();
    servicio.eliminar(ana.id, como(ana.id));

    EXPECT_EQ(errorDe([&] { servicio.eliminar(ana.id, como(ana.id)); }), TipoError::NoEncontrado);
    EXPECT_EQ(errorDe([&] { servicio.eliminar(99, como(99)); }), TipoError::NoEncontrado);
}

// ---------------------------------------------------------------- cuota

TEST_F(ServicioUsuariosTest, UsoReservaYLibera) {
    const Usuario ana = registrarAna();

    EXPECT_EQ(servicio.registrarUso(ana.id, 300).usadoBytes, 300U);
    EXPECT_EQ(servicio.registrarUso(ana.id, 200).usadoBytes, 500U);
    const Usuario despues = servicio.registrarUso(ana.id, -150);
    EXPECT_EQ(despues.usadoBytes, 350U);
    EXPECT_EQ(despues.disponibleBytes(), 650U);
    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).usadoBytes, 350U) << "el cambio quedó guardado";
}

TEST_F(ServicioUsuariosTest, UsoPermiteLlenarLaCuotaExactaYRechazaUnByteMas) {
    const Usuario ana = registrarAna();

    EXPECT_EQ(servicio.registrarUso(ana.id, static_cast<int64_t>(kCuota)).disponibleBytes(), 0U);
    EXPECT_EQ(errorDe([&] { servicio.registrarUso(ana.id, 1); }), TipoError::CuotaExcedida);
    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).usadoBytes, kCuota) << "un rechazo no cambia nada";
    EXPECT_NO_THROW(servicio.registrarUso(ana.id, 0));
}

TEST_F(ServicioUsuariosTest, UsoQueSuperaLaCuotaNoCambiaNada) {
    const Usuario ana = registrarAna();
    servicio.registrarUso(ana.id, 600);

    EXPECT_EQ(errorDe([&] { servicio.registrarUso(ana.id, 401); }), TipoError::CuotaExcedida);
    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).usadoBytes, 600U);
    EXPECT_EQ(errorDe([&] { servicio.registrarUso(ana.id, std::numeric_limits<int64_t>::max()); }),
              TipoError::CuotaExcedida);
}

TEST_F(ServicioUsuariosTest, UsoNuncaBajaDeCero) {
    const Usuario ana = registrarAna();
    servicio.registrarUso(ana.id, 100);

    EXPECT_EQ(servicio.registrarUso(ana.id, -500).usadoBytes, 0U);
    EXPECT_EQ(servicio.registrarUso(ana.id, -1).usadoBytes, 0U);
    EXPECT_EQ(servicio.registrarUso(ana.id, std::numeric_limits<int64_t>::min()).usadoBytes, 0U)
        << "el menor int64_t no debe desbordar al cambiarle el signo";
}

TEST_F(ServicioUsuariosTest, UsoDeUnUsuarioInexistenteOEliminadoEsNoEncontrado) {
    EXPECT_EQ(errorDe([&] { servicio.registrarUso(99, 10); }), TipoError::NoEncontrado);

    const Usuario ana = registrarAna();
    servicio.eliminar(ana.id, como(ana.id));
    EXPECT_EQ(errorDe([&] { servicio.registrarUso(ana.id, 10); }), TipoError::NoEncontrado);
}

TEST_F(ServicioUsuariosTest, LaCuotaNoCambiaPorNingunCamino) {
    const Usuario ana = registrarAna();
    servicio.registrarUso(ana.id, 10);
    servicio.actualizar(ana.id, como(ana.id), {{"email", "nuevo@correo.com"}});
    servicio.registrarUso(ana.id, -10);

    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).cuotaBytes, kCuota);
}

TEST_F(ServicioUsuariosTest, VariosHilosReservandoNoSuperanLaCuota) {
    const Usuario ana = registrarAna();
    constexpr int kHilos = 32;
    constexpr int64_t kReserva = 100;  // caben exactamente 10 de las 32
    std::atomic<int> aceptadas{0};
    std::atomic<int> rechazadas{0};

    std::vector<std::thread> hilos;
    for (int i = 0; i < kHilos; ++i) {
        hilos.emplace_back([&] {
            try {
                servicio.registrarUso(ana.id, kReserva);
                ++aceptadas;
            } catch (const ErrorApi& error) {
                EXPECT_EQ(error.tipo(), TipoError::CuotaExcedida);
                ++rechazadas;
            }
        });
    }
    for (auto& hilo : hilos) hilo.join();

    EXPECT_EQ(aceptadas, 10);
    EXPECT_EQ(rechazadas, kHilos - 10);
    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).usadoBytes, kCuota);
}

TEST_F(ServicioUsuariosTest, VariosHilosReservandoYLiberandoDejanElUsoEnCero) {
    const Usuario ana = registrarAna();
    std::vector<std::thread> hilos;
    for (int i = 0; i < 8; ++i) {
        hilos.emplace_back([&] {
            for (int j = 0; j < 50; ++j) {
                servicio.registrarUso(ana.id, 10);
                servicio.registrarUso(ana.id, -10);
            }
        });
    }
    for (auto& hilo : hilos) hilo.join();

    EXPECT_EQ(servicio.obtener(ana.id, como(ana.id)).usadoBytes, 0U);
}

TEST_F(ServicioUsuariosTest, VariosHilosRegistrandoElMismoNombreSoloCreanUno) {
    std::atomic<int> creados{0};
    std::atomic<int> conflictos{0};

    std::vector<std::thread> hilos;
    for (int i = 0; i < 16; ++i) {
        hilos.emplace_back([&, i] {
            json datos = datosDeAna();
            datos["email"] = "ana" + std::to_string(i) + "@correo.com";  // el email es distinto
            try {
                servicio.registrar(datos);
                ++creados;
            } catch (const ErrorApi& error) {
                EXPECT_EQ(error.tipo(), TipoError::Conflicto);
                ++conflictos;
            }
        });
    }
    for (auto& hilo : hilos) hilo.join();

    EXPECT_EQ(creados, 1);
    EXPECT_EQ(conflictos, 15);
    EXPECT_EQ(repositorio.cantidadActivos(), 1U);
}

TEST(ServicioUsuariosConArchivosTest, LaCuotaAtomicaTambienVaConElRepositorioReal) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    HasherFalso hasher;
    ServicioUsuarios servicio(repositorio, hasher, kCuota);
    const Usuario ana = servicio.registrar(datosDeAna());

    std::atomic<int> aceptadas{0};
    std::vector<std::thread> hilos;
    for (int i = 0; i < 24; ++i) {
        hilos.emplace_back([&] {
            try {
                servicio.registrarUso(ana.id, 100);
                ++aceptadas;
            } catch (const ErrorApi&) {
            }
        });
    }
    for (auto& hilo : hilos) hilo.join();

    EXPECT_EQ(aceptadas, 10);
    EXPECT_EQ(servicio.obtener(ana.id, Solicitante::deUsuario(ana.id)).usadoBytes, kCuota);
}

TEST_F(ServicioUsuariosTest, AlmacenamientoDisponibleDelegaEnElRepositorio) {
    EXPECT_TRUE(servicio.almacenamientoDisponible());
    repositorio.simularFalloDeDisco(true);
    EXPECT_FALSE(servicio.almacenamientoDisponible());
}

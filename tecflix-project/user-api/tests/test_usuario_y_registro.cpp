#include <gtest/gtest.h>

#include <cstring>

#include "hasher_clave.hpp"
#include "registro_usuario.hpp"
#include "usuario.hpp"

using namespace tecflix::usuarios;

namespace {

Usuario usuarioDePrueba() {
    Usuario usuario;
    usuario.id = 42;
    usuario.nombreUsuario = "ana.perez";
    usuario.email = "ana@correo.com";
    usuario.cuotaBytes = 1000;
    usuario.usadoBytes = 250;
    usuario.fechaRegistro = 1700000000;
    usuario.activo = true;
    usuario.credenciales.sal.fill(7);
    usuario.credenciales.hash.fill(9);
    return usuario;
}

}  // namespace

TEST(UsuarioTest, JsonPublicoNoIncluyeCredenciales) {
    const nlohmann::json json = usuarioDePrueba().aJson();

    EXPECT_EQ(json["id"], 42);
    EXPECT_EQ(json["nombre_usuario"], "ana.perez");
    EXPECT_EQ(json["email"], "ana@correo.com");
    EXPECT_EQ(json["cuota_bytes"], 1000);
    EXPECT_EQ(json["usado_bytes"], 250);
    EXPECT_EQ(json["disponible_bytes"], 750);
    EXPECT_EQ(json["fecha_registro"], 1700000000);
    EXPECT_EQ(json.size(), 7U);
    for (const char* secreto : {"sal", "hash", "hash_clave", "clave", "credenciales", "activo"}) {
        EXPECT_FALSE(json.contains(secreto)) << secreto;
    }
}

TEST(UsuarioTest, JsonDeCuota) {
    const nlohmann::json json = usuarioDePrueba().cuotaAJson();

    EXPECT_EQ(json, (nlohmann::json{{"cuota_bytes", 1000}, {"usado_bytes", 250}, {"disponible_bytes", 750}}));
}

TEST(UsuarioTest, DisponibleNuncaEsNegativo) {
    Usuario usuario = usuarioDePrueba();
    usuario.usadoBytes = 1000;
    EXPECT_EQ(usuario.disponibleBytes(), 0U);
    usuario.usadoBytes = 5000;  // no debería pasar, pero no debe dar la vuelta
    EXPECT_EQ(usuario.disponibleBytes(), 0U);
}

TEST(UsuarioTest, MinusculasSoloCambiaLetrasAscii) {
    EXPECT_EQ(aMinusculas("Ana.PEREZ-01@Correo.COM"), "ana.perez-01@correo.com");
    EXPECT_EQ(aMinusculas(""), "");
}

TEST(RegistroUsuarioTest, TamanoFijoDe176Bytes) {
    EXPECT_EQ(sizeof(RegistroUsuario), 176U);
    EXPECT_EQ(sizeof(CabeceraUsuarios), 16U);
}

TEST(RegistroUsuarioTest, ConvierteIdaYVuelta) {
    const Usuario original = usuarioDePrueba();

    const Usuario recuperado = desdeRegistro(aRegistro(original));

    EXPECT_EQ(recuperado.id, original.id);
    EXPECT_EQ(recuperado.nombreUsuario, original.nombreUsuario);
    EXPECT_EQ(recuperado.email, original.email);
    EXPECT_EQ(recuperado.cuotaBytes, original.cuotaBytes);
    EXPECT_EQ(recuperado.usadoBytes, original.usadoBytes);
    EXPECT_EQ(recuperado.fechaRegistro, original.fechaRegistro);
    EXPECT_TRUE(recuperado.activo);
    EXPECT_EQ(recuperado.credenciales.sal, original.credenciales.sal);
    EXPECT_EQ(recuperado.credenciales.hash, original.credenciales.hash);
}

TEST(RegistroUsuarioTest, UsuarioEliminadoQuedaConActivoEnCero) {
    Usuario usuario = usuarioDePrueba();
    usuario.activo = false;

    const RegistroUsuario registro = aRegistro(usuario);

    EXPECT_EQ(registro.activo, 0);
    EXPECT_FALSE(desdeRegistro(registro).activo);
}

TEST(RegistroUsuarioTest, NoEscribeBytesSinInicializar) {
    // Dos conversiones del mismo usuario dan exactamente los mismos bytes, y el relleno
    // explícito y lo que sobra de cada texto está en ceros.
    const RegistroUsuario a = aRegistro(usuarioDePrueba());
    const RegistroUsuario b = aRegistro(usuarioDePrueba());

    EXPECT_EQ(std::memcmp(&a, &b, sizeof(a)), 0);
    EXPECT_EQ(a.reservado[0] | a.reservado[1] | a.reservado[2], 0);
    for (size_t i = std::strlen("ana.perez"); i < kBytesNombreUsuario; ++i) EXPECT_EQ(a.nombre_usuario[i], '\0');
    for (size_t i = std::strlen("ana@correo.com"); i < kBytesEmail; ++i) EXPECT_EQ(a.email[i], '\0');
}

TEST(RegistroUsuarioTest, AceptaTextosDelLargoMaximo) {
    Usuario usuario = usuarioDePrueba();
    usuario.nombreUsuario = std::string(kMaxCaracteresNombreUsuario, 'n');
    usuario.email = std::string(kMaxCaracteresEmail, 'e');

    const Usuario recuperado = desdeRegistro(aRegistro(usuario));

    EXPECT_EQ(recuperado.nombreUsuario, usuario.nombreUsuario);
    EXPECT_EQ(recuperado.email, usuario.email);
}

TEST(RegistroUsuarioTest, RechazaTextosQueNoCaben) {
    Usuario largoNombre = usuarioDePrueba();
    largoNombre.nombreUsuario = std::string(kBytesNombreUsuario, 'n');
    EXPECT_THROW(aRegistro(largoNombre), std::length_error);

    Usuario largoEmail = usuarioDePrueba();
    largoEmail.email = std::string(kBytesEmail, 'e');
    EXPECT_THROW(aRegistro(largoEmail), std::length_error);
}

TEST(RegistroUsuarioTest, LeeTextoSinTerminadorNulo) {
    // Un archivo dañado con el campo lleno de letras no debe leer más allá del arreglo.
    RegistroUsuario registro = aRegistro(usuarioDePrueba());
    std::memset(registro.nombre_usuario, 'x', sizeof(registro.nombre_usuario));

    EXPECT_EQ(desdeRegistro(registro).nombreUsuario, std::string(kBytesNombreUsuario, 'x'));
}

TEST(RegistroUsuarioTest, CabeceraActualEsValida) {
    const CabeceraUsuarios cabecera = cabeceraActual();

    EXPECT_TRUE(cabeceraValida(cabecera));
    EXPECT_EQ(std::string(cabecera.magia, 4), "TFXU");
    EXPECT_EQ(cabecera.version, 1U);
    EXPECT_EQ(cabecera.tamano_registro, 176U);
}

TEST(RegistroUsuarioTest, CabeceraAjenaSeRechaza) {
    CabeceraUsuarios mala = cabeceraActual();
    mala.magia[0] = 'X';
    EXPECT_FALSE(cabeceraValida(mala));

    mala = cabeceraActual();
    mala.version = 2;
    EXPECT_FALSE(cabeceraValida(mala));

    mala = cabeceraActual();
    mala.tamano_registro = 100;
    EXPECT_FALSE(cabeceraValida(mala));
}

TEST(HasherPbkdf2Test, VerificaLaClaveCorrecta) {
    HasherPbkdf2 hasher(1000);
    const CredencialesClave credenciales = hasher.generar("mi-clave-segura");

    EXPECT_TRUE(hasher.verificar("mi-clave-segura", credenciales));
    EXPECT_FALSE(hasher.verificar("mi-clave-segurA", credenciales));
    EXPECT_FALSE(hasher.verificar("", credenciales));
}

TEST(HasherPbkdf2Test, CadaGeneracionUsaUnaSalDistinta) {
    HasherPbkdf2 hasher(1000);

    const CredencialesClave a = hasher.generar("la-misma-clave");
    const CredencialesClave b = hasher.generar("la-misma-clave");

    EXPECT_NE(a.sal, b.sal);
    EXPECT_NE(a.hash, b.hash);
    EXPECT_TRUE(hasher.verificar("la-misma-clave", a));
    EXPECT_TRUE(hasher.verificar("la-misma-clave", b));
}

TEST(HasherPbkdf2Test, ElHashNoContieneLaClave) {
    HasherPbkdf2 hasher(1000);
    const CredencialesClave credenciales = hasher.generar("clave-visible-en-texto");

    const std::string hash(credenciales.hash.begin(), credenciales.hash.end());
    EXPECT_EQ(hash.find("clave-visible"), std::string::npos);
}

TEST(HasherPbkdf2Test, ElNumeroDeIteracionesCambiaElHash) {
    HasherPbkdf2 pocas(10);
    HasherPbkdf2 muchas(2000);
    const CredencialesClave credenciales = pocas.generar("clave-de-prueba");

    EXPECT_TRUE(pocas.verificar("clave-de-prueba", credenciales));
    EXPECT_FALSE(muchas.verificar("clave-de-prueba", credenciales));
}

TEST(HasherPbkdf2Test, RechazaIteracionesInvalidas) {
    EXPECT_THROW(HasherPbkdf2(0), std::invalid_argument);
    EXPECT_THROW(HasherPbkdf2(-5), std::invalid_argument);
}

TEST(HasherPbkdf2Test, UsaCienMilIteracionesPorDefecto) {
    EXPECT_EQ(HasherPbkdf2::kIteracionesPorDefecto, 100000);
    HasherPbkdf2 porDefecto;
    const CredencialesClave credenciales = porDefecto.generar("clave-de-prueba");
    EXPECT_TRUE(porDefecto.verificar("clave-de-prueba", credenciales));
}

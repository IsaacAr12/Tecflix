#ifndef USUARIOS_REGISTRO_USUARIO_HPP
#define USUARIOS_REGISTRO_USUARIO_HPP

#include <cstdint>
#include <type_traits>

#include "usuario.hpp"

namespace tecflix::usuarios {

constexpr size_t kBytesNombreUsuario = 32;
constexpr size_t kBytesEmail = 64;
// Un byte de cada campo de texto se reserva para el '\0' final (SPEC 11.1).
constexpr size_t kMaxCaracteresNombreUsuario = kBytesNombreUsuario - 1;
constexpr size_t kMaxCaracteresEmail = kBytesEmail - 1;

// Registro de tamaño fijo de usuarios.dat (SPEC 11.1). Solo contiene tipos de tamaño fijo y
// el relleno está declarado de forma explícita, para escribirlo y leerlo byte a byte.
struct RegistroUsuario {
    uint32_t id;
    uint8_t activo;  // 1 = activo, 0 = eliminado
    uint8_t reservado[3];
    uint64_t cuota_bytes;
    uint64_t usado_bytes;
    int64_t fecha_registro;
    char nombre_usuario[kBytesNombreUsuario];
    char email[kBytesEmail];
    uint8_t sal[kLargoSal];
    uint8_t hash_clave[kLargoHash];
};

// Cabecera de 16 bytes con la que empieza usuarios.dat (SPEC 11.1).
struct CabeceraUsuarios {
    char magia[4];
    uint32_t version;
    uint32_t tamano_registro;
    uint32_t reservado;
};

constexpr uint32_t kVersionArchivo = 1;
constexpr uint64_t kTamanoCabeceraUsuarios = 16;

static_assert(std::is_trivially_copyable_v<RegistroUsuario>, "RegistroUsuario se escribe a disco byte a byte");
static_assert(sizeof(RegistroUsuario) == 176, "RegistroUsuario debe ocupar 176 bytes");
static_assert(sizeof(CabeceraUsuarios) == kTamanoCabeceraUsuarios, "La cabecera debe ocupar 16 bytes");

// Cabecera con los valores actuales (magia "TFXU", versión y tamaño del registro).
CabeceraUsuarios cabeceraActual();
bool cabeceraValida(const CabeceraUsuarios& cabecera);

// Lanza std::length_error si el nombre o el email no caben en el registro (la validación
// del servicio lo impide antes de llegar aquí).
RegistroUsuario aRegistro(const Usuario& usuario);
Usuario desdeRegistro(const RegistroUsuario& registro);

}  // namespace tecflix::usuarios

#endif  // USUARIOS_REGISTRO_USUARIO_HPP

#ifndef USUARIOS_USUARIO_HPP
#define USUARIOS_USUARIO_HPP

#include <array>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>

namespace tecflix::usuarios {

constexpr size_t kLargoSal = 16;
constexpr size_t kLargoHash = 32;

// Sal y hash PBKDF2 de la contraseña (SPEC 11.6). Nunca se guarda la contraseña.
struct CredencialesClave {
    std::array<uint8_t, kLargoSal> sal{};
    std::array<uint8_t, kLargoHash> hash{};
};

// Entidad de usuario (SPEC 11.8). No conoce el formato binario (eso es RegistroUsuario).
struct Usuario {
    uint32_t id = 0;
    std::string nombreUsuario;
    std::string email;
    uint64_t cuotaBytes = 0;
    uint64_t usadoBytes = 0;
    int64_t fechaRegistro = 0;  // segundos Unix (UTC)
    bool activo = true;         // false = eliminado (borrado lógico, SPEC 11.4)
    CredencialesClave credenciales;

    uint64_t disponibleBytes() const { return usadoBytes >= cuotaBytes ? 0 : cuotaBytes - usadoBytes; }

    // Respuesta pública del API: nunca incluye la sal ni el hash (SPEC 11.3).
    nlohmann::json aJson() const;

    // Respuesta de GET /usuarios/{id}/cuota y de POST /usuarios/{id}/uso (SPEC 6.9).
    nlohmann::json cuotaAJson() const;
};

// Minúsculas ASCII: nombre_usuario y email son únicos sin distinguir mayúsculas (SPEC 11.2).
std::string aMinusculas(const std::string& texto);

}  // namespace tecflix::usuarios

#endif  // USUARIOS_USUARIO_HPP

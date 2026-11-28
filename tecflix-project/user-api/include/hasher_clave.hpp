#ifndef USUARIOS_HASHER_CLAVE_HPP
#define USUARIOS_HASHER_CLAVE_HPP

#include <string>

#include "usuario.hpp"

namespace tecflix::usuarios {

// Cálculo y verificación del hash de las contraseñas (SPEC 11.6). Interfaz para que las
// pruebas del servicio usen una versión rápida.
class IHasherClave {
public:
    virtual ~IHasherClave() = default;

    // Hash con una sal aleatoria nueva.
    virtual CredencialesClave generar(const std::string& clave) = 0;
    // Comparación de tiempo constante.
    virtual bool verificar(const std::string& clave, const CredencialesClave& credenciales) = 0;
};

// PBKDF2-HMAC-SHA256 de OpenSSL. No se implementa criptografía propia.
class HasherPbkdf2 : public IHasherClave {
public:
    static constexpr int kIteracionesPorDefecto = 100000;

    // Lanza std::invalid_argument si iteraciones < 1.
    explicit HasherPbkdf2(int iteraciones = kIteracionesPorDefecto);

    CredencialesClave generar(const std::string& clave) override;
    bool verificar(const std::string& clave, const CredencialesClave& credenciales) override;

private:
    std::array<uint8_t, kLargoHash> derivar(const std::string& clave, const std::array<uint8_t, kLargoSal>& sal) const;

    int iteraciones_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_HASHER_CLAVE_HPP

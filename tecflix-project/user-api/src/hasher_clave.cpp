#include "hasher_clave.hpp"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <stdexcept>

namespace tecflix::usuarios {

HasherPbkdf2::HasherPbkdf2(int iteraciones) : iteraciones_(iteraciones) {
    if (iteraciones < 1) throw std::invalid_argument("Las iteraciones de PBKDF2 deben ser al menos 1");
}

std::array<uint8_t, kLargoHash> HasherPbkdf2::derivar(const std::string& clave,
                                                      const std::array<uint8_t, kLargoSal>& sal) const {
    std::array<uint8_t, kLargoHash> hash{};
    const int resultado = PKCS5_PBKDF2_HMAC(clave.data(), static_cast<int>(clave.size()), sal.data(),
                                            static_cast<int>(sal.size()), iteraciones_, EVP_sha256(),
                                            static_cast<int>(hash.size()), hash.data());
    if (resultado != 1) throw std::runtime_error("PBKDF2 falló al calcular el hash de la contraseña");
    return hash;
}

CredencialesClave HasherPbkdf2::generar(const std::string& clave) {
    CredencialesClave credenciales;
    if (RAND_bytes(credenciales.sal.data(), static_cast<int>(credenciales.sal.size())) != 1) {
        throw std::runtime_error("No se pudo generar la sal aleatoria");
    }
    credenciales.hash = derivar(clave, credenciales.sal);
    return credenciales;
}

bool HasherPbkdf2::verificar(const std::string& clave, const CredencialesClave& credenciales) {
    const auto calculado = derivar(clave, credenciales.sal);
    // Tiempo constante: no revela en qué byte difieren los hashes.
    return CRYPTO_memcmp(calculado.data(), credenciales.hash.data(), calculado.size()) == 0;
}

}  // namespace tecflix::usuarios

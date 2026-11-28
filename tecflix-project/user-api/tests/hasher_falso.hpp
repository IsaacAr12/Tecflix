#ifndef USUARIOS_TESTS_HASHER_FALSO_HPP
#define USUARIOS_TESTS_HASHER_FALSO_HPP

#include <atomic>

#include "hasher_clave.hpp"

namespace tecflix::usuarios::pruebas {

// Hash rápido y determinista (nada seguro) para las pruebas del servicio: cada sal es distinta
// y cuenta cuántas veces se calculó y verificó, para comprobar que el login de un usuario
// inexistente hace el mismo trabajo que el de uno real.
class HasherFalso : public IHasherClave {
public:
    CredencialesClave generar(const std::string& clave) override {
        CredencialesClave credenciales;
        credenciales.sal.fill(static_cast<uint8_t>(++generadas));
        credenciales.hash = calcular(clave, credenciales.sal);
        return credenciales;
    }

    bool verificar(const std::string& clave, const CredencialesClave& credenciales) override {
        ++verificaciones;
        return calcular(clave, credenciales.sal) == credenciales.hash;
    }

    std::atomic<int> generadas{0};
    std::atomic<int> verificaciones{0};

private:
    static std::array<uint8_t, kLargoHash> calcular(const std::string& clave, const std::array<uint8_t, kLargoSal>& sal) {
        std::array<uint8_t, kLargoHash> hash{};
        hash.fill(sal[0]);
        for (size_t i = 0; i < clave.size(); ++i) {
            hash[i % hash.size()] = static_cast<uint8_t>(hash[i % hash.size()] * 31 + static_cast<uint8_t>(clave[i]));
        }
        return hash;
    }
};

}  // namespace tecflix::usuarios::pruebas

#endif  // USUARIOS_TESTS_HASHER_FALSO_HPP

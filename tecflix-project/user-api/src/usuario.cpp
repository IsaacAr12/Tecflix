#include "usuario.hpp"

#include <algorithm>
#include <cctype>

namespace tecflix::usuarios {

nlohmann::json Usuario::aJson() const {
    return {{"id", id},
            {"nombre_usuario", nombreUsuario},
            {"email", email},
            {"cuota_bytes", cuotaBytes},
            {"usado_bytes", usadoBytes},
            {"disponible_bytes", disponibleBytes()},
            {"fecha_registro", fechaRegistro}};
}

nlohmann::json Usuario::cuotaAJson() const {
    return {{"cuota_bytes", cuotaBytes}, {"usado_bytes", usadoBytes}, {"disponible_bytes", disponibleBytes()}};
}

std::string aMinusculas(const std::string& texto) {
    std::string resultado = texto;
    std::transform(resultado.begin(), resultado.end(), resultado.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return resultado;
}

}  // namespace tecflix::usuarios

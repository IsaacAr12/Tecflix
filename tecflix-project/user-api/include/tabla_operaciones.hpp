#ifndef USUARIOS_TABLA_OPERACIONES_HPP
#define USUARIOS_TABLA_OPERACIONES_HPP

#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <unordered_map>

namespace tecflix::usuarios {

// Tabla id_operacion -> respuesta de las operaciones ya aplicadas (SPEC 17.6). Si Streaming
// repite un POST /usuarios/{id}/uso con el mismo X-Id-Operacion, se devuelve la misma respuesta
// sin volver a sumar. Las entradas vencen a los 10 minutos y hay un máximo de 100 000 (al
// llenarse se descarta la más vieja). Se replica con cada escritura y viaja en la instantánea,
// por eso el reloj es de pared (segundos Unix) y no monotónico. Segura entre hilos.
class TablaOperaciones {
public:
    using Reloj = std::function<int64_t()>;

    static constexpr int64_t kVigenciaSegundos = 600;
    static constexpr size_t kMaximoEntradas = 100000;

    explicit TablaOperaciones(Reloj reloj = relojDelSistema, int64_t vigenciaSegundos = kVigenciaSegundos,
                              size_t maximoEntradas = kMaximoEntradas);

    std::optional<nlohmann::json> buscar(const std::string& idOperacion);
    void guardar(const std::string& idOperacion, const nlohmann::json& respuesta);
    void guardar(const std::string& idOperacion, const nlohmann::json& respuesta, int64_t momento);

    // [[id, respuesta, momento], ...] en orden de llegada.
    nlohmann::json exportar();
    // Reemplaza el contenido por el de exportar() (instantánea). Ignora elementos mal formados.
    void importar(const nlohmann::json& datos);

    size_t tamano();

    static int64_t relojDelSistema();

private:
    struct Entrada {
        nlohmann::json respuesta;
        int64_t momento;
    };

    void limpiarVencidas(int64_t ahora);
    void guardarSinCandado(const std::string& idOperacion, const nlohmann::json& respuesta, int64_t momento);

    Reloj reloj_;
    int64_t vigencia_;
    size_t maximo_;
    std::mutex mutex_;
    std::unordered_map<std::string, Entrada> entradas_;
    std::deque<std::string> orden_;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_TABLA_OPERACIONES_HPP

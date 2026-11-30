#include "tabla_operaciones.hpp"

#include <ctime>

namespace tecflix::usuarios {

int64_t TablaOperaciones::relojDelSistema() { return static_cast<int64_t>(std::time(nullptr)); }

TablaOperaciones::TablaOperaciones(Reloj reloj, int64_t vigenciaSegundos, size_t maximoEntradas)
    : reloj_(std::move(reloj)), vigencia_(vigenciaSegundos), maximo_(maximoEntradas) {}

void TablaOperaciones::limpiarVencidas(int64_t ahora) {
    // orden_ puede tener ids que ya se reemplazaron; solo se borra la entrada si sigue vencida.
    while (!orden_.empty()) {
        const auto encontrada = entradas_.find(orden_.front());
        if (encontrada != entradas_.end() && ahora - encontrada->second.momento < vigencia_) break;
        if (encontrada != entradas_.end()) entradas_.erase(encontrada);
        orden_.pop_front();
    }
}

std::optional<nlohmann::json> TablaOperaciones::buscar(const std::string& idOperacion) {
    const std::lock_guard<std::mutex> candado(mutex_);
    limpiarVencidas(reloj_());
    const auto encontrada = entradas_.find(idOperacion);
    if (encontrada == entradas_.end()) return std::nullopt;
    return encontrada->second.respuesta;
}

void TablaOperaciones::guardarSinCandado(const std::string& idOperacion, const nlohmann::json& respuesta,
                                         int64_t momento) {
    if (idOperacion.empty()) return;
    const bool nueva = entradas_.find(idOperacion) == entradas_.end();
    entradas_[idOperacion] = Entrada{respuesta, momento};
    if (nueva) orden_.push_back(idOperacion);
    while (entradas_.size() > maximo_ && !orden_.empty()) {
        entradas_.erase(orden_.front());
        orden_.pop_front();
    }
}

void TablaOperaciones::guardar(const std::string& idOperacion, const nlohmann::json& respuesta) {
    guardar(idOperacion, respuesta, reloj_());
}

void TablaOperaciones::guardar(const std::string& idOperacion, const nlohmann::json& respuesta, int64_t momento) {
    const std::lock_guard<std::mutex> candado(mutex_);
    limpiarVencidas(reloj_());
    guardarSinCandado(idOperacion, respuesta, momento);
}

nlohmann::json TablaOperaciones::exportar() {
    const std::lock_guard<std::mutex> candado(mutex_);
    limpiarVencidas(reloj_());
    nlohmann::json lista = nlohmann::json::array();
    for (const auto& id : orden_) {
        const auto encontrada = entradas_.find(id);
        if (encontrada != entradas_.end()) lista.push_back({id, encontrada->second.respuesta, encontrada->second.momento});
    }
    return lista;
}

void TablaOperaciones::importar(const nlohmann::json& datos) {
    const std::lock_guard<std::mutex> candado(mutex_);
    entradas_.clear();
    orden_.clear();
    if (!datos.is_array()) return;
    for (const auto& elemento : datos) {
        if (!elemento.is_array() || elemento.size() != 3 || !elemento[0].is_string() || !elemento[2].is_number_integer()) {
            continue;
        }
        guardarSinCandado(elemento[0].get<std::string>(), elemento[1], elemento[2].get<int64_t>());
    }
    limpiarVencidas(reloj_());
}

size_t TablaOperaciones::tamano() {
    const std::lock_guard<std::mutex> candado(mutex_);
    limpiarVencidas(reloj_());
    return entradas_.size();
}

}  // namespace tecflix::usuarios

#include "tabla_operaciones.hpp"

namespace tecflix::usuarios {

TablaOperaciones::TablaOperaciones() : TablaOperaciones(Opciones{}) {}

TablaOperaciones::TablaOperaciones(Opciones opciones) : opciones_(std::move(opciones)) {}

std::chrono::steady_clock::time_point TablaOperaciones::ahora() const {
    return opciones_.reloj ? opciones_.reloj() : std::chrono::steady_clock::now();
}

void TablaOperaciones::purgarVencidas(std::chrono::steady_clock::time_point momento) {
    while (!orden_.empty()) {
        const auto encontrada = entradas_.find(orden_.front());
        // El id pudo guardarse de nuevo más tarde: solo se borra si esta es su entrada vigente.
        if (encontrada != entradas_.end() && momento - encontrada->second.guardada < opciones_.vigencia) break;
        if (encontrada != entradas_.end()) entradas_.erase(encontrada);
        orden_.pop_front();
    }
}

std::optional<nlohmann::json> TablaOperaciones::buscar(const std::string& idOperacion) {
    const std::lock_guard<std::mutex> candado(mutex_);
    purgarVencidas(ahora());
    const auto encontrada = entradas_.find(idOperacion);
    if (encontrada == entradas_.end()) return std::nullopt;
    return encontrada->second.respuesta;
}

void TablaOperaciones::guardarSinCandado(const std::string& idOperacion, const nlohmann::json& respuesta,
                                         std::chrono::steady_clock::time_point momento) {
    if (idOperacion.empty()) return;
    if (entradas_.count(idOperacion) == 0) {
        while (entradas_.size() >= opciones_.maximo && !orden_.empty()) {
            entradas_.erase(orden_.front());
            orden_.pop_front();
        }
        orden_.push_back(idOperacion);
        entradas_[idOperacion] = Entrada{respuesta, momento};
    } else {
        // No se mueve en orden_: conserva su vencimiento original.
        entradas_[idOperacion].respuesta = respuesta;
    }
}

void TablaOperaciones::guardar(const std::string& idOperacion, const nlohmann::json& respuesta) {
    const std::lock_guard<std::mutex> candado(mutex_);
    const auto momento = ahora();
    purgarVencidas(momento);
    guardarSinCandado(idOperacion, respuesta, momento);
}

nlohmann::json TablaOperaciones::exportar() {
    const std::lock_guard<std::mutex> candado(mutex_);
    purgarVencidas(ahora());
    nlohmann::json resultado = nlohmann::json::object();
    for (const std::string& id : orden_) {
        const auto encontrada = entradas_.find(id);
        if (encontrada != entradas_.end()) resultado[id] = encontrada->second.respuesta;
    }
    return resultado;
}

void TablaOperaciones::importar(const nlohmann::json& entradas) {
    const std::lock_guard<std::mutex> candado(mutex_);
    entradas_.clear();
    orden_.clear();
    if (!entradas.is_object()) return;
    const auto momento = ahora();
    for (const auto& [id, respuesta] : entradas.items()) guardarSinCandado(id, respuesta, momento);
}

size_t TablaOperaciones::tamano() {
    const std::lock_guard<std::mutex> candado(mutex_);
    purgarVencidas(ahora());
    return entradas_.size();
}

}  // namespace tecflix::usuarios

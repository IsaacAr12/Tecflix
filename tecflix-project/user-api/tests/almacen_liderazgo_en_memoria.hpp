#ifndef USUARIOS_TESTS_ALMACEN_LIDERAZGO_EN_MEMORIA_HPP
#define USUARIOS_TESTS_ALMACEN_LIDERAZGO_EN_MEMORIA_HPP

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <stdexcept>

#include "gestor_liderazgo.hpp"

namespace tecflix::usuarios::pruebas {

// Imita el documento de liderazgo de MongoDB (SPEC 17.2) con un reloj "del servidor" manual,
// para probar el liderazgo sin esperar ni depender de MongoDB.
class AlmacenLiderazgoEnMemoria : public IAlmacenLiderazgo {
public:
    void asegurarDocumento(const std::vector<std::string>& nodos) override {
        fallarSiCaido();
        const std::lock_guard<std::mutex> candado(mutex_);
        if (existe_) return;
        existe_ = true;
        documento_ = EstadoLiderazgo{"", 0, nodos};
        expiraMs_ = 0;
    }

    std::optional<EstadoLiderazgo> renovar(const std::string& nodo, int leaseSegundos) override {
        fallarSiCaido();
        const std::lock_guard<std::mutex> candado(mutex_);
        ++renovaciones;
        if (!existe_ || !documento_.estaAlDia(nodo)) return std::nullopt;
        if (documento_.lider != nodo && expiraMs_ >= ahoraMs) return std::nullopt;
        if (documento_.lider != nodo) {
            documento_.lider = nodo;
            ++documento_.epoca;
        }
        expiraMs_ = ahoraMs + int64_t{leaseSegundos} * 1000;
        return documento_;
    }

    std::optional<EstadoLiderazgo> leer() override {
        fallarSiCaido();
        const std::lock_guard<std::mutex> candado(mutex_);
        if (!existe_) return std::nullopt;
        return documento_;
    }

    bool cambiarAlDia(const std::string& lider, uint64_t epoca, const std::string& nodo, bool agregar) override {
        fallarSiCaido();
        const std::lock_guard<std::mutex> candado(mutex_);
        if (!existe_ || documento_.lider != lider || documento_.epoca != epoca) return false;
        auto& lista = documento_.alDia;
        const auto encontrado = std::find(lista.begin(), lista.end(), nodo);
        if (agregar && encontrado == lista.end()) lista.push_back(nodo);
        if (!agregar && encontrado != lista.end()) lista.erase(encontrado);
        return true;
    }

    EstadoLiderazgo documento() {
        const std::lock_guard<std::mutex> candado(mutex_);
        return documento_;
    }

    // Hace vencer el lease actual.
    void vencerLease() { ahoraMs += 60000; }

    std::atomic<bool> caido{false};
    std::atomic<int64_t> ahoraMs{1000000};
    std::atomic<int> renovaciones{0};

private:
    void fallarSiCaido() const {
        if (caido) throw std::runtime_error("MongoDB no responde (simulado)");
    }

    std::mutex mutex_;
    bool existe_ = false;
    EstadoLiderazgo documento_;
    int64_t expiraMs_ = 0;
};

// Reloj monotónico manual para GestorLiderazgo.
class RelojManual {
public:
    std::chrono::steady_clock::time_point ahora() const { return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(transcurrido_.load())); }
    void avanzar(std::chrono::milliseconds cantidad) { transcurrido_ += std::chrono::steady_clock::duration(cantidad).count(); }
    GestorLiderazgo::Reloj funcion() {
        return [this] { return ahora(); };
    }

private:
    std::atomic<std::chrono::steady_clock::rep> transcurrido_{std::chrono::steady_clock::duration(std::chrono::hours(1)).count()};
};

}  // namespace tecflix::usuarios::pruebas

#endif  // USUARIOS_TESTS_ALMACEN_LIDERAZGO_EN_MEMORIA_HPP

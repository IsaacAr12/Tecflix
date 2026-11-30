#ifndef USUARIOS_TESTS_ALMACEN_LIDERAZGO_MEMORIA_HPP
#define USUARIOS_TESTS_ALMACEN_LIDERAZGO_MEMORIA_HPP

#include <atomic>
#include <chrono>
#include <mutex>
#include <stdexcept>

#include "almacen_liderazgo.hpp"

namespace tecflix::usuarios::pruebas {

// Reloj monotónico que solo avanza cuando la prueba lo pide. Seguro entre hilos.
class RelojManual {
public:
    std::chrono::steady_clock::time_point ahora() const {
        return std::chrono::steady_clock::time_point(std::chrono::milliseconds(milisegundos_.load()));
    }
    void avanzar(std::chrono::milliseconds cuanto) { milisegundos_ += cuanto.count(); }
    // Para inyectarlo en GestorLiderazgo::Opciones::reloj.
    std::function<std::chrono::steady_clock::time_point()> funcion() {
        return [this] { return ahora(); };
    }

private:
    std::atomic<int64_t> milisegundos_{1000000};
};

// Almacén de liderazgo en memoria con las mismas reglas que AlmacenLiderazgoMongo (SPEC 17.2).
// La "hora del servidor" es un RelojManual, así las pruebas vencen el lease sin esperar.
// Varias instancias de GestorLiderazgo pueden compartirlo (como compartirían MongoDB).
class AlmacenLiderazgoMemoria : public IAlmacenLiderazgo {
public:
    explicit AlmacenLiderazgoMemoria(RelojManual& reloj) : reloj_(reloj) {}

    void asegurarDocumento(const std::vector<std::string>& nodos) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        verificar();
        if (existe_) return;
        existe_ = true;
        estado_ = EstadoLiderazgo{};
        estado_.alDia = nodos;
        expira_ = std::chrono::steady_clock::time_point{};
    }

    EstadoLiderazgo renovar(const std::string& nodo, int64_t leaseMilisegundos) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        verificar();
        ++renovaciones;
        const auto ahora = reloj_.ahora();
        const bool puede = existe_ && estado_.estaAlDia(nodo) && (estado_.lider == nodo || expira_ < ahora);
        if (puede) {
            if (estado_.lider != nodo) {
                estado_.lider = nodo;
                ++estado_.epoca;
            }
            expira_ = ahora + std::chrono::milliseconds(leaseMilisegundos);
        }
        return copia(nodo);
    }

    EstadoLiderazgo leer(const std::string& nodo) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        verificar();
        return copia(nodo);
    }

    bool quitarDeAlDia(const std::string& nodo, const std::string& lider, int64_t epoca) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        verificar();
        if (estado_.lider != lider || estado_.epoca != epoca) return false;
        auto& lista = estado_.alDia;
        lista.erase(std::remove(lista.begin(), lista.end(), nodo), lista.end());
        return true;
    }

    bool agregarAAlDia(const std::string& nodo, const std::string& lider, int64_t epoca) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        verificar();
        if (estado_.lider != lider || estado_.epoca != epoca) return false;
        if (!estado_.estaAlDia(nodo)) estado_.alDia.push_back(nodo);
        return true;
    }

    void liberar(const std::string& lider, int64_t epoca) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        verificar();
        if (estado_.lider == lider && estado_.epoca == epoca) expira_ = std::chrono::steady_clock::time_point{};
        ++liberaciones;
    }

    // Simula MongoDB caído: todos los métodos lanzan.
    void simularCaida(bool caido) { caido_ = caido; }
    // Acceso directo para preparar escenarios.
    EstadoLiderazgo estado() {
        const std::lock_guard<std::mutex> candado(mutex_);
        return copia("");
    }
    void fijarAlDia(std::vector<std::string> nodos) {
        const std::lock_guard<std::mutex> candado(mutex_);
        estado_.alDia = std::move(nodos);
    }

    std::atomic<int> renovaciones{0};
    std::atomic<int> liberaciones{0};

private:
    void verificar() const {
        if (caido_) throw std::runtime_error("MongoDB no responde");
    }
    EstadoLiderazgo copia(const std::string& nodo) const {
        EstadoLiderazgo resultado = estado_;
        resultado.soyLider = !nodo.empty() && estado_.lider == nodo;
        return resultado;
    }

    RelojManual& reloj_;
    std::mutex mutex_;
    bool existe_ = false;
    EstadoLiderazgo estado_;
    std::chrono::steady_clock::time_point expira_{};
    std::atomic<bool> caido_{false};
};

}  // namespace tecflix::usuarios::pruebas

#endif  // USUARIOS_TESTS_ALMACEN_LIDERAZGO_MEMORIA_HPP

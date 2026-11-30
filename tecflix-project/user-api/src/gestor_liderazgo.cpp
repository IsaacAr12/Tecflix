#include "gestor_liderazgo.hpp"

#include <iostream>

#include "tecflix/configuracion.hpp"

namespace tecflix::usuarios {

GestorLiderazgo::GestorLiderazgo(IAlmacenLiderazgo& almacen, std::string nodo, std::string par, Opciones opciones)
    : almacen_(almacen),
      nodo_(std::move(nodo)),
      par_(std::move(par)),
      opciones_(std::move(opciones)),
      metricaPrimario_("liderazgo_es_primario", "1 si esta instancia de Usuarios es el primario"),
      metricaCambios_("liderazgo_cambios_total", "Veces que esta instancia cambió de rol"),
      metricaEpoca_("liderazgo_epoca", "Época del liderazgo que conoce esta instancia") {
    if (opciones_.renovar.count() <= 0 || opciones_.lease <= 2 * opciones_.renovar) {
        throw ErrorConfiguracion("LIDERAZGO_LEASE_SEG debe ser mayor que 2 x LIDERAZGO_RENOVAR_SEG");
    }
}

GestorLiderazgo::~GestorLiderazgo() { detener(); }

std::chrono::steady_clock::time_point GestorLiderazgo::ahora() const {
    return opciones_.reloj ? opciones_.reloj() : std::chrono::steady_clock::now();
}

void GestorLiderazgo::alCambiarRol(AvisoCambioRol aviso) {
    const std::lock_guard<std::mutex> candado(mutex_);
    aviso_ = std::move(aviso);
}

void GestorLiderazgo::cambiarRol(bool primario) {
    if (primario_.exchange(primario) == primario) return;
    metricaPrimario_.sumar(primario ? 1 : -1);
    metricaCambios_.sumar(1, {{"rol", primario ? "primario" : "replica"}});
    std::cerr << "[user-api] Nodo " << nodo_ << ": ahora es " << (primario ? "primario" : "réplica") << " (época "
              << epoca_.load() << ")\n";
    AvisoCambioRol aviso;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        aviso = aviso_;
    }
    if (aviso) aviso(primario);
}

void GestorLiderazgo::aplicarEstado(const EstadoLiderazgo& estado, std::chrono::steady_clock::time_point inicio) {
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        ultimoEstado_ = estado;
        if (estado.soyLider) ultimaRenovacion_ = inicio;
    }
    const int64_t anterior = epoca_.exchange(estado.epoca);
    if (anterior != estado.epoca) metricaEpoca_.sumar(estado.epoca - anterior);
    // Sigue siendo líder pero con otra época: entre dos renovaciones otro nodo tuvo el liderazgo
    // (el hilo estuvo bloqueado más que el lease). Es un mandato nuevo y se avisa como tal.
    if (estado.soyLider && primario_.load() && anterior != estado.epoca) cambiarRol(false);
    cambiarRol(estado.soyLider);
}

void GestorLiderazgo::renovar() {
    // Se mide desde que se ENVÍA la renovación (17.2, paso 3).
    const auto inicio = ahora();
    try {
        aplicarEstado(almacen_.renovar(nodo_, opciones_.lease.count()), inicio);
    } catch (const std::exception& e) {
        // Sin MongoDB: el rol no cambia aquí; si era primario, puedeEscribir() lo baja a los 6 s.
        std::cerr << "[user-api] No se pudo renovar el liderazgo: " << e.what() << "\n";
        puedeEscribir();
    }
}

void GestorLiderazgo::arrancar() {
    try {
        almacen_.asegurarDocumento({nodo_, par_});
    } catch (const std::exception& e) {
        std::cerr << "[user-api] No se pudo crear el documento de liderazgo: " << e.what() << "\n";
    }
    renovar();
}

bool GestorLiderazgo::puedeEscribir() {
    if (!primario_.load()) return false;
    std::chrono::steady_clock::time_point ultima;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        ultima = ultimaRenovacion_;
    }
    if (ahora() - ultima < opciones_.lease - 2 * opciones_.renovar) return true;
    cambiarRol(false);
    return false;
}

bool GestorLiderazgo::estaAlDia(const std::string& nodo) const {
    const std::lock_guard<std::mutex> candado(mutex_);
    return ultimoEstado_.estaAlDia(nodo);
}

bool GestorLiderazgo::quitarDeAlDia(const std::string& nodo) {
    if (!primario_.load()) return false;
    try {
        if (!almacen_.quitarDeAlDia(nodo, nodo_, epoca_.load())) return false;
    } catch (const std::exception& e) {
        std::cerr << "[user-api] No se pudo sacar a " << nodo << " de al_dia: " << e.what() << "\n";
        return false;
    }
    const std::lock_guard<std::mutex> candado(mutex_);
    auto& lista = ultimoEstado_.alDia;
    lista.erase(std::remove(lista.begin(), lista.end(), nodo), lista.end());
    return true;
}

bool GestorLiderazgo::agregarAAlDia(const std::string& nodo) {
    if (!primario_.load()) return false;
    try {
        if (!almacen_.agregarAAlDia(nodo, nodo_, epoca_.load())) return false;
    } catch (const std::exception& e) {
        std::cerr << "[user-api] No se pudo agregar a " << nodo << " a al_dia: " << e.what() << "\n";
        return false;
    }
    const std::lock_guard<std::mutex> candado(mutex_);
    if (!ultimoEstado_.estaAlDia(nodo)) ultimoEstado_.alDia.push_back(nodo);
    return true;
}

void GestorLiderazgo::renunciar() { cambiarRol(false); }

void GestorLiderazgo::refrescar() {
    try {
        const EstadoLiderazgo estado = almacen_.leer(nodo_);
        const std::lock_guard<std::mutex> candado(mutex_);
        ultimoEstado_.alDia = estado.alDia;  // solo al_dia: el rol lo deciden las renovaciones
    } catch (const std::exception& e) {
        std::cerr << "[user-api] No se pudo leer el documento de liderazgo: " << e.what() << "\n";
    }
}

void GestorLiderazgo::iniciar() {
    {
        const std::lock_guard<std::mutex> candado(mutexHilo_);
        if (hilo_.joinable()) return;
        detenido_ = false;
    }
    hilo_ = std::thread([this] { bucle(); });
}

void GestorLiderazgo::bucle() {
    std::unique_lock<std::mutex> candado(mutexHilo_);
    while (!detenido_) {
        candado.unlock();
        renovar();
        candado.lock();
        despertar_.wait_for(candado, opciones_.renovar, [this] { return detenido_; });
    }
}

void GestorLiderazgo::detener() {
    {
        const std::lock_guard<std::mutex> candado(mutexHilo_);
        detenido_ = true;
    }
    despertar_.notify_all();
    if (hilo_.joinable()) hilo_.join();
    if (primario_.load()) {
        try {
            almacen_.liberar(nodo_, epoca_.load());
        } catch (const std::exception&) {
            // Si no se puede, el lease vence solo.
        }
        cambiarRol(false);
    }
}

}  // namespace tecflix::usuarios

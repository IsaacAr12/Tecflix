#include "gestor_liderazgo.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace tecflix::usuarios {

bool EstadoLiderazgo::estaAlDia(const std::string& nodo) const {
    return std::find(alDia.begin(), alDia.end(), nodo) != alDia.end();
}

GestorLiderazgo::GestorLiderazgo(IAlmacenLiderazgo& almacen, Opciones opciones)
    : almacen_(almacen),
      opciones_(std::move(opciones)),
      esPrimarioMetrica_("liderazgo_es_primario", "1 si esta instancia es la primaria del API de Usuarios"),
      epocaMetrica_("liderazgo_epoca", "Época del liderazgo que conoce esta instancia"),
      cambios_("liderazgo_cambios_total", "Veces que esta instancia pasó a ser primaria") {
    if (opciones_.nodo.empty() || opciones_.par.empty() || opciones_.nodo == opciones_.par) {
        throw std::invalid_argument("El nodo y su par deben tener NODO_ID distintos y no vacíos");
    }
    if (opciones_.renovar.count() <= 0 || opciones_.lease <= 2 * opciones_.renovar) {
        throw std::invalid_argument("LIDERAZGO_LEASE_SEG debe ser mayor que 2 × LIDERAZGO_RENOVAR_SEG");
    }
}

GestorLiderazgo::~GestorLiderazgo() { detener(); }

std::chrono::steady_clock::time_point GestorLiderazgo::ahora() const {
    return opciones_.reloj ? opciones_.reloj() : std::chrono::steady_clock::now();
}

void GestorLiderazgo::notificar(bool esPrimario, uint64_t epoca) {
    esPrimarioMetrica_.sumar(esPrimario ? 1 : -1);
    if (alCambiarRol_) alCambiarRol_(esPrimario, epoca);
}

bool GestorLiderazgo::dejarDeSerPrimario() {
    if (!primario_) return false;
    primario_ = false;
    return true;
}

void GestorLiderazgo::renovarAhora() {
    if (!documentoCreado_) {
        try {
            almacen_.asegurarDocumento({opciones_.nodo, opciones_.par});
            documentoCreado_ = true;
        } catch (const std::exception& e) {
            std::cerr << "[user-api] No se pudo crear el documento de liderazgo: " << e.what() << "\n";
            puedeEscribir();  // aplica el auto-fencing aunque no haya renovación
            return;
        }
    }
    if (tomaPausada_ && !esPrimario()) return;

    const auto inicio = ahora();  // se mide desde que se ENVÍA la renovación (17.2, paso 3)
    std::optional<EstadoLiderazgo> estado;
    bool soyLider = false;
    try {
        estado = almacen_.renovar(opciones_.nodo, static_cast<int>(opciones_.lease.count()));
        soyLider = estado && estado->lider == opciones_.nodo;
        if (!soyLider) estado = almacen_.leer();
    } catch (const std::exception& e) {
        std::cerr << "[user-api] No se pudo renovar el liderazgo: " << e.what() << "\n";
        puedeEscribir();
        return;
    }

    bool cambio = false;
    bool primarioAhora = false;
    uint64_t epoca = 0;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        if (estado) {
            epoca_ = std::max(epoca_, estado->epoca);
            parAlDia_ = estado->estaAlDia(opciones_.par);
        }
        if (soyLider) {
            cambio = !primario_;
            primario_ = true;
            epoca_ = estado->epoca;
            ultimaRenovacion_ = inicio;
        } else {
            cambio = dejarDeSerPrimario();
        }
        primarioAhora = primario_;
        epoca = epoca_;
    }
    if (epoca != epocaPublicada_) {
        epocaMetrica_.sumar(static_cast<int64_t>(epoca) - static_cast<int64_t>(epocaPublicada_));
        epocaPublicada_ = epoca;
    }
    if (cambio) {
        if (primarioAhora) {
            cambios_.sumar();
            std::cout << "[user-api] " << opciones_.nodo << " es el primario (época " << epoca << ")" << std::endl;
        } else {
            std::cout << "[user-api] " << opciones_.nodo << " dejó de ser primario" << std::endl;
        }
        notificar(primarioAhora, epoca);
    }
}

bool GestorLiderazgo::puedeEscribir() {
    uint64_t epoca = 0;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        if (!primario_) return false;
        if (ahora() - ultimaRenovacion_ < opciones_.lease - 2 * opciones_.renovar) return true;
        primario_ = false;
        epoca = epoca_;
    }
    std::cerr << "[user-api] El lease venció sin renovarse; " << opciones_.nodo << " pasa a réplica\n";
    notificar(false, epoca);
    return false;
}

bool GestorLiderazgo::esPrimario() const {
    const std::lock_guard<std::mutex> candado(mutex_);
    return primario_;
}

uint64_t GestorLiderazgo::epoca() const {
    const std::lock_guard<std::mutex> candado(mutex_);
    return epoca_;
}

bool GestorLiderazgo::parAlDia() const {
    const std::lock_guard<std::mutex> candado(mutex_);
    return parAlDia_;
}

void GestorLiderazgo::declararReplica(const std::string& motivo) {
    uint64_t epoca = 0;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        if (!dejarDeSerPrimario()) return;
        epoca = epoca_;
    }
    std::cerr << "[user-api] " << opciones_.nodo << " pasa a réplica: " << motivo << "\n";
    notificar(false, epoca);
}

bool GestorLiderazgo::cambiarParEnAlDia(bool agregar) {
    uint64_t epoca = 0;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        if (!primario_) return false;
        if (parAlDia_ == agregar) return true;
        epoca = epoca_;
    }
    bool hecho = false;
    try {
        hecho = almacen_.cambiarAlDia(opciones_.nodo, epoca, opciones_.par, agregar);
    } catch (const std::exception& e) {
        std::cerr << "[user-api] No se pudo actualizar al_dia: " << e.what() << "\n";
    }
    if (!hecho) {
        declararReplica(agregar ? "no pudo agregar al par a al_dia" : "no pudo sacar al par de al_dia");
        return false;
    }
    const std::lock_guard<std::mutex> candado(mutex_);
    parAlDia_ = agregar;
    return true;
}

bool GestorLiderazgo::quitarParDeAlDia() { return cambiarParEnAlDia(false); }

bool GestorLiderazgo::agregarParAAlDia() { return cambiarParEnAlDia(true); }

void GestorLiderazgo::ciclo() {
    std::unique_lock<std::mutex> candado(mutexHilo_);
    while (!detenido_) {
        candado.unlock();
        try {
            if (antesDeRenovar_) antesDeRenovar_();
        } catch (const std::exception& e) {
            std::cerr << "[user-api] Error antes de renovar el liderazgo: " << e.what() << "\n";
        }
        renovarAhora();
        candado.lock();
        despertar_.wait_for(candado, opciones_.renovar, [this] { return detenido_; });
    }
}

void GestorLiderazgo::iniciar() {
    const std::lock_guard<std::mutex> candado(mutexHilo_);
    if (hilo_.joinable()) return;
    detenido_ = false;
    hilo_ = std::thread([this] { ciclo(); });
}

void GestorLiderazgo::detener() {
    {
        const std::lock_guard<std::mutex> candado(mutexHilo_);
        detenido_ = true;
    }
    despertar_.notify_all();
    if (hilo_.joinable()) hilo_.join();
}

}  // namespace tecflix::usuarios

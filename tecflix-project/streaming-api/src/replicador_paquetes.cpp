#include "replicador_paquetes.hpp"

#include <chrono>
#include <iostream>

namespace tecflix::streaming {

namespace fs = std::filesystem;

ReplicadorPaquetes::ReplicadorPaquetes(GestorAlmacenamiento& almacenamiento, IClientePar& par,
                                       IClienteMetadata& metadata, std::string nodo)
    : almacenamiento_(almacenamiento),
      par_(par),
      metadata_(metadata),
      nodo_(std::move(nodo)),
      replicados_("paquetes_replicados_total", "Paquetes DASH copiados desde el par"),
      duracion_("replicacion_paquetes_duracion_seg", "Duración de cada copia de paquete desde el par", "s"),
      pendientesMetrica_("replicaciones_paquetes_pendientes", "Copias de paquetes en espera") {}

ReplicadorPaquetes::~ReplicadorPaquetes() { detener(); }

void ReplicadorPaquetes::iniciar() {
    const std::lock_guard<std::mutex> candado(mutex_);
    if (hilo_.joinable()) return;
    detenido_ = false;
    hilo_ = std::thread([this] { ciclo(); });
}

void ReplicadorPaquetes::detener() {
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        detenido_ = true;
    }
    hayTrabajo_.notify_all();
    if (hilo_.joinable()) hilo_.join();
}

void ReplicadorPaquetes::encolar(const std::string& id) {
    if (!GestorAlmacenamiento::idValido(id)) return;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        if (!enCola_.insert(id).second) return;
        cola_.push_back(id);
    }
    pendientesMetrica_.sumar(1);
    hayTrabajo_.notify_one();
}

size_t ReplicadorPaquetes::pendientes() const {
    const std::lock_guard<std::mutex> candado(mutex_);
    return cola_.size();
}

void ReplicadorPaquetes::ciclo() {
    std::unique_lock<std::mutex> candado(mutex_);
    while (true) {
        hayTrabajo_.wait(candado, [this] { return detenido_ || !cola_.empty(); });
        if (detenido_) return;
        const std::string id = cola_.front();
        cola_.pop_front();
        candado.unlock();
        try {
            copiar(id);
        } catch (const std::exception& e) {
            std::cerr << "[streaming-api] falló la copia del video " << id << ": " << e.what() << "\n";
        }
        pendientesMetrica_.sumar(-1);
        candado.lock();
        enCola_.erase(id);
    }
}

bool ReplicadorPaquetes::copiar(const std::string& id) {
    if (!GestorAlmacenamiento::idValido(id)) return false;
    if (almacenamiento_.paqueteCompleto(id)) {
        // Ya lo tiene (por ejemplo, lo transcodificó este nodo): solo se asegura de que Metadata lo sepa.
        metadata_.cambiarNodo(id, nodo_, true);
        return true;
    }
    const auto inicio = std::chrono::steady_clock::now();
    const auto archivos = par_.listarPaquete(id);
    if (!archivos || archivos->empty()) return false;

    const fs::path carpeta = almacenamiento_.prepararReplica(id);
    for (const auto& archivo : *archivos) {
        // Mismas reglas de nombre que la reproducción (SPEC 8.4): nada fuera de la carpeta.
        if (archivo.nombre != "manifest.mpd" && !GestorAlmacenamiento::nombreSegmentoValido(archivo.nombre)) {
            almacenamiento_.descartarReplica(id);
            return false;
        }
        const fs::path destino = carpeta / archivo.nombre;
        std::error_code error;
        if (!par_.descargarArchivo(id, archivo.nombre, destino) || fs::file_size(destino, error) != archivo.bytes ||
            error) {
            std::cerr << "[streaming-api] copia incompleta de " << id << "/" << archivo.nombre << "\n";
            almacenamiento_.descartarReplica(id);
            return false;
        }
    }
    // El video pudo borrarse mientras se copiaba: no se publica algo que ya no existe.
    if (!metadata_.obtenerInterno(id)) {
        almacenamiento_.descartarReplica(id);
        return false;
    }
    almacenamiento_.publicarReplica(id);
    metadata_.cambiarNodo(id, nodo_, true);
    replicados_.sumar();
    duracion_.registrar(std::chrono::duration<double>(std::chrono::steady_clock::now() - inicio).count());
    std::cout << "[streaming-api] paquete " << id << " copiado desde el par (" << archivos->size() << " archivos)"
              << std::endl;
    return true;
}

}  // namespace tecflix::streaming

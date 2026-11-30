#include "replicador_paquetes.hpp"

#include <chrono>
#include <iostream>

namespace tecflix::streaming {

namespace fs = std::filesystem;

ReplicadorPaquetes::ReplicadorPaquetes(GestorAlmacenamiento& almacenamiento, IClienteParStreaming& par,
                                       IClienteMetadata& metadata, std::string nodo)
    : almacenamiento_(almacenamiento), par_(par), metadata_(metadata), nodo_(std::move(nodo)) {}

ReplicadorPaquetes::~ReplicadorPaquetes() { detener(); }

void ReplicadorPaquetes::encolar(const std::string& id) {
    if (!GestorAlmacenamiento::idValido(id)) return;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        if (!encolados_.insert(id).second) return;
        cola_.push_back(id);
    }
    enCola_.sumar(1);
    hayTrabajo_.notify_one();
}

size_t ReplicadorPaquetes::pendientes() const {
    const std::lock_guard<std::mutex> candado(mutex_);
    return cola_.size();
}

bool ReplicadorPaquetes::copiar(const std::string& id) {
    if (!GestorAlmacenamiento::idValido(id)) return false;
    const auto inicio = std::chrono::steady_clock::now();
    try {
        if (!almacenamiento_.paqueteCompleto(id)) {
            const auto archivos = par_.listarPaquete(id);
            if (!archivos || archivos->empty()) return false;
            const fs::path carpeta = almacenamiento_.prepararReplica(id);
            for (const ArchivoPaquete& archivo : *archivos) {
                if (archivo.nombre != "manifest.mpd" && !GestorAlmacenamiento::nombreSegmentoValido(archivo.nombre)) {
                    throw std::runtime_error("nombre de archivo inválido: " + archivo.nombre);
                }
                const fs::path destino = carpeta / archivo.nombre;
                if (!par_.descargar(id, archivo.nombre, destino)) throw std::runtime_error("no se pudo descargar " + archivo.nombre);
                if (fs::file_size(destino) != archivo.bytes) throw std::runtime_error("tamaño distinto en " + archivo.nombre);
            }
            almacenamiento_.publicarReplica(id);
            replicados_.sumar();
            duracion_.registrar(std::chrono::duration<double>(std::chrono::steady_clock::now() - inicio).count());
        }
    } catch (const std::exception& e) {
        std::cerr << "[streaming-api] No se pudo copiar el video " << id << " desde el par: " << e.what() << "\n";
        almacenamiento_.descartarReplica(id);
        return false;
    }
    // El paquete ya está: se anota en Metadata. Si falla, la reconciliación lo vuelve a anotar.
    try {
        metadata_.actualizarProcesamiento(id, {{"agregar_nodo", nodo_}});
    } catch (const std::exception& e) {
        std::cerr << "[streaming-api] No se pudo anotar el nodo " << nodo_ << " en el video " << id << ": " << e.what()
                  << "\n";
    }
    return true;
}

void ReplicadorPaquetes::iniciar() {
    const std::lock_guard<std::mutex> candado(mutex_);
    if (hilo_.joinable()) return;
    detenido_ = false;
    hilo_ = std::thread([this] { bucle(); });
}

void ReplicadorPaquetes::bucle() {
    std::unique_lock<std::mutex> candado(mutex_);
    while (true) {
        hayTrabajo_.wait(candado, [this] { return detenido_ || !cola_.empty(); });
        if (detenido_) return;
        const std::string id = cola_.front();
        cola_.pop_front();
        candado.unlock();
        copiar(id);
        enCola_.sumar(-1);
        candado.lock();
        encolados_.erase(id);
    }
}

void ReplicadorPaquetes::detener() {
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        detenido_ = true;
    }
    hayTrabajo_.notify_all();
    if (hilo_.joinable()) hilo_.join();
}

}  // namespace tecflix::streaming

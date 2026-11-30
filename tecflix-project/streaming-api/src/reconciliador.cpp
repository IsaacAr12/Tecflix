#include "reconciliador.hpp"

#include <iostream>

namespace tecflix::streaming {

namespace {

constexpr int kTamanoPagina = 100;

void registrarFallo(const char* paso, const std::exception& e) {
    std::cerr << "[streaming-api] Reconciliación (" << paso << "): " << e.what() << "\n";
}

}  // namespace

Reconciliador::Reconciliador(GestorAlmacenamiento& almacenamiento, IClienteMetadata& metadata,
                             IClienteUsuarios& usuarios, ReplicadorPaquetes& replicador, ServicioStreaming& servicio,
                             std::string nodo, Opciones opciones)
    : almacenamiento_(almacenamiento),
      metadata_(metadata),
      usuarios_(usuarios),
      replicador_(replicador),
      servicio_(servicio),
      nodo_(std::move(nodo)),
      opciones_(opciones) {}

Reconciliador::~Reconciliador() { detener(); }

size_t Reconciliador::enviarLatidos() {
    size_t enviados = 0;
    for (const std::string& id : servicio_.transcodificacionesEnCurso()) {
        try {
            metadata_.actualizarProcesamiento(id, {{"latido", true}, {"nodo_procesando", nodo_}});
            ++enviados;
        } catch (const std::exception& e) {
            registrarFallo("latido", e);
        }
    }
    return enviados;
}

size_t Reconciliador::copiarFaltantes() {
    size_t copiados = 0;
    try {
        for (int pagina = 1;; ++pagina) {
            const auto videos = metadata_.listarInternos("listo", nodo_, 0, pagina);
            for (const InfoVideo& video : videos) {
                if (replicador_.copiar(video.id)) {
                    ++copiados;
                    acciones_.sumar(1, {{"accion", "copia"}});
                }
            }
            if (static_cast<int>(videos.size()) < kTamanoPagina) break;
        }
    } catch (const std::exception& e) {
        registrarFallo("copia", e);
    }
    return copiados;
}

size_t Reconciliador::borrarHuerfanos() {
    size_t borrados = 0;
    try {
        for (const std::string& id : almacenamiento_.idsLocales()) {
            // La antigüedad evita borrar una subida que todavía no tiene registro.
            if (servicio_.estaTranscodificando(id) || almacenamiento_.antiguedad(id) < opciones_.huerfanoTras) continue;
            if (metadata_.obtenerInterno(id)) continue;
            almacenamiento_.eliminarVideo(id);
            ++borrados;
            acciones_.sumar(1, {{"accion", "huerfano"}});
        }
    } catch (const std::exception& e) {
        registrarFallo("huérfanos", e);  // Metadata caído: no se borra nada
    }
    return borrados;
}

size_t Reconciliador::cerrarInterrumpidos() {
    size_t cerrados = 0;
    try {
        const auto segundos = opciones_.interrumpidoTras.count();
        for (const InfoVideo& video : metadata_.listarInternos("procesando", "", segundos, 1)) {
            if (servicio_.estaTranscodificando(video.id)) continue;  // es de este nodo y sigue vivo
            // Solo quien logra el PATCH condicional libera la cuota (la otra instancia recibe 409).
            if (!metadata_.marcarInterrumpido(video.id, kMensajeInterrumpido, segundos)) continue;
            try {
                usuarios_.registrarUsoConId(video.autorId, -video.tamanoOriginalBytes, "interrumpido-" + video.id);
            } catch (const std::exception& e) {
                registrarFallo("liberar cuota", e);
            }
            try {
                almacenamiento_.eliminarVideo(video.id);
            } catch (const std::exception& e) {
                registrarFallo("borrar interrumpido", e);
            }
            ++cerrados;
            acciones_.sumar(1, {{"accion", "interrumpido"}});
        }
    } catch (const std::exception& e) {
        registrarFallo("interrumpidos", e);
    }
    return cerrados;
}

size_t Reconciliador::limpiarTemporales() {
    const size_t borrados = almacenamiento_.limpiarTemporales(opciones_.temporalTras);
    if (borrados > 0) acciones_.sumar(borrados, {{"accion", "temporal"}});
    return borrados;
}

void Reconciliador::reconciliar() {
    copiarFaltantes();
    borrarHuerfanos();
    cerrarInterrumpidos();
    limpiarTemporales();
}

void Reconciliador::iniciar() {
    const std::lock_guard<std::mutex> candado(mutex_);
    if (hilo_.joinable()) return;
    detenido_ = false;
    hilo_ = std::thread([this] { bucle(); });
}

void Reconciliador::bucle() {
    auto proximaReconciliacion = std::chrono::steady_clock::now();
    auto proximoLatido = std::chrono::steady_clock::now() + opciones_.periodoLatido;
    std::unique_lock<std::mutex> candado(mutex_);
    while (!detenido_) {
        const auto ahora = std::chrono::steady_clock::now();
        candado.unlock();
        if (ahora >= proximoLatido) {
            enviarLatidos();
            proximoLatido = ahora + opciones_.periodoLatido;
        }
        if (ahora >= proximaReconciliacion) {
            reconciliar();
            proximaReconciliacion = ahora + opciones_.periodo;
        }
        candado.lock();
        despertar_.wait_until(candado, std::min(proximoLatido, proximaReconciliacion), [this] { return detenido_; });
    }
}

void Reconciliador::detener() {
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        detenido_ = true;
    }
    despertar_.notify_all();
    if (hilo_.joinable()) hilo_.join();
}

}  // namespace tecflix::streaming

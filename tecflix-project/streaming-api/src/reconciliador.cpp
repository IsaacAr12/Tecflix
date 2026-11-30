#include "reconciliador.hpp"

#include <iostream>

namespace tecflix::streaming {

namespace {

constexpr int kPaginaInterna = 50;
// Tope de páginas por pasada: si hay más, la siguiente pasada sigue.
constexpr int kMaximoPaginas = 20;

void avisar(const char* paso, const std::exception& e) {
    std::cerr << "[streaming-api] reconciliación (" << paso << "): " << e.what() << "\n";
}

}  // namespace

int64_t Reconciliador::relojDelSistema() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

Reconciliador::Reconciliador(GestorAlmacenamiento& almacenamiento, IClienteMetadata& metadata,
                             IClienteUsuarios& usuarios, ReplicadorPaquetes& replicador, std::string nodo,
                             std::string par, RelojMs reloj)
    : almacenamiento_(almacenamiento),
      metadata_(metadata),
      usuarios_(usuarios),
      replicador_(replicador),
      nodo_(std::move(nodo)),
      par_(std::move(par)),
      reloj_(std::move(reloj)),
      acciones_("reconciliacion_acciones_total", "Acciones de la reconciliación de Streaming") {}

Reconciliador::~Reconciliador() { detener(); }

void Reconciliador::iniciar(std::chrono::milliseconds periodo) {
    const std::lock_guard<std::mutex> candado(mutex_);
    if (hilo_.joinable()) return;
    detenido_ = false;
    hilo_ = std::thread([this, periodo] {
        std::unique_lock<std::mutex> espera(mutex_);
        while (!detenido_) {
            espera.unlock();
            ejecutarUnaVez();
            espera.lock();
            despertar_.wait_for(espera, periodo, [this] { return detenido_; });
        }
    });
}

void Reconciliador::detener() {
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        detenido_ = true;
    }
    despertar_.notify_all();
    if (hilo_.joinable()) hilo_.join();
}

void Reconciliador::ejecutarUnaVez() {
    try {
        copiarFaltantes();
    } catch (const std::exception& e) {
        avisar("copia", e);
    }
    try {
        borrarHuerfanos();
    } catch (const std::exception& e) {
        avisar("huérfanos", e);
    }
    try {
        cerrarInterrumpidos();
    } catch (const std::exception& e) {
        avisar("interrumpidos", e);
    }
    try {
        limpiarTemporales();
    } catch (const std::exception& e) {
        avisar("temporales", e);
    }
}

void Reconciliador::copiarFaltantes() {
    FiltroVideos filtro;
    filtro.estado = "listo";
    filtro.faltaNodo = nodo_;
    filtro.limite = kPaginaInterna;
    for (filtro.pagina = 1; filtro.pagina <= kMaximoPaginas; ++filtro.pagina) {
        const std::vector<InfoVideo> videos = metadata_.listarInternos(filtro);
        for (const auto& video : videos) {
            if (!video.estaEn(par_)) continue;  // nadie de quien copiarlo
            replicador_.encolar(video.id);
            acciones_.sumar(1, {{"accion", "copia"}});
        }
        if (static_cast<int>(videos.size()) < filtro.limite) break;
    }
}

void Reconciliador::borrarHuerfanos() {
    // La antigüedad evita borrar una subida que todavía no tiene registro.
    for (const auto& id : almacenamiento_.carpetasDeVideos(kAntiguedadHuerfano)) {
        if (metadata_.obtenerInterno(id)) continue;  // si Metadata no responde, lanza y no se borra nada
        almacenamiento_.eliminarVideo(id);
        acciones_.sumar(1, {{"accion", "huerfano"}});
    }
}

void Reconciliador::cerrarInterrumpidos() {
    FiltroVideos filtro;
    filtro.estado = "procesando";
    filtro.latidoAntesMs = reloj_() - kSinLatidoMs;
    filtro.limite = kPaginaInterna;
    // Cada video marcado sale del filtro, por eso siempre se pide la primera página.
    for (int vuelta = 0; vuelta < kMaximoPaginas; ++vuelta) {
        const std::vector<InfoVideo> videos = metadata_.listarInternos(filtro);
        size_t marcados = 0;
        for (const auto& video : videos) {
            if (!metadata_.marcarInterrumpido(video.id, *filtro.latidoAntesMs, kMensajeInterrumpido)) continue;
            ++marcados;
            acciones_.sumar(1, {{"accion", "interrumpido"}});
            // Solo quien logró el PATCH condicional libera la cuota, y con un id derivado del video.
            try {
                usuarios_.registrarUso(video.autorId, -video.tamanoOriginalBytes, idOperacionInterrumpido(video.id));
            } catch (const std::exception& e) {
                avisar("liberar cuota", e);
            }
            try {
                if (almacenamiento_.existeCarpeta(video.id)) almacenamiento_.eliminarVideo(video.id);
            } catch (const std::exception& e) {
                avisar("borrar archivos", e);
            }
        }
        if (marcados == 0 || static_cast<int>(videos.size()) < filtro.limite) break;
    }
}

void Reconciliador::limpiarTemporales() {
    const size_t borrados = almacenamiento_.limpiarTemporales(kAntiguedadTemporal);
    if (borrados > 0) acciones_.sumar(borrados, {{"accion", "temporal"}});
}

}  // namespace tecflix::streaming

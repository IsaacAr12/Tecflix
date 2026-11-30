#include "cache_autorizacion.hpp"

namespace tecflix::streaming {

CacheAutorizacion::CacheAutorizacion(std::chrono::seconds vigencia, size_t maximoEntradas, Reloj reloj)
    : vigencia_(vigencia), maximo_(maximoEntradas), reloj_(std::move(reloj)) {}

std::string CacheAutorizacion::clave(const std::string& id, uint32_t usuarioId) {
    return id + ":" + std::to_string(usuarioId);
}

std::chrono::steady_clock::time_point CacheAutorizacion::ahora() const {
    return reloj_ ? reloj_() : std::chrono::steady_clock::now();
}

bool CacheAutorizacion::buscar(const std::string& id, uint32_t usuarioId, std::optional<InfoVideo>& resultado) {
    if (!activa()) return false;
    std::lock_guard<std::mutex> bloqueo(mutex_);
    const auto it = indice_.find(clave(id, usuarioId));
    if (it == indice_.end()) return false;
    if (ahora() >= it->second->vence) {
        entradas_.erase(it->second);
        indice_.erase(it);
        return false;
    }
    entradas_.splice(entradas_.begin(), entradas_, it->second);  // pasa a ser la más reciente
    resultado = it->second->resultado;
    return true;
}

void CacheAutorizacion::guardar(const std::string& id, uint32_t usuarioId, const std::optional<InfoVideo>& resultado) {
    if (!activa()) return;
    std::lock_guard<std::mutex> bloqueo(mutex_);
    std::string llave = clave(id, usuarioId);
    const auto vence = ahora() + vigencia_;
    const auto it = indice_.find(llave);
    if (it != indice_.end()) {
        it->second->resultado = resultado;
        it->second->vence = vence;
        entradas_.splice(entradas_.begin(), entradas_, it->second);
        return;
    }
    if (entradas_.size() >= maximo_) {
        // Llena: se expulsa la usada hace más tiempo (LRU).
        indice_.erase(entradas_.back().clave);
        entradas_.pop_back();
    }
    entradas_.push_front({llave, id, resultado, vence});
    indice_.emplace(std::move(llave), entradas_.begin());
}

void CacheAutorizacion::invalidarVideo(const std::string& id) {
    std::lock_guard<std::mutex> bloqueo(mutex_);
    // Recorre toda la lista: solo pasa al eliminar o cambiar un video, que es poco frecuente
    // comparado con las lecturas, y la lista tiene a lo sumo kMaximoEntradas.
    for (auto it = entradas_.begin(); it != entradas_.end();) {
        if (it->id == id) {
            indice_.erase(it->clave);
            it = entradas_.erase(it);
        } else {
            ++it;
        }
    }
}

size_t CacheAutorizacion::tamano() const {
    std::lock_guard<std::mutex> bloqueo(mutex_);
    return entradas_.size();
}

ClienteMetadataConCache::ClienteMetadataConCache(IClienteMetadata& interno, CacheAutorizacion& cache)
    : interno_(interno),
      cache_(cache),
      consultas_("cache_autorizacion_total", "Consultas de autorización de Streaming según la caché (O1)") {}

std::string ClienteMetadataConCache::crear(const nlohmann::json& datos) { return interno_.crear(datos); }

std::optional<InfoVideo> ClienteMetadataConCache::obtener(const std::string& id, uint32_t usuarioId) {
    std::optional<InfoVideo> resultado;
    if (cache_.buscar(id, usuarioId, resultado)) {
        consultas_.sumar(1, {{"resultado", "acierto"}});
        return resultado;
    }
    if (cache_.activa()) consultas_.sumar(1, {{"resultado", "fallo"}});
    resultado = interno_.obtener(id, usuarioId);
    if (!resultado || resultado->estado == "listo") cache_.guardar(id, usuarioId, resultado);
    return resultado;
}

void ClienteMetadataConCache::actualizarProcesamiento(const std::string& id, const nlohmann::json& cambios) {
    interno_.actualizarProcesamiento(id, cambios);
    cache_.invalidarVideo(id);
}

void ClienteMetadataConCache::eliminar(const std::string& id) {
    interno_.eliminar(id);
    cache_.invalidarVideo(id);
}

std::optional<InfoVideo> ClienteMetadataConCache::obtenerInterno(const std::string& id) {
    return interno_.obtenerInterno(id);
}

std::vector<InfoVideo> ClienteMetadataConCache::listarInternos(const FiltroVideos& filtro) {
    return interno_.listarInternos(filtro);
}

void ClienteMetadataConCache::cambiarNodo(const std::string& id, const std::string& nodo, bool agregar) {
    interno_.cambiarNodo(id, nodo, agregar);
    cache_.invalidarVideo(id);  // `nodos` decide si se lee desde el par (19.2)
}

void ClienteMetadataConCache::latido(const std::string& id, const std::string& nodo) { interno_.latido(id, nodo); }

bool ClienteMetadataConCache::marcarInterrumpido(const std::string& id, int64_t latidoAntesMs,
                                                 const std::string& mensaje) {
    const bool marcado = interno_.marcarInterrumpido(id, latidoAntesMs, mensaje);
    cache_.invalidarVideo(id);
    return marcado;
}

}  // namespace tecflix::streaming

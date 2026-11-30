#ifndef METADATA_REPOSITORIO_METADATA_HPP
#define METADATA_REPOSITORIO_METADATA_HPP

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "video_metadata.hpp"

namespace tecflix::metadata {

enum class CampoOrden { Titulo, Autor, Fecha };

struct ConsultaListado {
    uint32_t solicitanteId = 0;  // ve sus videos + los públicos listos (SPEC 7.3)
    int pagina = 1;              // empieza en 1
    int limite = 20;             // de 1 a 50
    CampoOrden orden = CampoOrden::Fecha;
    bool ascendente = false;
};

struct PaginaVideos {
    std::vector<VideoMetadata> videos;
    int64_t total = 0;  // cantidad total que cumple el filtro, para calcular total_paginas
};

// Listado para la reconciliación de Streaming (SPEC 18 y 19.4). Sin filtro de visibilidad.
struct FiltroInterno {
    std::optional<EstadoVideo> estado;
    std::string faltaNodo;                 // videos cuyo `nodos` no incluye esta máquina
    std::optional<int64_t> latidoAntesMs;  // latido_procesamiento anterior a este momento
    int pagina = 1;
    int limite = 50;
};

// Acceso a los datos de los videos (SPEC 7.4). ServicioMetadata depende de esta
// interfaz y no de MongoDB: en producción recibe un RepositorioMongo y en las
// pruebas unitarias un mock de GoogleMock.
class IRepositorioMetadata {
public:
    virtual ~IRepositorioMetadata() = default;

    // Guarda un video nuevo y devuelve el id asignado.
    virtual std::string crear(const VideoMetadata& video) = 0;
    virtual std::optional<VideoMetadata> obtenerPorId(const std::string& id) = 0;
    // Filtro, orden y paginación se resuelven en la base de datos.
    virtual PaginaVideos listar(const ConsultaListado& consulta) = 0;
    // Solo titulo, descripcion, tema, etiquetas y visibilidad. false si no existe.
    virtual bool actualizarDescriptivos(const VideoMetadata& video) = 0;
    // Solo estado, duracion_seg, ruta_manifest, tamano_bytes y mensaje_error. false si no existe.
    virtual bool actualizarProcesamiento(const VideoMetadata& video) = 0;
    virtual bool eliminar(const std::string& id) = 0;
    // --- V2.0 (SPEC 18) ---
    virtual std::vector<VideoMetadata> listarInternos(const FiltroInterno& filtro) = 0;
    // $addToSet / $pull en `nodos`. false si el video no existe.
    virtual bool cambiarNodo(const std::string& id, const std::string& nodo, bool agregar) = 0;
    // latido_procesamiento = hora del servidor de MongoDB; si `nodo` no está vacío, también
    // nodo_procesando. false si el video no existe.
    virtual bool registrarLatido(const std::string& id, const std::string& nodo) = 0;
    // procesando -> error solo si sigue procesando y su latido es anterior a `latidoAntesMs`
    // (atómico). false si no se cumplió la condición (otra instancia ya lo hizo).
    virtual bool marcarInterrumpido(const std::string& id, int64_t latidoAntesMs, const std::string& mensaje) = 0;

    // true si la base de datos responde (para GET /salud).
    virtual bool disponible() = 0;
};

}  // namespace tecflix::metadata

#endif  // METADATA_REPOSITORIO_METADATA_HPP

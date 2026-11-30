#include "servicio_metadata.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "tecflix/errores.hpp"

namespace tecflix::metadata {

namespace {

const std::set<std::string> kCamposCreacion = {"titulo", "descripcion", "tema", "etiquetas", "visibilidad",
                                                "autor_id", "autor_nombre", "tamano_original_bytes",
                                                "nodo_procesando"};
const std::set<std::string> kCamposDescriptivos = {"titulo", "descripcion", "tema", "etiquetas", "visibilidad"};
const std::set<std::string> kCamposProcesamiento = {"estado", "duracion_seg", "ruta_manifest", "tamano_bytes",
                                                    "mensaje_error", "agregar_nodo", "quitar_nodo", "nodo_procesando",
                                                    "latido", "latido_antes"};
const std::set<std::string> kCamposCambioDeEstado = {"duracion_seg", "ruta_manifest", "tamano_bytes", "mensaje_error"};

ErrorApi datosInvalidos(const std::string& mensaje) { return ErrorApi(TipoError::DatosInvalidos, mensaje); }

ErrorApi noEncontrado() { return ErrorApi(TipoError::NoEncontrado, "El video no existe"); }

void soloCamposPermitidos(const nlohmann::json& datos, const std::set<std::string>& permitidos) {
    if (!datos.is_object()) throw datosInvalidos("Se esperaba un objeto JSON");
    for (const auto& [campo, valor] : datos.items()) {
        if (permitidos.count(campo) == 0) throw datosInvalidos("El campo '" + campo + "' no está permitido aquí");
    }
}

void exigirCampo(const nlohmann::json& datos, const char* campo) {
    if (!datos.contains(campo)) throw datosInvalidos(std::string("Falta el campo obligatorio '") + campo + "'");
}

bool soloEspacios(const std::string& texto) {
    return std::all_of(texto.begin(), texto.end(), [](unsigned char c) { return std::isspace(c) != 0; });
}

void validarLargo(const std::string& texto, const char* campo, size_t maximo) {
    if (texto.size() > maximo) {
        throw datosInvalidos(std::string("El campo '") + campo + "' admite máximo " + std::to_string(maximo) +
                             " caracteres");
    }
}

// Identificador de una máquina (NODO_ID): texto no vacío y corto.
std::string leerNodo(const nlohmann::json& datos, const char* campo) {
    const auto& valor = datos.at(campo);
    if (!valor.is_string() || valor.get<std::string>().empty() ||
        valor.get<std::string>().size() > ServicioMetadata::kLargoMaximoNodo) {
        throw datosInvalidos(std::string("El campo '") + campo + "' debe ser un identificador de nodo");
    }
    return valor.get<std::string>();
}

bool transicionValida(EstadoVideo desde, EstadoVideo hacia) {
    return desde == EstadoVideo::Procesando && (hacia == EstadoVideo::Listo || hacia == EstadoVideo::Error);
}

}  // namespace

ServicioMetadata::ServicioMetadata(IRepositorioMetadata& repositorio) : repositorio_(repositorio) {}

void ServicioMetadata::validarDescriptivos(const VideoMetadata& video) {
    if (video.titulo.empty() || soloEspacios(video.titulo)) throw datosInvalidos("El título no puede estar vacío");
    validarLargo(video.titulo, "titulo", kLargoMaximoTitulo);
    validarLargo(video.descripcion, "descripcion", kLargoMaximoDescripcion);
    validarLargo(video.tema, "tema", kLargoMaximoTema);
    if (video.etiquetas.size() > kMaximoEtiquetas) {
        throw datosInvalidos("Máximo " + std::to_string(kMaximoEtiquetas) + " etiquetas");
    }
    for (const auto& etiqueta : video.etiquetas) {
        if (etiqueta.empty() || etiqueta.size() > kLargoMaximoEtiqueta) {
            throw datosInvalidos("Cada etiqueta debe tener entre 1 y " + std::to_string(kLargoMaximoEtiqueta) +
                                 " caracteres");
        }
        if (std::count(video.etiquetas.begin(), video.etiquetas.end(), etiqueta) > 1) {
            throw datosInvalidos("La etiqueta '" + etiqueta + "' está repetida");
        }
    }
}

VideoMetadata ServicioMetadata::crear(const nlohmann::json& datos) {
    soloCamposPermitidos(datos, kCamposCreacion);
    for (const char* campo : {"titulo", "autor_id", "autor_nombre", "tamano_original_bytes"}) exigirCampo(datos, campo);

    VideoMetadata video = VideoMetadata::desdeJson(datos);
    validarDescriptivos(video);
    if (video.autorNombre.empty() || soloEspacios(video.autorNombre)) {
        throw datosInvalidos("El nombre del autor no puede estar vacío");
    }
    validarLargo(video.autorNombre, "autor_nombre", kLargoMaximoNombreAutor);
    if (video.tamanoOriginalBytes <= 0) throw datosInvalidos("tamano_original_bytes debe ser mayor que cero");

    video.estado = EstadoVideo::Procesando;
    video.fechaCargaMs = ahoraEnMilisegundos();
    if (datos.contains("nodo_procesando")) {
        video.nodoProcesando = leerNodo(datos, "nodo_procesando");
        video.latidoProcesamientoMs = video.fechaCargaMs;  // primer latido (SPEC 19.4)
    }
    video.id = repositorio_.crear(video);
    return video;
}

VideoMetadata ServicioMetadata::obtener(const std::string& id, uint32_t solicitanteId) {
    std::optional<VideoMetadata> video = repositorio_.obtenerPorId(id);
    if (!video || !video->puedeVer(solicitanteId)) throw noEncontrado();
    return *video;
}

VideoMetadata ServicioMetadata::obtenerInterno(const std::string& id) {
    std::optional<VideoMetadata> video = repositorio_.obtenerPorId(id);
    if (!video) throw noEncontrado();
    return *video;
}

PaginaVideos ServicioMetadata::listar(const ConsultaListado& consulta) {
    if (consulta.pagina < 1) throw datosInvalidos("pagina debe ser mayor o igual a 1");
    if (consulta.limite < 1 || consulta.limite > kLimiteMaximo) {
        throw datosInvalidos("limite debe estar entre 1 y " + std::to_string(kLimiteMaximo));
    }
    return repositorio_.listar(consulta);
}

VideoMetadata ServicioMetadata::actualizarDescriptivos(const std::string& id, uint32_t solicitanteId,
                                                       const nlohmann::json& cambios) {
    soloCamposPermitidos(cambios, kCamposDescriptivos);
    const VideoMetadata nuevos = VideoMetadata::desdeJson(cambios);

    VideoMetadata video = obtener(id, solicitanteId);
    if (!video.esAutor(solicitanteId)) throw ErrorApi(TipoError::SinPermiso, "Solo el autor puede modificar el video");

    if (cambios.contains("titulo")) video.titulo = nuevos.titulo;
    if (cambios.contains("descripcion")) video.descripcion = nuevos.descripcion;
    if (cambios.contains("tema")) video.tema = nuevos.tema;
    if (cambios.contains("etiquetas")) video.etiquetas = nuevos.etiquetas;
    if (cambios.contains("visibilidad")) video.visibilidad = nuevos.visibilidad;
    validarDescriptivos(video);

    if (!repositorio_.actualizarDescriptivos(video)) throw noEncontrado();
    return video;
}

VideoMetadata ServicioMetadata::actualizarProcesamiento(const std::string& id, const nlohmann::json& cambios) {
    soloCamposPermitidos(cambios, kCamposProcesamiento);
    const bool cambiaEstado = cambios.contains("estado");
    const bool latido = cambios.contains("latido");
    if (latido && cambios.at("latido") != true) throw datosInvalidos("latido solo admite el valor true");
    const bool tocaNodos = cambios.contains("agregar_nodo") || cambios.contains("quitar_nodo") ||
                           cambios.contains("nodo_procesando") || latido;
    if (!cambiaEstado && !tocaNodos) throw datosInvalidos("Falta el campo obligatorio 'estado'");
    if (!cambiaEstado) {
        for (const auto& campo : kCamposCambioDeEstado) {
            if (cambios.contains(campo)) throw datosInvalidos("El campo '" + campo + "' solo se usa junto con estado");
        }
    }
    const VideoMetadata nuevos = VideoMetadata::desdeJson(cambios);
    const std::string agregar = cambios.contains("agregar_nodo") ? leerNodo(cambios, "agregar_nodo") : "";
    const std::string quitar = cambios.contains("quitar_nodo") ? leerNodo(cambios, "quitar_nodo") : "";
    const std::string procesando = cambios.contains("nodo_procesando") ? leerNodo(cambios, "nodo_procesando") : "";

    // PATCH condicional de la reconciliación (SPEC 18 y 19.4).
    if (cambios.contains("latido_antes")) {
        if (!cambiaEstado || nuevos.estado != EstadoVideo::Error || tocaNodos) {
            throw datosInvalidos("latido_antes solo se usa con estado = \"error\"");
        }
        if (!cambios.at("latido_antes").is_number_integer()) throw datosInvalidos("latido_antes debe ser un entero");
        validarLargo(nuevos.mensajeError, "mensaje_error", 1000);
        if (!repositorio_.marcarInterrumpido(id, cambios.at("latido_antes").get<int64_t>(), nuevos.mensajeError)) {
            if (!repositorio_.obtenerPorId(id)) throw noEncontrado();
            throw ErrorApi(TipoError::Conflicto, "El video ya no está procesando o su latido es reciente");
        }
        std::optional<VideoMetadata> actualizado = repositorio_.obtenerPorId(id);
        if (!actualizado) throw noEncontrado();
        return *actualizado;
    }

    std::optional<VideoMetadata> actual = repositorio_.obtenerPorId(id);
    if (!actual) throw noEncontrado();
    VideoMetadata video = *actual;

    if (cambiaEstado) {
        if (!transicionValida(video.estado, nuevos.estado)) {
            throw ErrorApi(TipoError::Conflicto,
                           "No se puede pasar de '" + aTexto(video.estado) + "' a '" + aTexto(nuevos.estado) + "'");
        }
        if (nuevos.duracionSeg < 0) throw datosInvalidos("duracion_seg no puede ser negativa");
        if (nuevos.tamanoBytes < 0) throw datosInvalidos("tamano_bytes no puede ser negativo");
        validarLargo(nuevos.rutaManifest, "ruta_manifest", 300);
        validarLargo(nuevos.mensajeError, "mensaje_error", 1000);

        video.estado = nuevos.estado;
        if (cambios.contains("duracion_seg")) video.duracionSeg = nuevos.duracionSeg;
        if (cambios.contains("ruta_manifest")) video.rutaManifest = nuevos.rutaManifest;
        if (cambios.contains("tamano_bytes")) video.tamanoBytes = nuevos.tamanoBytes;
        video.mensajeError = video.estado == EstadoVideo::Error ? nuevos.mensajeError : "";
        if (!repositorio_.actualizarProcesamiento(video)) throw noEncontrado();
    }

    // Operaciones atómicas sobre los campos de la V2.0 ($addToSet, $pull, $currentDate).
    if (!agregar.empty()) {
        if (!repositorio_.cambiarNodo(id, agregar, true)) throw noEncontrado();
        if (std::find(video.nodos.begin(), video.nodos.end(), agregar) == video.nodos.end()) video.nodos.push_back(agregar);
    }
    if (!quitar.empty()) {
        if (!repositorio_.cambiarNodo(id, quitar, false)) throw noEncontrado();
        video.nodos.erase(std::remove(video.nodos.begin(), video.nodos.end(), quitar), video.nodos.end());
    }
    if (latido || !procesando.empty()) {
        if (!repositorio_.registrarLatido(id, procesando)) throw noEncontrado();
        if (!procesando.empty()) video.nodoProcesando = procesando;
        video.latidoProcesamientoMs = ahoraEnMilisegundos();
    }
    return video;
}

std::vector<VideoMetadata> ServicioMetadata::listarInternos(const FiltroInterno& filtro) {
    if (filtro.pagina < 1) throw datosInvalidos("pagina debe ser mayor o igual a 1");
    if (filtro.limite < 1 || filtro.limite > kLimiteMaximo) {
        throw datosInvalidos("limite debe estar entre 1 y " + std::to_string(kLimiteMaximo));
    }
    if (filtro.faltaNodo.size() > kLargoMaximoNodo) throw datosInvalidos("falta_nodo no es un identificador de nodo");
    return repositorio_.listarInternos(filtro);
}

void ServicioMetadata::eliminar(const std::string& id) {
    if (!repositorio_.eliminar(id)) throw noEncontrado();
}

bool ServicioMetadata::baseDeDatosDisponible() { return repositorio_.disponible(); }

}  // namespace tecflix::metadata

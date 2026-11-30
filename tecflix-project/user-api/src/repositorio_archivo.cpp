#include "repositorio_archivo.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <limits>

namespace tecflix::usuarios {

namespace {

namespace fs = std::filesystem;

// Crea la carpeta de datos (si falta) y devuelve su ruta.
fs::path prepararDirectorio(const std::string& directorio) {
    std::error_code error;
    fs::create_directories(directorio, error);
    if (error) throw ErrorAlmacenamiento("No se pudo crear la carpeta de datos '" + directorio + "': " + error.message());
    return fs::path(directorio);
}

}  // namespace

RepositorioArchivo::RepositorioArchivo(const std::string& directorio, size_t capacidadCacheBTree)
    : rutaDatos_((prepararDirectorio(directorio) / "usuarios.dat").string()),
      rutaIndice_((fs::path(directorio) / "indice.idx").string()),
      capacidadCacheBTree_(capacidadCacheBTree) {
    abrir();
}

void RepositorioArchivo::abrir() {
    indice_ = std::make_unique<BTreeIndex>(rutaIndice_, capacidadCacheBTree_);
    abrirArchivoDatos();
    recorrerRegistros();
}

void RepositorioArchivo::abrirArchivoDatos() {
    constexpr auto modo = std::ios::in | std::ios::out | std::ios::binary;
    datos_.open(rutaDatos_, modo);
    if (!datos_.is_open()) {
        std::ofstream(rutaDatos_, std::ios::binary);  // no existe: se crea vacío
        datos_.open(rutaDatos_, modo);
        if (!datos_.is_open()) throw ErrorAlmacenamiento("No se pudo crear el archivo de usuarios: " + rutaDatos_);
    }

    datos_.seekg(0, std::ios::end);
    const auto tamano = static_cast<uint64_t>(datos_.tellg());
    if (tamano == 0) {
        const CabeceraUsuarios cabecera = cabeceraActual();
        datos_.seekp(0);
        datos_.write(reinterpret_cast<const char*>(&cabecera), sizeof(cabecera));
        datos_.flush();
        verificarFlujo("escribir la cabecera de usuarios.dat");
        return;
    }

    CabeceraUsuarios cabecera;
    datos_.seekg(0);
    datos_.read(reinterpret_cast<char*>(&cabecera), sizeof(cabecera));
    if (!datos_ || !cabeceraValida(cabecera)) {
        throw ErrorAlmacenamiento("El archivo de usuarios no es válido (cabecera incorrecta): " + rutaDatos_);
    }
    descartarRegistroIncompleto(tamano);
}

void RepositorioArchivo::descartarRegistroIncompleto(uint64_t tamano) {
    const uint64_t sobrante = (tamano - kTamanoCabeceraUsuarios) % sizeof(RegistroUsuario);
    if (sobrante == 0) return;
    // Una caída a mitad de una escritura dejó un registro a medias. Nunca llegó al índice ni se
    // le respondió al usuario, así que se descarta.
    std::cerr << "[user-api] Aviso: se descartan " << sobrante << " bytes de un registro incompleto en "
              << rutaDatos_ << "\n";
    datos_.close();
    fs::resize_file(rutaDatos_, tamano - sobrante);
    datos_.open(rutaDatos_, std::ios::in | std::ios::out | std::ios::binary);
    verificarFlujo("reabrir usuarios.dat");
}

void RepositorioArchivo::recorrerRegistros() {
    datos_.clear();
    datos_.seekg(0, std::ios::end);
    const auto tamano = static_cast<uint64_t>(datos_.tellg());
    const uint64_t total = (tamano - kTamanoCabeceraUsuarios) / sizeof(RegistroUsuario);

    for (uint64_t i = 0; i < total; ++i) {
        const uint64_t posicion = kTamanoCabeceraUsuarios + i * sizeof(RegistroUsuario);
        const Usuario usuario = desdeRegistro(leerRegistro(posicion));
        siguienteId_ = std::max<uint64_t>(siguienteId_, static_cast<uint64_t>(usuario.id) + 1);
        // El registro se escribe antes que el índice: si falta, se vuelve a insertar.
        const std::optional<uint64_t> indexado = indice_->buscar(usuario.id);
        if (!indexado) {
            indice_->insertar(usuario.id, posicion);
            ++registrosRecuperados_;
        } else if (*indexado != posicion) {
            // Pasa, por ejemplo, si se borró usuarios.dat pero no indice.idx. Seguir devolvería
            // usuarios equivocados, así que se prefiere no arrancar.
            throw ErrorAlmacenamiento("indice.idx no coincide con usuarios.dat para el id " + std::to_string(usuario.id));
        }
        if (usuario.activo) agregarATablas(usuario);
    }
    if (registrosRecuperados_ > 0) {
        std::cerr << "[user-api] Aviso: se recuperaron " << registrosRecuperados_ << " registros que faltaban en el índice\n";
    }
}

void RepositorioArchivo::verificarFlujo(const char* accion) {
    if (!datos_) {
        datos_.clear();
        throw ErrorAlmacenamiento(std::string("Falló el acceso a usuarios.dat al ") + accion);
    }
}

RegistroUsuario RepositorioArchivo::leerRegistro(uint64_t posicion) {
    RegistroUsuario registro;
    datos_.seekg(static_cast<std::streamoff>(posicion));
    datos_.read(reinterpret_cast<char*>(&registro), sizeof(registro));
    verificarFlujo("leer un registro");
    return registro;
}

void RepositorioArchivo::escribirRegistro(uint64_t posicion, const RegistroUsuario& registro) {
    datos_.seekp(static_cast<std::streamoff>(posicion));
    datos_.write(reinterpret_cast<const char*>(&registro), sizeof(registro));
    datos_.flush();
    verificarFlujo("escribir un registro");
}

uint64_t RepositorioArchivo::anexarRegistro(const RegistroUsuario& registro) {
    datos_.seekp(0, std::ios::end);
    const auto posicion = static_cast<uint64_t>(datos_.tellp());
    verificarFlujo("calcular la posición de un registro nuevo");
    escribirRegistro(posicion, registro);
    return posicion;
}

void RepositorioArchivo::agregarATablas(const Usuario& usuario) {
    idPorNombre_[aMinusculas(usuario.nombreUsuario)] = usuario.id;
    idPorEmail_[aMinusculas(usuario.email)] = usuario.id;
}

void RepositorioArchivo::quitarDeTablas(const Usuario& usuario) {
    // Solo se quita si la entrada sigue siendo de este usuario.
    const auto porNombre = idPorNombre_.find(aMinusculas(usuario.nombreUsuario));
    if (porNombre != idPorNombre_.end() && porNombre->second == usuario.id) idPorNombre_.erase(porNombre);
    const auto porEmail = idPorEmail_.find(aMinusculas(usuario.email));
    if (porEmail != idPorEmail_.end() && porEmail->second == usuario.id) idPorEmail_.erase(porEmail);
}

std::optional<Usuario> RepositorioArchivo::buscarPorId(uint32_t id) {
    const std::optional<uint64_t> posicion = indice_->buscar(id);
    if (!posicion) return std::nullopt;
    Usuario usuario = desdeRegistro(leerRegistro(*posicion));
    if (!usuario.activo) return std::nullopt;
    return usuario;
}

std::optional<Usuario> RepositorioArchivo::buscarPorClave(const std::unordered_map<std::string, uint32_t>& tabla,
                                                          const std::string& clave) {
    const auto encontrado = tabla.find(aMinusculas(clave));
    if (encontrado == tabla.end()) return std::nullopt;
    return buscarPorId(encontrado->second);
}

Usuario RepositorioArchivo::crear(const Usuario& usuario) {
    const std::lock_guard<std::mutex> candado(mutex_);
    if (siguienteId_ > std::numeric_limits<uint32_t>::max()) {
        throw ErrorAlmacenamiento("Se agotaron los identificadores de usuario");
    }
    Usuario nuevo = usuario;
    nuevo.id = static_cast<uint32_t>(siguienteId_++);  // el id se consume aunque falle lo siguiente
    nuevo.activo = true;

    // Primero el registro y después el índice (SPEC 11.7): si cae entre los dos, el arranque repara.
    const uint64_t posicion = anexarRegistro(aRegistro(nuevo));
    if (!indice_->insertar(nuevo.id, posicion)) {
        throw ErrorAlmacenamiento("El id " + std::to_string(nuevo.id) + " ya estaba en indice.idx");
    }
    agregarATablas(nuevo);
    return nuevo;
}

std::optional<Usuario> RepositorioArchivo::obtenerPorId(uint32_t id) {
    const std::lock_guard<std::mutex> candado(mutex_);
    return buscarPorId(id);
}

std::optional<Usuario> RepositorioArchivo::obtenerPorNombre(const std::string& nombreUsuario) {
    const std::lock_guard<std::mutex> candado(mutex_);
    return buscarPorClave(idPorNombre_, nombreUsuario);
}

std::optional<Usuario> RepositorioArchivo::obtenerPorEmail(const std::string& email) {
    const std::lock_guard<std::mutex> candado(mutex_);
    return buscarPorClave(idPorEmail_, email);
}

bool RepositorioArchivo::actualizar(const Usuario& usuario) {
    const std::lock_guard<std::mutex> candado(mutex_);
    const std::optional<uint64_t> posicion = indice_->buscar(usuario.id);
    if (!posicion) return false;
    const Usuario anterior = desdeRegistro(leerRegistro(*posicion));
    if (!anterior.activo) return false;

    // Mismo offset y mismo tamaño: el índice no cambia (SPEC 11.1).
    escribirRegistro(*posicion, aRegistro(usuario));
    quitarDeTablas(anterior);
    if (usuario.activo) agregarATablas(usuario);
    return true;
}

bool RepositorioArchivo::disponible() {
    const std::lock_guard<std::mutex> candado(mutex_);
    return indice_ && datos_.is_open() && datos_.good() && indice_->saludable();
}

void RepositorioArchivo::aplicarRegistro(const Usuario& usuario) {
    const std::lock_guard<std::mutex> candado(mutex_);
    const RegistroUsuario registro = aRegistro(usuario);
    const std::optional<uint64_t> posicion = indice_->buscar(usuario.id);
    if (posicion) {
        const Usuario anterior = desdeRegistro(leerRegistro(*posicion));
        escribirRegistro(*posicion, registro);
        if (anterior.activo) quitarDeTablas(anterior);
    } else {
        // Igual que crear(): primero el registro y después el índice.
        indice_->insertar(usuario.id, anexarRegistro(registro));
        siguienteId_ = std::max<uint64_t>(siguienteId_, static_cast<uint64_t>(usuario.id) + 1);
    }
    if (usuario.activo) agregarATablas(usuario);
}

void RepositorioArchivo::exportar(std::ostream& salida) {
    const std::lock_guard<std::mutex> candado(mutex_);
    datos_.flush();
    datos_.clear();
    datos_.seekg(0, std::ios::end);
    const auto tamano = static_cast<uint64_t>(datos_.tellg());
    datos_.seekg(0);
    std::string bloque(64 * 1024, '\0');
    uint64_t restante = tamano;
    while (restante > 0) {
        const auto leer = static_cast<std::streamsize>(std::min<uint64_t>(restante, bloque.size()));
        datos_.read(bloque.data(), leer);
        verificarFlujo("exportar usuarios.dat");
        salida.write(bloque.data(), leer);
        restante -= static_cast<uint64_t>(leer);
    }
}

void RepositorioArchivo::reemplazarCon(const std::string& rutaArchivo) {
    const std::lock_guard<std::mutex> candado(mutex_);
    // Se valida antes de tocar nada: si el archivo no sirve, los datos actuales quedan intactos.
    {
        std::ifstream nuevo(rutaArchivo, std::ios::binary);
        CabeceraUsuarios cabecera;
        nuevo.read(reinterpret_cast<char*>(&cabecera), sizeof(cabecera));
        if (!nuevo || !cabeceraValida(cabecera)) {
            throw ErrorAlmacenamiento("La instantánea recibida no es un usuarios.dat válido");
        }
    }
    datos_.close();
    indice_.reset();
    std::error_code error;
    fs::rename(rutaArchivo, rutaDatos_, error);  // atómico dentro del mismo sistema de archivos
    if (error) {
        abrir();
        throw ErrorAlmacenamiento("No se pudo reemplazar usuarios.dat: " + error.message());
    }
    fs::remove(rutaIndice_, error);
    idPorNombre_.clear();
    idPorEmail_.clear();
    siguienteId_ = 1;
    registrosRecuperados_ = 0;
    abrir();  // la recuperación de 11.7 vuelve a insertar cada registro en un índice nuevo
}

uint64_t RepositorioArchivo::siguienteId() {
    const std::lock_guard<std::mutex> candado(mutex_);
    return siguienteId_;
}

}  // namespace tecflix::usuarios

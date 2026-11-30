#ifndef USUARIOS_REPOSITORIO_ARCHIVO_HPP
#define USUARIOS_REPOSITORIO_ARCHIVO_HPP

#include <cstdint>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>

#include <filesystem>
#include <memory>

#include "btree_index.hpp"
#include "registro_usuario.hpp"
#include "replicador.hpp"
#include "repositorio_usuarios.hpp"

namespace tecflix::usuarios {

// Repositorio sobre archivos binarios (SPEC 11.1 y 11.7): usuarios.dat guarda los registros de
// tamaño fijo e indice.idx es el árbol B que ubica cada registro por id.
//
// El árbol B solo busca por id, así que al arrancar se recorre usuarios.dat una vez para armar
// las tablas nombre -> id y email -> id (en minúsculas) de los usuarios activos.
//
// Seguro entre hilos: un std::mutex protege los dos archivos y las tablas, porque un
// std::fstream mueve su cabezal en cada lectura.
class RepositorioArchivo : public IRepositorioUsuarios, public IAlmacenReplicable {
public:
    // Crea la carpeta y los archivos si no existen. Lanza ErrorAlmacenamiento si alguno de los
    // archivos existe pero no es válido.
    // capacidadCacheBTree: nodos del árbol B en memoria (O3, CACHE_BTREE_NODOS); 0 = sin caché.
    explicit RepositorioArchivo(const std::string& directorio, size_t capacidadCacheBTree = 0);

    Usuario crear(const Usuario& usuario) override;
    std::optional<Usuario> obtenerPorId(uint32_t id) override;
    std::optional<Usuario> obtenerPorNombre(const std::string& nombreUsuario) override;
    std::optional<Usuario> obtenerPorEmail(const std::string& email) override;
    bool actualizar(const Usuario& usuario) override;
    bool disponible() override;

    // V2.0 (SPEC 17.8): réplica e instantáneas.
    void aplicarRegistro(const RegistroUsuario& registro) override;
    void exportar(std::ostream& salida) override;
    void reemplazarCon(const std::filesystem::path& archivoNuevo) override;

    // Siguiente id que se asignaría (para las pruebas y el log de arranque).
    uint64_t siguienteId();
    // Registros que el arranque tuvo que volver a insertar en el índice (SPEC 11.7).
    uint64_t registrosRecuperados() const { return registrosRecuperados_; }

private:
    void abrirArchivoDatos();
    // Lee todos los registros: arma las tablas, calcula el siguiente id y repara el índice.
    void recorrerRegistros();
    void descartarRegistroIncompleto(uint64_t tamano);

    RegistroUsuario leerRegistro(uint64_t posicion);
    void escribirRegistro(uint64_t posicion, const RegistroUsuario& registro);
    uint64_t anexarRegistro(const RegistroUsuario& registro);
    void verificarFlujo(const char* accion);

    // Variantes que asumen que el mutex ya está tomado.
    std::optional<Usuario> buscarPorId(uint32_t id);
    std::optional<Usuario> buscarPorClave(const std::unordered_map<std::string, uint32_t>& tabla,
                                          const std::string& clave);
    void quitarDeTablas(const Usuario& usuario);
    void agregarATablas(const Usuario& usuario);

    std::mutex mutex_;
    std::string rutaDatos_;
    std::string rutaIndice_;
    size_t capacidadCacheBTree_;
    std::fstream datos_;
    // Puntero porque al reemplazar los archivos (instantánea, 17.4) se crea un índice nuevo,
    // con la caché vacía (O3).
    std::unique_ptr<BTreeIndex> indice_;
    std::unordered_map<std::string, uint32_t> idPorNombre_;
    std::unordered_map<std::string, uint32_t> idPorEmail_;
    uint64_t siguienteId_ = 1;  // uint64_t para detectar que se agotaron los ids de uint32_t
    uint64_t registrosRecuperados_ = 0;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_REPOSITORIO_ARCHIVO_HPP

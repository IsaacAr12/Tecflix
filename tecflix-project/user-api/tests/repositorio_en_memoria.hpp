#ifndef USUARIOS_TESTS_REPOSITORIO_EN_MEMORIA_HPP
#define USUARIOS_TESTS_REPOSITORIO_EN_MEMORIA_HPP

#include <atomic>
#include <map>
#include <mutex>
#include <fstream>
#include <stdexcept>

#include "registro_usuario.hpp"
#include "btree_index.hpp"

#include "repositorio_usuarios.hpp"

namespace tecflix::usuarios::pruebas {

// Repositorio en memoria para probar ServicioUsuarios y ControladorUsuarios sin archivos
// (SPEC 11.8). Es seguro entre hilos, para poder probar la concurrencia del servicio.
class RepositorioEnMemoria : public IRepositorioUsuarios {
public:
    Usuario crear(const Usuario& usuario) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        Usuario nuevo = usuario;
        nuevo.id = ++ultimoId_;
        nuevo.activo = true;
        usuarios_[nuevo.id] = nuevo;
        return nuevo;
    }

    std::optional<Usuario> obtenerPorId(uint32_t id) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        verificarFallo();
        const auto encontrado = usuarios_.find(id);
        if (encontrado == usuarios_.end() || !encontrado->second.activo) return std::nullopt;
        return encontrado->second;
    }

    std::optional<Usuario> obtenerPorNombre(const std::string& nombreUsuario) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        for (const auto& [id, usuario] : usuarios_) {
            if (usuario.activo && aMinusculas(usuario.nombreUsuario) == aMinusculas(nombreUsuario)) return usuario;
        }
        return std::nullopt;
    }

    std::optional<Usuario> obtenerPorEmail(const std::string& email) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        for (const auto& [id, usuario] : usuarios_) {
            if (usuario.activo && aMinusculas(usuario.email) == aMinusculas(email)) return usuario;
        }
        return std::nullopt;
    }

    bool actualizar(const Usuario& usuario) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        const auto encontrado = usuarios_.find(usuario.id);
        if (encontrado == usuarios_.end() || !encontrado->second.activo) return false;
        encontrado->second = usuario;
        return true;
    }

    bool disponible() override { return !fallando_; }

    void aplicarRegistro(const Usuario& usuario) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        usuarios_[usuario.id] = usuario;
        ultimoId_ = std::max(ultimoId_, usuario.id);
    }

    void exportar(std::ostream& salida) override {
        const std::lock_guard<std::mutex> candado(mutex_);
        const CabeceraUsuarios cabecera = cabeceraActual();
        salida.write(reinterpret_cast<const char*>(&cabecera), sizeof(cabecera));
        for (const auto& [id, usuario] : usuarios_) {
            const RegistroUsuario registro = aRegistro(usuario);
            salida.write(reinterpret_cast<const char*>(&registro), sizeof(registro));
        }
    }

    void reemplazarCon(const std::string& rutaArchivo) override {
        std::ifstream archivo(rutaArchivo, std::ios::binary);
        CabeceraUsuarios cabecera;
        archivo.read(reinterpret_cast<char*>(&cabecera), sizeof(cabecera));
        if (!archivo || !cabeceraValida(cabecera)) throw ErrorAlmacenamiento("instantánea inválida");
        std::map<uint32_t, Usuario> nuevos;
        RegistroUsuario registro;
        uint32_t ultimo = 0;
        while (archivo.read(reinterpret_cast<char*>(&registro), sizeof(registro))) {
            nuevos[registro.id] = desdeRegistro(registro);
            ultimo = std::max(ultimo, registro.id);
        }
        const std::lock_guard<std::mutex> candado(mutex_);
        usuarios_ = std::move(nuevos);
        ultimoId_ = ultimo;
    }

    // Simula un disco roto: obtenerPorId lanza una excepción inesperada.
    void simularFalloDeDisco(bool activo) { fallando_ = activo; }

    // Lee el usuario aunque esté eliminado (para comprobar el borrado lógico).
    std::optional<Usuario> crudo(uint32_t id) {
        const std::lock_guard<std::mutex> candado(mutex_);
        const auto encontrado = usuarios_.find(id);
        if (encontrado == usuarios_.end()) return std::nullopt;
        return encontrado->second;
    }

    size_t cantidadActivos() {
        const std::lock_guard<std::mutex> candado(mutex_);
        size_t cantidad = 0;
        for (const auto& [id, usuario] : usuarios_) cantidad += usuario.activo ? 1 : 0;
        return cantidad;
    }

private:
    void verificarFallo() const {
        if (fallando_) throw std::runtime_error("disco roto");
    }

    std::mutex mutex_;
    std::map<uint32_t, Usuario> usuarios_;
    uint32_t ultimoId_ = 0;
    std::atomic<bool> fallando_{false};
};

}  // namespace tecflix::usuarios::pruebas

#endif  // USUARIOS_TESTS_REPOSITORIO_EN_MEMORIA_HPP

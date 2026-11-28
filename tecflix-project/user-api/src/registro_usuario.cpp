#include "registro_usuario.hpp"

#include <cstring>
#include <stdexcept>

namespace tecflix::usuarios {

namespace {

constexpr char kMagia[4] = {'T', 'F', 'X', 'U'};

// Copia el texto al arreglo fijo; el resto ya está en ceros, así que queda terminado en '\0'.
template <size_t N>
void copiarTexto(const std::string& texto, char (&destino)[N], const char* campo) {
    if (texto.size() >= N) {
        throw std::length_error(std::string("El campo '") + campo + "' no cabe en el registro");
    }
    std::memcpy(destino, texto.data(), texto.size());
}

template <size_t N>
std::string leerTexto(const char (&origen)[N]) {
    return std::string(origen, strnlen(origen, N));
}

}  // namespace

CabeceraUsuarios cabeceraActual() {
    CabeceraUsuarios cabecera;
    std::memset(&cabecera, 0, sizeof(cabecera));
    std::memcpy(cabecera.magia, kMagia, sizeof(kMagia));
    cabecera.version = kVersionArchivo;
    cabecera.tamano_registro = sizeof(RegistroUsuario);
    return cabecera;
}

bool cabeceraValida(const CabeceraUsuarios& cabecera) {
    return std::memcmp(cabecera.magia, kMagia, sizeof(kMagia)) == 0 && cabecera.version == kVersionArchivo &&
           cabecera.tamano_registro == sizeof(RegistroUsuario);
}

RegistroUsuario aRegistro(const Usuario& usuario) {
    // Todo en ceros antes de llenar: no se escriben bytes sin inicializar (SPEC 11.1).
    RegistroUsuario registro;
    std::memset(&registro, 0, sizeof(registro));
    registro.id = usuario.id;
    registro.activo = usuario.activo ? 1 : 0;
    registro.cuota_bytes = usuario.cuotaBytes;
    registro.usado_bytes = usuario.usadoBytes;
    registro.fecha_registro = usuario.fechaRegistro;
    copiarTexto(usuario.nombreUsuario, registro.nombre_usuario, "nombre_usuario");
    copiarTexto(usuario.email, registro.email, "email");
    std::memcpy(registro.sal, usuario.credenciales.sal.data(), kLargoSal);
    std::memcpy(registro.hash_clave, usuario.credenciales.hash.data(), kLargoHash);
    return registro;
}

Usuario desdeRegistro(const RegistroUsuario& registro) {
    Usuario usuario;
    usuario.id = registro.id;
    usuario.activo = registro.activo != 0;
    usuario.cuotaBytes = registro.cuota_bytes;
    usuario.usadoBytes = registro.usado_bytes;
    usuario.fechaRegistro = registro.fecha_registro;
    usuario.nombreUsuario = leerTexto(registro.nombre_usuario);
    usuario.email = leerTexto(registro.email);
    std::memcpy(usuario.credenciales.sal.data(), registro.sal, kLargoSal);
    std::memcpy(usuario.credenciales.hash.data(), registro.hash_clave, kLargoHash);
    return usuario;
}

}  // namespace tecflix::usuarios

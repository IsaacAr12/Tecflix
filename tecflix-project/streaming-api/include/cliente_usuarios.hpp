#ifndef STREAMING_CLIENTE_USUARIOS_HPP
#define STREAMING_CLIENTE_USUARIOS_HPP

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>

#include "tecflix/cliente_http_interno.hpp"

namespace tecflix::streaming {

struct InfoCuota {
    uint64_t cuotaBytes = 0;
    uint64_t usadoBytes = 0;
    uint64_t disponibleBytes = 0;
};

// Comunicación con el API de usuarios (SPEC 6.9). Interfaz para poder simularla en las pruebas.
class IClienteUsuarios {
public:
    virtual ~IClienteUsuarios() = default;

    // GET /usuarios/{id}/cuota
    virtual InfoCuota obtenerCuota(uint32_t usuarioId) = 0;

    // GET /usuarios/{id} -> campo "nombre_usuario" (se copia como autor_nombre en la metadata).
    virtual std::string obtenerNombre(uint32_t usuarioId) = 0;

    // POST /usuarios/{id}/uso con {"delta_bytes": delta}. Positivo reserva, negativo libera.
    // Lanza ErrorApi(CuotaExcedida) si la reserva no cabe.
    virtual void registrarUso(uint32_t usuarioId, int64_t deltaBytes) = 0;

    // V2.0 (SPEC 17.6): con un id de operación elegido por quien llama (la reconciliación usa uno
    // derivado del id del video para que la liberación ocurra una sola vez aunque se repita).
    virtual void registrarUso(uint32_t usuarioId, int64_t deltaBytes, const std::string& idOperacion) = 0;
};

class ClienteUsuariosHttp : public IClienteUsuarios {
public:
    // url: una URL o una lista separada por comas (SPEC 15.3).
    ClienteUsuariosHttp(const std::string& url, std::string tokenInterno, ClienteHttpInterno::Opciones opciones = {});

    InfoCuota obtenerCuota(uint32_t usuarioId) override;
    std::string obtenerNombre(uint32_t usuarioId) override;
    // Genera un UUID nuevo por cada reserva o liberación y lo envía como X-Id-Operacion.
    void registrarUso(uint32_t usuarioId, int64_t deltaBytes) override;
    // Si no hay respuesta (o el API responde 5xx), reintenta hasta 3 veces (esperas de 200,
    // 400 y 800 ms) con el MISMO id: el API de Usuarios reconoce el reintento y no suma dos veces.
    void registrarUso(uint32_t usuarioId, int64_t deltaBytes, const std::string& idOperacion) override;

    static std::string nuevoIdOperacion();

    // Para las pruebas: espera entre reintentos (por defecto, la real).
    std::function<void(std::chrono::milliseconds)> esperar;

private:
    ClienteHttpInterno http_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_CLIENTE_USUARIOS_HPP

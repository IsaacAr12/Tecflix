#ifndef STREAMING_CLIENTE_USUARIOS_HPP
#define STREAMING_CLIENTE_USUARIOS_HPP

#include <chrono>
#include <cstdint>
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

    // Igual, con un X-Id-Operacion elegido por quien llama (SPEC 17.6): la reconciliación usa uno
    // derivado del id del video, para que aunque se repita la cuota se libere una sola vez.
    // Por defecto ignora el id (los dobles de prueba de la V1.0 no lo necesitan).
    virtual void registrarUsoConId(uint32_t usuarioId, int64_t deltaBytes, const std::string& idOperacion) {
        (void)idOperacion;
        registrarUso(usuarioId, deltaBytes);
    }
};

// V2.0 (SPEC 17.6): cada reserva o liberación lleva un X-Id-Operacion único. Si no hay respuesta
// (o el API responde 503, que en una escritura de Usuarios significa NO_ES_PRIMARIO: no se
// aplicó nada), se reintenta hasta 3 veces con el MISMO id, esperando 200, 400 y 800 ms.
class ClienteUsuariosHttp : public IClienteUsuarios {
public:
    // url: una URL o una lista separada por comas (SPEC 15.3).
    ClienteUsuariosHttp(const std::string& url, std::string tokenInterno, ClienteHttpInterno::Opciones opciones = {},
                        std::chrono::milliseconds esperaReintento = std::chrono::milliseconds(200));

    InfoCuota obtenerCuota(uint32_t usuarioId) override;
    std::string obtenerNombre(uint32_t usuarioId) override;
    void registrarUso(uint32_t usuarioId, int64_t deltaBytes) override;
    void registrarUsoConId(uint32_t usuarioId, int64_t deltaBytes, const std::string& idOperacion) override;

    static constexpr int kReintentos = 3;
    // 32 caracteres hexadecimales aleatorios.
    static std::string nuevoIdOperacion();

private:
    ClienteHttpInterno http_;
    std::chrono::milliseconds esperaReintento_;
};

}  // namespace tecflix::streaming

#endif  // STREAMING_CLIENTE_USUARIOS_HPP

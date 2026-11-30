#include "tecflix/utilidades_http.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

#include <zlib.h>

namespace tecflix::http {

namespace {

bool esHexadecimal(const std::string& s) {
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
}

bool esNumero(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

}  // namespace

void responderJson(httplib::Response& res, int estado, const nlohmann::json& cuerpo) {
    res.status = estado;
    res.set_content(cuerpo.dump(), "application/json; charset=utf-8");
}

void responderError(httplib::Response& res, const ErrorApi& error) {
    responderJson(res, error.codigoHttp(), {{"error", {{"codigo", error.codigo()}, {"mensaje", error.what()}}}});
}

nlohmann::json parsearObjetoJson(const std::string& cuerpo) {
    nlohmann::json datos = nlohmann::json::parse(cuerpo, nullptr, false);
    if (datos.is_discarded() || !datos.is_object()) {
        throw ErrorApi(TipoError::DatosInvalidos, "El cuerpo debe ser un objeto JSON válido");
    }
    return datos;
}

bool parsearIdUsuario(const std::string& texto, uint32_t& id) {
    if (!esNumero(texto) || texto.size() > 10) return false;
    const unsigned long long valor = std::stoull(texto);
    if (valor == 0 || valor > 4294967295ULL) return false;
    id = static_cast<uint32_t>(valor);
    return true;
}

uint32_t usuarioSolicitante(const httplib::Request& req) {
    if (!req.has_header("X-Usuario-Id")) {
        throw ErrorApi(TipoError::NoAutenticado, "Falta el encabezado X-Usuario-Id");
    }
    uint32_t id = 0;
    if (!parsearIdUsuario(req.get_header_value("X-Usuario-Id"), id)) {
        throw ErrorApi(TipoError::NoAutenticado, "X-Usuario-Id debe ser un entero entre 1 y 4294967295");
    }
    return id;
}

bool tieneTokenInterno(const httplib::Request& req, const std::string& tokenEsperado) {
    const std::string recibido = req.get_header_value("X-Token-Interno");
    if (tokenEsperado.empty() || recibido.size() != tokenEsperado.size()) return false;
    // Tiempo constante: se recorren todos los caracteres aunque uno ya no coincida,
    // para no revelar cuántos caracteres del token adivinó un atacante.
    unsigned char diferencia = 0;
    for (size_t i = 0; i < recibido.size(); ++i) {
        diferencia |= static_cast<unsigned char>(recibido[i] ^ tokenEsperado[i]);
    }
    return diferencia == 0;
}

void verificarTokenInterno(const httplib::Request& req, const std::string& tokenEsperado) {
    if (!tieneTokenInterno(req, tokenEsperado)) {
        throw ErrorApi(TipoError::NoAutenticado, "X-Token-Interno inválido o ausente");
    }
}

std::string normalizarRuta(const std::string& ruta) {
    std::stringstream entrada(ruta);
    std::string segmento;
    std::string resultado;
    while (std::getline(entrada, segmento, '/')) {
        if (segmento.empty()) continue;
        if ((segmento.size() == 24 && esHexadecimal(segmento)) || esNumero(segmento)) {
            segmento = ":id";
        } else if (segmento.find('.') != std::string::npos) {
            segmento = ":archivo";
        }
        resultado += "/" + segmento;
    }
    return resultado.empty() ? "/" : resultado;
}

bool comprimirGzip(const std::string& datos, std::string& salida) {
    z_stream flujo{};
    // windowBits = 15 + 16: formato gzip (cabecera y CRC), que es lo que pide Content-Encoding: gzip.
    if (deflateInit2(&flujo, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
    salida.resize(deflateBound(&flujo, static_cast<uLong>(datos.size())));
    flujo.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(datos.data()));
    flujo.avail_in = static_cast<uInt>(datos.size());
    flujo.next_out = reinterpret_cast<Bytef*>(salida.data());
    flujo.avail_out = static_cast<uInt>(salida.size());
    const int resultado = deflate(&flujo, Z_FINISH);
    salida.resize(flujo.total_out);
    deflateEnd(&flujo);
    return resultado == Z_STREAM_END;
}

namespace {
constexpr char kAlfabetoBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int valorBase64(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}
}  // namespace

std::string codificarBase64(const std::string& datos) {
    std::string salida;
    salida.reserve((datos.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < datos.size(); i += 3) {
        const uint32_t bloque = (static_cast<uint8_t>(datos[i]) << 16) | (static_cast<uint8_t>(datos[i + 1]) << 8) |
                                static_cast<uint8_t>(datos[i + 2]);
        salida.push_back(kAlfabetoBase64[(bloque >> 18) & 0x3F]);
        salida.push_back(kAlfabetoBase64[(bloque >> 12) & 0x3F]);
        salida.push_back(kAlfabetoBase64[(bloque >> 6) & 0x3F]);
        salida.push_back(kAlfabetoBase64[bloque & 0x3F]);
    }
    const size_t resto = datos.size() - i;
    if (resto > 0) {
        uint32_t bloque = static_cast<uint8_t>(datos[i]) << 16;
        if (resto == 2) bloque |= static_cast<uint8_t>(datos[i + 1]) << 8;
        salida.push_back(kAlfabetoBase64[(bloque >> 18) & 0x3F]);
        salida.push_back(kAlfabetoBase64[(bloque >> 12) & 0x3F]);
        salida.push_back(resto == 2 ? kAlfabetoBase64[(bloque >> 6) & 0x3F] : '=');
        salida.push_back('=');
    }
    return salida;
}

bool decodificarBase64(const std::string& texto, std::string& salida) {
    salida.clear();
    if (texto.size() % 4 != 0) return false;
    salida.reserve(texto.size() / 4 * 3);
    for (size_t i = 0; i < texto.size(); i += 4) {
        const bool ultimo = i + 4 == texto.size();
        int valores[4];
        int relleno = 0;
        for (int j = 0; j < 4; ++j) {
            const char c = texto[i + j];
            // El relleno solo puede estar al final: en las dos últimas posiciones del último bloque.
            if (c == '=' && ultimo && j >= 2 && (j == 3 || texto[i + 3] == '=')) {
                valores[j] = 0;
                ++relleno;
                continue;
            }
            valores[j] = valorBase64(c);
            if (valores[j] < 0) return false;
        }
        const uint32_t bloque = (valores[0] << 18) | (valores[1] << 12) | (valores[2] << 6) | valores[3];
        salida.push_back(static_cast<char>((bloque >> 16) & 0xFF));
        if (relleno < 2) salida.push_back(static_cast<char>((bloque >> 8) & 0xFF));
        if (relleno < 1) salida.push_back(static_cast<char>(bloque & 0xFF));
    }
    return true;
}

}  // namespace tecflix::http

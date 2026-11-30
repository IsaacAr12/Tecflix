#include "replicador.hpp"

#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>

#include "btree_index.hpp"
#include "tecflix/errores.hpp"
#include "tecflix/utilidades_http.hpp"

namespace tecflix::usuarios {

namespace {

namespace fs = std::filesystem;

constexpr char kMagiaInstantanea[4] = {'T', 'F', 'X', 'S'};
constexpr size_t kCabeceraInstantanea = 4 + 3 * sizeof(uint64_t);

[[noreturn]] void noEsPrimario(const std::string& motivo) {
    throw ErrorApi(TipoError::NoEsPrimario, "Esta instancia no es la primaria del API de Usuarios (" + motivo + ")");
}

void escribirEntero(std::string& destino, uint64_t valor) {
    destino.append(reinterpret_cast<const char*>(&valor), sizeof(valor));
}

uint64_t leerEntero(const std::string& origen, size_t posicion) {
    uint64_t valor = 0;
    std::memcpy(&valor, origen.data() + posicion, sizeof(valor));
    return valor;
}

uint64_t enteroDelMensaje(const nlohmann::json& mensaje, const char* campo) {
    const auto valor = mensaje.find(campo);
    if (valor == mensaje.end() || !valor->is_number_unsigned()) {
        throw ErrorApi(TipoError::DatosInvalidos, std::string("Replicación sin '") + campo + "'");
    }
    return valor->get<uint64_t>();
}

}  // namespace

Replicador::Replicador(IAlmacenReplicable& almacen, GestorLiderazgo& gestor, IClientePar& par,
                       TablaOperaciones& operaciones, const fs::path& directorio)
    : almacen_(almacen),
      gestor_(gestor),
      par_(par),
      operaciones_(operaciones),
      directorio_(directorio),
      rutaEstado_(directorio / "replicacion.dat"),
      duracion_("replicacion_usuarios_duracion_ms", "Tiempo de replicar cada escritura de usuarios en el par", "ms"),
      fallos_("replicacion_usuarios_fallos_total", "Veces que la réplica no confirmó y salió de al_dia") {
    cargarEstado();
}

void Replicador::cargarEstado() {
    std::ifstream archivo(rutaEstado_, std::ios::binary);
    uint64_t valores[2] = {0, 0};
    if (archivo.read(reinterpret_cast<char*>(valores), sizeof(valores))) {
        epoca_ = valores[0];
        secuencia_ = valores[1];
    }
}

void Replicador::guardarEstado() {
    // 16 bytes: época y secuencia (SPEC 17.3, paso 3).
    std::ofstream archivo(rutaEstado_, std::ios::binary | std::ios::trunc);
    const uint64_t valores[2] = {epoca_, secuencia_};
    archivo.write(reinterpret_cast<const char*>(valores), sizeof(valores));
    archivo.flush();
    if (!archivo) throw ErrorAlmacenamiento("No se pudo escribir " + rutaEstado_.string());
}

uint64_t Replicador::epoca() {
    const std::lock_guard<std::mutex> candado(mutex_);
    return epoca_;
}

uint64_t Replicador::secuencia() {
    const std::lock_guard<std::mutex> candado(mutex_);
    return secuencia_;
}

void Replicador::alCambiarRol(bool esPrimario, uint64_t epoca) {
    if (!esPrimario) {
        // Sus archivos pueden tener una escritura que no se confirmó: se resincroniza (17.4).
        necesitaInstantanea_ = true;
        return;
    }
    const std::lock_guard<std::mutex> candado(mutex_);
    epoca_ = std::max(epoca_, epoca);
    necesitaInstantanea_ = false;
    instantaneaEnCurso_ = false;
    cola_.clear();
    guardarEstado();
}

void Replicador::verificarPuedeEscribir() {
    if (!gestor_.puedeEscribir()) noEsPrimario("sin lease vigente");
}

void Replicador::fallaDeLaReplica() {
    fallos_.sumar();
    // 17.3, paso 6: se saca a la réplica de al_dia ANTES de responder al cliente.
    if (!gestor_.quitarParDeAlDia()) noEsPrimario("la réplica no confirmó y no se pudo actualizar al_dia");
}

void Replicador::replicar(const RegistroUsuario& registro, const std::string& idOperacion,
                          const nlohmann::json& respuestaOperacion) {
    nlohmann::json mensaje;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        ++secuencia_;
        guardarEstado();
        mensaje = {{"epoca", epoca_},
                   {"secuencia", secuencia_},
                   {"registro", http::codificarBase64(std::string(reinterpret_cast<const char*>(&registro), sizeof(registro)))},
                   {"id_operacion", idOperacion},
                   {"respuesta_operacion", respuestaOperacion}};
        if (instantaneaEnCurso_) {
            cola_.push_back(std::move(mensaje));
            return;
        }
    }
    if (!gestor_.parAlDia()) return;  // sin copia: la réplica se pondrá al día con una instantánea

    const auto inicio = std::chrono::steady_clock::now();
    const IClientePar::Respuesta respuesta = par_.enviarReplicacion(mensaje, kLimiteReplicacion);
    duracion_.registrar(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - inicio).count());
    switch (respuesta) {
        case IClientePar::Respuesta::Aceptada:
            return;
        case IClientePar::Respuesta::EpocaObsoleta:
            // Otro tomó el liderazgo (17.3, paso 5).
            gestor_.declararReplica("la réplica conoce una época más nueva");
            noEsPrimario("época obsoleta");
        case IClientePar::Respuesta::Conflicto:
        case IClientePar::Respuesta::SinRespuesta:
            fallaDeLaReplica();
            return;
    }
}

std::string Replicador::generarInstantanea() {
    if (!gestor_.puedeEscribir()) noEsPrimario("solo el primario envía instantáneas");
    // Mientras la réplica se pone al día, las escrituras se confirman solo con la copia del
    // primario: no puede seguir en al_dia.
    if (gestor_.parAlDia() && !gestor_.quitarParDeAlDia()) noEsPrimario("no se pudo actualizar al_dia");

    std::string contenido;
    {
        const std::lock_guard<std::mutex> candado(mutex_);
        instantaneaEnCurso_ = true;
        cola_.clear();
        const std::string tabla = operaciones_.exportar().dump();
        contenido.append(kMagiaInstantanea, sizeof(kMagiaInstantanea));
        escribirEntero(contenido, epoca_);
        escribirEntero(contenido, secuencia_);
        escribirEntero(contenido, tabla.size());
        contenido += tabla;
    }
    std::ostringstream datos;
    almacen_.exportar(datos);
    contenido += datos.str();
    return contenido;
}

void Replicador::terminarEnvioInstantanea(bool exito) {
    while (true) {
        nlohmann::json mensaje;
        {
            const std::lock_guard<std::mutex> candado(mutex_);
            if (!instantaneaEnCurso_) return;
            if (!exito) {
                instantaneaEnCurso_ = false;
                cola_.clear();
                return;
            }
            if (cola_.empty()) {
                // Con el mutex tomado: ninguna escritura nueva puede quedar entre la última de la
                // cola y el momento en que la réplica vuelve a recibir replicaciones directas.
                instantaneaEnCurso_ = false;
                if (gestor_.agregarParAAlDia()) {
                    std::cout << "[user-api] " << gestor_.par() << " volvió a al_dia" << std::endl;
                }
                return;
            }
            mensaje = std::move(cola_.front());
            cola_.pop_front();
        }
        const IClientePar::Respuesta respuesta = par_.enviarReplicacion(mensaje, kLimiteCola);
        if (respuesta != IClientePar::Respuesta::Aceptada) {
            if (respuesta == IClientePar::Respuesta::EpocaObsoleta) gestor_.declararReplica("época obsoleta");
            exito = false;
        }
    }
}

Replicador::Resultado Replicador::aplicar(const nlohmann::json& mensaje) {
    if (!mensaje.is_object()) throw ErrorApi(TipoError::DatosInvalidos, "La replicación debe ser un objeto JSON");
    const uint64_t epoca = enteroDelMensaje(mensaje, "epoca");
    const uint64_t secuencia = enteroDelMensaje(mensaje, "secuencia");
    const auto registroTexto = mensaje.find("registro");
    std::string bytes;
    if (registroTexto == mensaje.end() || !registroTexto->is_string() ||
        !http::decodificarBase64(registroTexto->get<std::string>(), bytes) || bytes.size() != sizeof(RegistroUsuario)) {
        throw ErrorApi(TipoError::DatosInvalidos, "El registro replicado no es válido");
    }

    const std::lock_guard<std::mutex> candado(mutex_);
    if (epoca < epoca_) return Resultado::EpocaObsoleta;
    if (gestor_.esPrimario()) {
        if (epoca <= gestor_.epoca()) return Resultado::EpocaObsoleta;
        // Hay un primario con una época más nueva: esta instancia quedó atrás.
        gestor_.declararReplica("llegó una replicación de una época más nueva");
        necesitaInstantanea_ = true;
        return Resultado::Conflicto;
    }
    if (necesitaInstantanea_) return Resultado::Conflicto;
    if (epoca == epoca_ && secuencia <= secuencia_) return Resultado::Aceptada;  // ya estaba aplicada
    if (secuencia != secuencia_ + 1) {
        necesitaInstantanea_ = true;  // 17.3, paso 5: salto de secuencia
        return Resultado::Conflicto;
    }

    RegistroUsuario registro;
    std::memcpy(&registro, bytes.data(), sizeof(registro));
    almacen_.aplicarRegistro(registro);
    const auto idOperacion = mensaje.find("id_operacion");
    if (idOperacion != mensaje.end() && idOperacion->is_string() && !idOperacion->get<std::string>().empty()) {
        operaciones_.guardar(idOperacion->get<std::string>(), mensaje.value("respuesta_operacion", nlohmann::json()));
    }
    epoca_ = epoca;
    secuencia_ = secuencia;
    guardarEstado();
    return Resultado::Aceptada;
}

bool Replicador::sincronizar() {
    const std::lock_guard<std::mutex> candado(mutex_);
    const std::optional<std::string> instantanea = par_.pedirInstantanea();
    if (!instantanea) return false;
    const std::string& datos = *instantanea;
    if (datos.size() < kCabeceraInstantanea || std::memcmp(datos.data(), kMagiaInstantanea, 4) != 0) {
        std::cerr << "[user-api] La instantánea recibida no es válida\n";
        return false;
    }
    const uint64_t epoca = leerEntero(datos, 4);
    const uint64_t secuencia = leerEntero(datos, 12);
    const uint64_t largoTabla = leerEntero(datos, 20);
    if (datos.size() - kCabeceraInstantanea < largoTabla) {
        std::cerr << "[user-api] La instantánea recibida está incompleta\n";
        return false;
    }
    const auto tabla = nlohmann::json::parse(datos.substr(kCabeceraInstantanea, largoTabla), nullptr, false);

    // 17.4, paso 3: se escribe aparte y se renombra (atómico), nunca se edita usuarios.dat en sitio.
    const fs::path nuevo = directorio_ / "usuarios.dat.nuevo";
    {
        std::ofstream archivo(nuevo, std::ios::binary | std::ios::trunc);
        archivo.write(datos.data() + kCabeceraInstantanea + largoTabla,
                      static_cast<std::streamsize>(datos.size() - kCabeceraInstantanea - largoTabla));
        archivo.flush();
        if (!archivo) {
            std::cerr << "[user-api] No se pudo escribir " << nuevo << "\n";
            return false;
        }
    }
    almacen_.reemplazarCon(nuevo);
    operaciones_.importar(tabla);
    epoca_ = epoca;
    secuencia_ = secuencia;
    guardarEstado();
    necesitaInstantanea_ = false;
    std::cout << "[user-api] Resincronizado con " << gestor_.par() << " (época " << epoca << ", secuencia "
              << secuencia << ")" << std::endl;
    return true;
}

}  // namespace tecflix::usuarios

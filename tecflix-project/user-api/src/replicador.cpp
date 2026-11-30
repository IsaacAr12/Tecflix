#include "replicador.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

#include "btree_index.hpp"
#include "registro_usuario.hpp"
#include "tecflix/errores.hpp"
#include "tecflix/utilidades_http.hpp"

namespace tecflix::usuarios {

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

[[noreturn]] void noEsPrimario() {
    throw ErrorApi(TipoError::NoEsPrimario, "Esta instancia de usuarios no es la primaria; reintente la operación");
}

[[noreturn]] void mensajeInvalido(const std::string& detalle) {
    throw ErrorApi(TipoError::DatosInvalidos, "Replicación inválida: " + detalle);
}

uint64_t leerSecuencia(const json& mensaje) {
    const auto valor = mensaje.find("secuencia");
    if (valor == mensaje.end() || !valor->is_number_integer() || valor->get<int64_t>() < 0) {
        mensajeInvalido("secuencia debe ser un entero no negativo");
    }
    return valor->get<uint64_t>();
}

int64_t leerEpoca(const json& mensaje) {
    const auto valor = mensaje.find("epoca");
    if (valor == mensaje.end() || !valor->is_number_integer()) mensajeInvalido("epoca debe ser un entero");
    return valor->get<int64_t>();
}

std::string textoBase64(const json& mensaje, const char* campo) {
    const auto valor = mensaje.find(campo);
    std::string bytes;
    if (valor == mensaje.end() || !valor->is_string() || !http::decodificarBase64(valor->get<std::string>(), bytes)) {
        mensajeInvalido(std::string(campo) + " debe ser base64");
    }
    return bytes;
}

}  // namespace

Replicador::Replicador(GestorLiderazgo& gestor, IClientePar& par, ServicioUsuarios& servicio,
                       IRepositorioUsuarios& repositorio, const std::string& directorioDatos, Opciones opciones)
    : gestor_(gestor),
      par_(par),
      servicio_(servicio),
      repositorio_(repositorio),
      directorio_(directorioDatos),
      rutaEstado_((fs::path(directorioDatos) / "replicacion.dat").string()),
      opciones_(opciones) {
    cargarEstado();
    sincronizado_ = gestor_.esPrimario();
    gestor_.alCambiarRol([this](bool primario) { alCambiarRol(primario); });
    servicio_.configurarReplicacion(this);
}

Replicador::~Replicador() {
    detener();
    servicio_.configurarReplicacion(nullptr);
    gestor_.alCambiarRol(nullptr);
}

// ------------------------------------------------------------------ estado en disco

void Replicador::cargarEstado() {
    std::ifstream archivo(rutaEstado_, std::ios::binary);
    uint64_t valores[2] = {0, 0};
    if (archivo.read(reinterpret_cast<char*>(valores), sizeof(valores))) {
        epocaConocida_ = static_cast<int64_t>(valores[0]);
        secuencia_ = valores[1];
    }
}

void Replicador::guardarEstado() {
    // 16 bytes: época y secuencia, uint64_t cada uno (SPEC 17.3, paso 3).
    const uint64_t valores[2] = {static_cast<uint64_t>(epocaConocida_.load()), secuencia_.load()};
    std::ofstream archivo(rutaEstado_, std::ios::binary | std::ios::trunc);
    archivo.write(reinterpret_cast<const char*>(valores), sizeof(valores));
    archivo.flush();
    if (!archivo) throw ErrorAlmacenamiento("No se pudo escribir " + rutaEstado_);
}

void Replicador::alCambiarRol(bool primario) {
    // Al pasar a primario sus archivos son los que mandan. Al dejar de serlo, nunca se confía en
    // sus archivos: se resincroniza con el nuevo primario (17.4).
    sincronizado_ = primario;
    if (!primario) despertar_.notify_all();
}

// ------------------------------------------------------------------ primario

void Replicador::verificarPuedeEscribir() {
    if (!gestor_.puedeEscribir()) noEsPrimario();
}

void Replicador::replicar(const Usuario& usuario, const std::string& idOperacion, const json& respuesta) {
    const int64_t epoca = gestor_.epoca();
    const uint64_t secuencia = secuencia_.load() + 1;
    secuencia_ = secuencia;
    epocaConocida_ = std::max(epocaConocida_.load(), epoca);
    guardarEstado();

    const RegistroUsuario registro = aRegistro(usuario);
    json mensaje = {{"epoca", epoca},
                    {"secuencia", secuencia},
                    {"registro", http::codificarBase64(std::string(reinterpret_cast<const char*>(&registro),
                                                                   sizeof(registro)))}};
    if (!idOperacion.empty()) {
        mensaje["id_operacion"] = idOperacion;
        mensaje["respuesta_operacion"] = respuesta;
    }

    // La bitácora es solo del mandato actual.
    if (!bitacora_.empty() && bitacora_.back().mensaje["epoca"].get<int64_t>() != epoca) bitacora_.clear();
    bitacora_.push_back({secuencia, mensaje});
    while (bitacora_.size() > opciones_.maximoBitacora) bitacora_.pop_front();

    const std::string& par = gestor_.par();
    if (!gestor_.estaAlDia(par)) return;  // la réplica se pondrá al día con una instantánea

    const auto inicio = std::chrono::steady_clock::now();
    const ResultadoReplicacion resultado = par_.enviarReplicacion(mensaje);
    duracion_.registrar(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - inicio).count());

    if (resultado == ResultadoReplicacion::Aceptada) return;
    if (resultado == ResultadoReplicacion::EpocaObsoleta) {
        // Otro nodo tomó el liderazgo con una época mayor.
        gestor_.renunciar();
        noEsPrimario();
    }
    // Timeout, error de red o salto de secuencia: la réplica sale de al_dia antes de responder al
    // cliente (17.3, paso 6). Si tampoco se puede escribir eso en MongoDB, esta instancia deja de
    // ser primaria: la escritura queda solo en su disco y se descarta al resincronizarse.
    fallos_.sumar();
    std::cerr << "[user-api] La réplica " << par << " no confirmó la secuencia " << secuencia
              << "; se saca de al_dia\n";
    if (!gestor_.quitarDeAlDia(par)) {
        gestor_.renunciar();
        noEsPrimario();
    }
}

json Replicador::crearInstantanea() {
    json instantanea;
    servicio_.ejecutarExclusivo([&] {
        if (!gestor_.puedeEscribir()) noEsPrimario();
        std::ostringstream datos;
        repositorio_.exportar(datos);
        instantanea = {{"epoca", gestor_.epoca()},
                       {"secuencia", secuencia_.load()},
                       {"operaciones", servicio_.operaciones().exportar()},
                       {"datos", http::codificarBase64(datos.str())}};
    });
    instantaneas_.sumar(1, {{"tipo", "enviada"}});
    return instantanea;
}

void Replicador::confirmarInstantanea(const std::string& nodo, uint64_t secuencia) {
    servicio_.ejecutarExclusivo([&] {
        if (!gestor_.puedeEscribir()) noEsPrimario();
        if (nodo != gestor_.par()) throw ErrorApi(TipoError::DatosInvalidos, "Nodo desconocido: '" + nodo + "'");
        const uint64_t actual = secuencia_.load();
        if (secuencia > actual) throw ErrorApi(TipoError::Conflicto, "La secuencia confirmada es mayor que la del primario");

        // Lo escrito después de la instantánea, en orden. Si la bitácora ya no lo tiene completo,
        // la réplica pide otra instantánea.
        std::vector<const json*> pendientes;
        for (const Entrada& entrada : bitacora_) {
            if (entrada.secuencia > secuencia) pendientes.push_back(&entrada.mensaje);
        }
        if (pendientes.size() != actual - secuencia ||
            (!pendientes.empty() && (*pendientes.front())["secuencia"].get<uint64_t>() != secuencia + 1)) {
            throw ErrorApi(TipoError::Conflicto, "La réplica está demasiado atrasada; pida otra instantánea");
        }
        for (const json* mensaje : pendientes) {
            if (par_.enviarReplicacion(*mensaje) != ResultadoReplicacion::Aceptada) {
                throw ErrorApi(TipoError::ServicioNoDisponible, "La réplica no aceptó las escrituras pendientes");
            }
        }
        if (!gestor_.agregarAAlDia(nodo)) {
            throw ErrorApi(TipoError::ServicioNoDisponible, "No se pudo volver a agregar la réplica a al_dia");
        }
        std::cerr << "[user-api] La réplica " << nodo << " está al día (secuencia " << actual << ")\n";
    });
}

// ------------------------------------------------------------------ réplica

ResultadoReplicacion Replicador::aplicarReplicacion(const json& mensaje) {
    const int64_t epoca = leerEpoca(mensaje);
    const uint64_t secuencia = leerSecuencia(mensaje);
    const std::string bytes = textoBase64(mensaje, "registro");
    if (bytes.size() != sizeof(RegistroUsuario)) mensajeInvalido("el registro debe tener 176 bytes");
    RegistroUsuario registro;
    std::copy(bytes.begin(), bytes.end(), reinterpret_cast<char*>(&registro));
    const std::string idOperacion = mensaje.value("id_operacion", "");

    ResultadoReplicacion resultado = ResultadoReplicacion::Aceptada;
    servicio_.ejecutarExclusivo([&] {
        if (epoca < std::max(epocaConocida_.load(), gestor_.epoca())) {
            resultado = ResultadoReplicacion::EpocaObsoleta;
            return;
        }
        if (gestor_.esPrimario()) {
            if (epoca <= gestor_.epoca()) {
                resultado = ResultadoReplicacion::EpocaObsoleta;
                return;
            }
            gestor_.renunciar();  // hay un primario más nuevo: este pasa a réplica y se resincroniza
        }
        if (!sincronizado_.load()) {
            resultado = ResultadoReplicacion::Conflicto;
            return;
        }
        if (epoca == epocaConocida_.load() && secuencia <= secuencia_.load()) return;  // ya la tenía
        if (secuencia != secuencia_.load() + 1) {
            std::cerr << "[user-api] Salto de secuencia (esperaba " << secuencia_.load() + 1 << ", llegó "
                      << secuencia << "); se necesita una instantánea\n";
            sincronizado_ = false;
            despertar_.notify_all();
            resultado = ResultadoReplicacion::Conflicto;
            return;
        }
        repositorio_.aplicarRegistro(desdeRegistro(registro));
        if (!idOperacion.empty()) servicio_.operaciones().guardar(idOperacion, mensaje.value("respuesta_operacion", json{}));
        secuencia_ = secuencia;
        epocaConocida_ = epoca;
        guardarEstado();
    });
    return resultado;
}

bool Replicador::resincronizar() {
    if (gestor_.esPrimario()) {
        sincronizado_ = true;
        return true;
    }
    const std::optional<json> instantanea = par_.pedirInstantanea();
    if (!instantanea) return false;

    int64_t epoca = 0;
    uint64_t secuencia = 0;
    std::string datos;
    try {
        epoca = leerEpoca(*instantanea);
        secuencia = leerSecuencia(*instantanea);
        datos = textoBase64(*instantanea, "datos");
    } catch (const ErrorApi& e) {
        std::cerr << "[user-api] Instantánea inválida: " << e.what() << "\n";
        return false;
    }

    bool aplicada = false;
    try {
        servicio_.ejecutarExclusivo([&] {
            if (gestor_.esPrimario()) return;  // se volvió primario mientras tanto: sus archivos mandan
            const std::string temporal = (fs::path(directorio_) / "usuarios.dat.nuevo").string();
            {
                std::ofstream archivo(temporal, std::ios::binary | std::ios::trunc);
                archivo.write(datos.data(), static_cast<std::streamsize>(datos.size()));
                archivo.flush();
                if (!archivo) throw ErrorAlmacenamiento("No se pudo escribir " + temporal);
            }
            repositorio_.reemplazarCon(temporal);
            servicio_.operaciones().importar(instantanea->value("operaciones", json::object()));
            secuencia_ = secuencia;
            epocaConocida_ = epoca;
            guardarEstado();
            bitacora_.clear();
            sincronizado_ = true;
            aplicada = true;
        });
    } catch (const std::exception& e) {
        std::cerr << "[user-api] No se pudo aplicar la instantánea: " << e.what() << "\n";
        return false;
    }
    if (!aplicada) return gestor_.esPrimario();
    instantaneas_.sumar(1, {{"tipo", "aplicada"}});

    if (!par_.confirmarInstantanea(gestor_.nodo(), secuencia)) {
        sincronizado_ = false;
        return false;
    }
    gestor_.refrescar();
    std::cerr << "[user-api] Resincronizado con el primario (época " << epoca << ", secuencia " << secuencia << ")\n";
    return true;
}

bool Replicador::necesitaResincronizar() const {
    return !gestor_.esPrimario() && (!sincronizado_.load() || !gestor_.estaAlDia(gestor_.nodo()));
}

void Replicador::iniciar() {
    {
        const std::lock_guard<std::mutex> candado(mutexHilo_);
        if (hilo_.joinable()) return;
        detenido_ = false;
    }
    hilo_ = std::thread([this] { bucle(); });
}

void Replicador::bucle() {
    std::unique_lock<std::mutex> candado(mutexHilo_);
    while (!detenido_) {
        if (necesitaResincronizar()) {
            candado.unlock();
            try {
                resincronizar();
            } catch (const std::exception& e) {
                std::cerr << "[user-api] Falló la resincronización: " << e.what() << "\n";
            }
            candado.lock();
        }
        despertar_.wait_for(candado, opciones_.esperaResincronizacion, [this] { return detenido_; });
    }
}

void Replicador::detener() {
    {
        const std::lock_guard<std::mutex> candado(mutexHilo_);
        detenido_ = true;
    }
    despertar_.notify_all();
    if (hilo_.joinable()) hilo_.join();
}

}  // namespace tecflix::usuarios

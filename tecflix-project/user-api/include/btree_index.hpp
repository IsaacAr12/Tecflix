#ifndef BTREE_INDEX_HPP
#define BTREE_INDEX_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>

#include "tecflix/telemetria.hpp"

namespace tecflix {

// Orden y capacidad del árbol B (SPEC 3.1).
constexpr size_t ORDEN_M = 5;
constexpr size_t MAX_CLAVES = ORDEN_M - 1;

// Falla una lectura o escritura del archivo de índices, o el archivo no es válido.
class ErrorAlmacenamiento : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Asocia el id de un usuario con la posición de su registro en usuarios.dat (SPEC 3.2).
struct ParClaveValor {
    uint32_t id_usuario;
    uint64_t byte_offset;
};

// Página del árbol B (SPEC 3.1). Se guarda en disco tal cual, así que solo contiene
// tipos de tamaño fijo. hijos[i] es la posición en bytes del hijo i; 0 significa "sin hijo".
struct NodoBTree {
    uint32_t numClaves;
    std::array<ParClaveValor, MAX_CLAVES> elementos;
    std::array<uint64_t, ORDEN_M> hijos;
};

static_assert(std::is_trivially_copyable_v<NodoBTree>, "NodoBTree se escribe a disco byte a byte");
static_assert(sizeof(ParClaveValor) == 16, "ParClaveValor debe ocupar 16 bytes");
static_assert(sizeof(NodoBTree) == 112, "NodoBTree debe ocupar 112 bytes");

// Árbol B en disco (SPEC 3 y 4). El archivo empieza con una cabecera de 8 bytes con la
// posición de la raíz; los nodos se guardan desde el byte 8, por eso la posición 0 significa
// "sin nodo".
//
// No es seguro entre hilos: quien lo use debe serializar los accesos (SPEC 4.3).
class BTreeIndex {
public:
    // Abre el archivo o, si no existe (o está vacío), lo crea con la cabecera y una raíz vacía.
    // Lanza ErrorAlmacenamiento si el archivo existe pero no es un índice válido.
    explicit BTreeIndex(const std::string& nombreArchivo);
    ~BTreeIndex();

    BTreeIndex(const BTreeIndex&) = delete;
    BTreeIndex& operator=(const BTreeIndex&) = delete;

    // Posición del registro del usuario en usuarios.dat, o nullopt si el id no está.
    std::optional<uint64_t> buscar(uint32_t clave);

    // Agrega el par. Devuelve false, sin tocar el archivo, si el id ya existe.
    bool insertar(uint32_t id_usuario, uint64_t data_offset);

    // Diagnóstico (lo usan las pruebas): cantidad de claves y verificación de los
    // invariantes de SPEC 4.3. validarEstructura() devuelve false si alguno falla.
    uint64_t contarClaves();
    bool validarEstructura();

    // Cantidad de niveles del árbol (1 = solo la raíz).
    int altura();

    bool saludable() const { return archivoIndice.good(); }

private:
    static constexpr uint64_t kTamanoCabecera = sizeof(uint64_t);

    std::fstream archivoIndice;
    uint64_t raiz = 0;
    uint64_t lecturasOperacion = 0;  // nodos leídos en la operación en curso

    Histograma busquedaDuracion_;
    Contador lecturasDisco_;

    // Divide el hijo lleno padre.hijos[indiceHijo]: el hijo conserva las 2 primeras claves,
    // la del medio sube a `padre` y la última pasa a un nodo nuevo al final del archivo.
    // Escribe el hijo, el nodo nuevo y el padre (en `posicionPadre`).
    void dividirNodo(NodoBTree& padre, uint64_t posicionPadre, int indiceHijo);

    // Inserta en el subárbol que empieza en `nodo` (leído de `posicion`), que no está lleno.
    void insertarNoLleno(NodoBTree nodo, uint64_t posicion, uint32_t id_usuario, uint64_t data_offset);

    NodoBTree leerNodo(uint64_t posicion);
    void escribirNodo(const NodoBTree& nodo, uint64_t posicion);
    // Escribe el nodo al final del archivo y devuelve su posición.
    uint64_t anexarNodo(const NodoBTree& nodo);
    void leerCabecera();
    void escribirCabecera();
    void inicializarArchivoNuevo();
    void reportarOperacion(const char* operacion);
    // Si el flujo quedó en error tras una lectura o escritura, lo limpia y lanza ErrorAlmacenamiento.
    void verificarFlujo(const char* accion);
    // Búsqueda sin telemetría (la usa buscar() e insertar()).
    std::optional<uint64_t> localizar(uint32_t clave);

    // Recorrido recursivo de validarEstructura(). Devuelve false si el subárbol es inválido.
    bool validarSubarbol(uint64_t posicion, int nivel, int& nivelHojas, bool hayMinimo, uint32_t minimo,
                         bool hayMaximo, uint32_t maximo, uint64_t& claves);
    static bool esHoja(const NodoBTree& nodo) { return nodo.hijos[0] == 0; }
    static NodoBTree nodoVacio();
};

}  // namespace tecflix

#endif  // BTREE_INDEX_HPP

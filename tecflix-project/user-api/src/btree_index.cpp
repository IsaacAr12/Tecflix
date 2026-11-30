#include "btree_index.hpp"

#include <chrono>
#include <cstring>
#include <vector>

namespace tecflix {

NodoBTree BTreeIndex::nodoVacio() {
    // Todo en ceros, incluido el relleno de ParClaveValor: así nunca se escriben bytes sin inicializar.
    NodoBTree nodo;
    std::memset(&nodo, 0, sizeof(nodo));
    return nodo;
}

BTreeIndex::BTreeIndex(const std::string& nombreArchivo, size_t capacidadCache)
    : capacidadCache(capacidadCache),
      busquedaDuracion_("btree_busqueda_duracion_ms", "Duración de las búsquedas en el árbol B", "ms"),
      lecturasDisco_("btree_lecturas_disco_total", "Nodos del árbol B leídos del disco"),
      cache_("btree_cache_total", "Lecturas de nodos del árbol B según la caché (O3)") {
    constexpr auto modo = std::ios::in | std::ios::out | std::ios::binary;
    archivoIndice.open(nombreArchivo, modo);
    if (!archivoIndice.is_open()) {
        // No existe: se crea vacío y se vuelve a abrir para lectura y escritura.
        std::ofstream(nombreArchivo, std::ios::binary);
        archivoIndice.open(nombreArchivo, modo);
        if (!archivoIndice.is_open()) {
            throw ErrorAlmacenamiento("No se pudo crear el archivo de índices: " + nombreArchivo);
        }
        inicializarArchivoNuevo();
        return;
    }

    archivoIndice.seekg(0, std::ios::end);
    const auto tamano = static_cast<uint64_t>(archivoIndice.tellg());
    if (tamano == 0) {
        inicializarArchivoNuevo();
        return;
    }
    if (tamano < kTamanoCabecera + sizeof(NodoBTree) || (tamano - kTamanoCabecera) % sizeof(NodoBTree) != 0) {
        throw ErrorAlmacenamiento("El archivo de índices está truncado o no es un índice: " + nombreArchivo);
    }
    leerCabecera();
    // La raíz debe apuntar al inicio de un nodo que exista dentro del archivo.
    if (raiz < kTamanoCabecera || (raiz - kTamanoCabecera) % sizeof(NodoBTree) != 0 ||
        raiz + sizeof(NodoBTree) > tamano) {
        throw ErrorAlmacenamiento("La cabecera del archivo de índices apunta a una raíz inválida");
    }
}

BTreeIndex::~BTreeIndex() {
    // La raíz ya se escribe cada vez que cambia; aquí solo se vacían los búfers.
    if (archivoIndice.is_open()) {
        archivoIndice.flush();
        archivoIndice.close();
    }
}

void BTreeIndex::inicializarArchivoNuevo() {
    raiz = kTamanoCabecera;
    escribirCabecera();
    escribirNodo(nodoVacio(), raiz);
    archivoIndice.flush();
    verificarFlujo("inicializar el archivo de índices");
}

void BTreeIndex::leerCabecera() {
    archivoIndice.seekg(0);
    archivoIndice.read(reinterpret_cast<char*>(&raiz), sizeof(raiz));
    verificarFlujo("leer la cabecera");
}

void BTreeIndex::escribirCabecera() {
    archivoIndice.seekp(0);
    archivoIndice.write(reinterpret_cast<const char*>(&raiz), sizeof(raiz));
    archivoIndice.flush();
    verificarFlujo("escribir la cabecera");
}

void BTreeIndex::verificarFlujo(const char* accion) {
    if (!archivoIndice) {
        archivoIndice.clear();
        throw ErrorAlmacenamiento(std::string("Falló el acceso al archivo de índices al ") + accion);
    }
}

bool BTreeIndex::buscarEnCache(uint64_t posicion, NodoBTree& nodo) {
    if (capacidadCache == 0) return false;
    const auto it = posicionEnCache.find(posicion);
    if (it == posicionEnCache.end()) {
        cache_.sumar(1, {{"resultado", "fallo"}});
        return false;
    }
    cacheNodos.splice(cacheNodos.begin(), cacheNodos, it->second);  // pasa a ser el más reciente
    nodo = it->second->second;
    cache_.sumar(1, {{"resultado", "acierto"}});
    return true;
}

void BTreeIndex::guardarEnCache(uint64_t posicion, const NodoBTree& nodo) {
    if (capacidadCache == 0) return;
    const auto it = posicionEnCache.find(posicion);
    if (it != posicionEnCache.end()) {
        it->second->second = nodo;
        cacheNodos.splice(cacheNodos.begin(), cacheNodos, it->second);
        return;
    }
    if (cacheNodos.size() >= capacidadCache) {
        posicionEnCache.erase(cacheNodos.back().first);  // expulsa el usado hace más tiempo
        cacheNodos.pop_back();
    }
    cacheNodos.emplace_front(posicion, nodo);
    posicionEnCache.emplace(posicion, cacheNodos.begin());
}

NodoBTree BTreeIndex::leerNodo(uint64_t posicion) {
    NodoBTree nodo;
    if (buscarEnCache(posicion, nodo)) return nodo;
    archivoIndice.seekg(static_cast<std::streamoff>(posicion));
    archivoIndice.read(reinterpret_cast<char*>(&nodo), sizeof(nodo));
    verificarFlujo("leer un nodo");
    if (nodo.numClaves > MAX_CLAVES) {
        throw ErrorAlmacenamiento("Nodo corrupto: tiene más claves que la capacidad del árbol");
    }
    ++lecturasOperacion;
    ++lecturasDisco;
    guardarEnCache(posicion, nodo);
    return nodo;
}

void BTreeIndex::escribirNodo(const NodoBTree& nodo, uint64_t posicion) {
    // Siempre en la posición absoluta con la que se leyó el nodo (SPEC 4.2).
    archivoIndice.seekp(static_cast<std::streamoff>(posicion));
    archivoIndice.write(reinterpret_cast<const char*>(&nodo), sizeof(nodo));
    verificarFlujo("escribir un nodo");
    guardarEnCache(posicion, nodo);  // solo si la escritura en disco funcionó
}

uint64_t BTreeIndex::anexarNodo(const NodoBTree& nodo) {
    // SPEC 4.2: el cabezal va explícitamente al final antes de calcular la posición del nodo
    // nuevo, para no pisar bloques anteriores.
    archivoIndice.seekp(0, std::ios::end);
    const std::streampos posicion = archivoIndice.tellp();
    verificarFlujo("calcular la posición de un nodo nuevo");
    archivoIndice.write(reinterpret_cast<const char*>(&nodo), sizeof(nodo));
    verificarFlujo("agregar un nodo");
    guardarEnCache(static_cast<uint64_t>(posicion), nodo);
    return static_cast<uint64_t>(posicion);
}

void BTreeIndex::reportarOperacion(const char* operacion) {
    if (lecturasOperacion > 0) lecturasDisco_.sumar(lecturasOperacion, {{"operacion", operacion}});
    lecturasOperacion = 0;
}

std::optional<uint64_t> BTreeIndex::localizar(uint32_t clave) {
    uint64_t posicionActual = raiz;
    while (posicionActual != 0) {
        const NodoBTree nodo = leerNodo(posicionActual);
        size_t i = 0;
        while (i < nodo.numClaves && clave > nodo.elementos[i].id_usuario) ++i;
        if (i < nodo.numClaves && clave == nodo.elementos[i].id_usuario) return nodo.elementos[i].byte_offset;
        // En una hoja hijos[i] vale 0 y el ciclo termina.
        posicionActual = nodo.hijos[i];
    }
    return std::nullopt;
}

std::optional<uint64_t> BTreeIndex::buscar(uint32_t clave) {
    lecturasOperacion = 0;
    const auto inicio = std::chrono::steady_clock::now();
    const std::optional<uint64_t> resultado = localizar(clave);
    const double milisegundos =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - inicio).count();
    busquedaDuracion_.registrar(milisegundos, {{"encontrado", resultado ? "si" : "no"}});
    reportarOperacion("buscar");
    return resultado;
}

bool BTreeIndex::insertar(uint32_t id_usuario, uint64_t data_offset) {
    lecturasOperacion = 0;
    if (localizar(id_usuario)) {
        reportarOperacion("insertar");
        return false;
    }

    const NodoBTree nodoRaiz = leerNodo(raiz);
    if (nodoRaiz.numClaves == MAX_CLAVES) {
        // La raíz está llena: se crea una raíz nueva (ya escrita en disco, para que
        // dividirNodo la pueda actualizar) y la raíz vieja pasa a ser su primer hijo.
        NodoBTree nuevaRaiz = nodoVacio();
        nuevaRaiz.hijos[0] = raiz;
        const uint64_t posicionNueva = anexarNodo(nuevaRaiz);
        dividirNodo(nuevaRaiz, posicionNueva, 0);
        raiz = posicionNueva;
        escribirCabecera();
        insertarNoLleno(nuevaRaiz, posicionNueva, id_usuario, data_offset);
    } else {
        insertarNoLleno(nodoRaiz, raiz, id_usuario, data_offset);
    }
    archivoIndice.flush();
    verificarFlujo("vaciar los búfers");
    reportarOperacion("insertar");
    return true;
}

void BTreeIndex::dividirNodo(NodoBTree& padre, uint64_t posicionPadre, int indiceHijo) {
    constexpr size_t medio = MAX_CLAVES / 2;                      // índice de la clave que sube
    constexpr size_t clavesDerecha = MAX_CLAVES - medio - 1;      // claves que pasan al nodo nuevo

    const uint64_t posicionHijo = padre.hijos[indiceHijo];
    NodoBTree hijo = leerNodo(posicionHijo);
    const bool hijoEsHoja = esHoja(hijo);

    NodoBTree nuevo = nodoVacio();
    nuevo.numClaves = clavesDerecha;
    for (size_t j = 0; j < clavesDerecha; ++j) nuevo.elementos[j] = hijo.elementos[medio + 1 + j];
    if (!hijoEsHoja) {
        for (size_t j = 0; j <= clavesDerecha; ++j) nuevo.hijos[j] = hijo.hijos[medio + 1 + j];
    }

    const ParClaveValor promovida = hijo.elementos[medio];
    // El hijo conserva solo la mitad izquierda; lo que se movió se pone en ceros.
    for (size_t j = medio; j < MAX_CLAVES; ++j) hijo.elementos[j] = ParClaveValor{0, 0};
    for (size_t j = medio + 1; j < ORDEN_M; ++j) hijo.hijos[j] = 0;
    hijo.numClaves = medio;

    const uint64_t posicionNuevo = anexarNodo(nuevo);

    // Se abre un espacio en el padre para la clave promovida y el hijo nuevo.
    for (int j = static_cast<int>(padre.numClaves); j > indiceHijo; --j) padre.hijos[j + 1] = padre.hijos[j];
    padre.hijos[indiceHijo + 1] = posicionNuevo;
    for (int j = static_cast<int>(padre.numClaves) - 1; j >= indiceHijo; --j) padre.elementos[j + 1] = padre.elementos[j];
    padre.elementos[indiceHijo] = promovida;
    ++padre.numClaves;

    // Orden de escritura: nodo nuevo (ya anexado), padre y, por último, el hijo recortado.
    // Si el proceso cae a la mitad, el árbol sigue siendo buscable: lo peor que queda es un
    // hijo con claves repetidas, que se ignoran al buscar.
    escribirNodo(padre, posicionPadre);
    escribirNodo(hijo, posicionHijo);
}

void BTreeIndex::insertarNoLleno(NodoBTree nodo, uint64_t posicion, uint32_t id_usuario, uint64_t data_offset) {
    while (true) {
        int i = static_cast<int>(nodo.numClaves) - 1;
        if (esHoja(nodo)) {
            while (i >= 0 && nodo.elementos[i].id_usuario > id_usuario) {
                nodo.elementos[i + 1] = nodo.elementos[i];
                --i;
            }
            nodo.elementos[i + 1] = ParClaveValor{id_usuario, data_offset};
            ++nodo.numClaves;
            escribirNodo(nodo, posicion);
            return;
        }

        while (i >= 0 && nodo.elementos[i].id_usuario > id_usuario) --i;
        ++i;  // índice del hijo por el que se baja
        uint64_t posicionHijo = nodo.hijos[i];
        NodoBTree hijo = leerNodo(posicionHijo);
        if (hijo.numClaves == MAX_CLAVES) {
            // División proactiva: `nodo` queda actualizado en memoria, así que no se vuelve a leer.
            dividirNodo(nodo, posicion, i);
            if (id_usuario > nodo.elementos[i].id_usuario) ++i;
            posicionHijo = nodo.hijos[i];
            hijo = leerNodo(posicionHijo);  // el hijo izquierdo cambió en disco
        }
        nodo = hijo;
        posicion = posicionHijo;
    }
}

uint64_t BTreeIndex::contarClaves() {
    uint64_t total = 0;
    std::vector<uint64_t> pendientes{raiz};
    while (!pendientes.empty()) {
        const uint64_t posicion = pendientes.back();
        pendientes.pop_back();
        const NodoBTree nodo = leerNodo(posicion);
        total += nodo.numClaves;
        if (!esHoja(nodo)) {
            for (size_t i = 0; i <= nodo.numClaves; ++i) pendientes.push_back(nodo.hijos[i]);
        }
    }
    return total;
}

int BTreeIndex::altura() {
    int niveles = 1;
    NodoBTree nodo = leerNodo(raiz);
    while (!esHoja(nodo)) {
        nodo = leerNodo(nodo.hijos[0]);
        ++niveles;
    }
    return niveles;
}

bool BTreeIndex::validarEstructura() {
    int nivelHojas = -1;
    uint64_t claves = 0;
    return validarSubarbol(raiz, 1, nivelHojas, false, 0, false, 0, claves);
}

bool BTreeIndex::validarSubarbol(uint64_t posicion, int nivel, int& nivelHojas, bool hayMinimo, uint32_t minimo,
                                 bool hayMaximo, uint32_t maximo, uint64_t& claves) {
    const NodoBTree nodo = leerNodo(posicion);

    // 1 y 4: claves en orden estricto y dentro del rango que fija el padre.
    for (size_t i = 0; i < nodo.numClaves; ++i) {
        const uint32_t id = nodo.elementos[i].id_usuario;
        if (i > 0 && id <= nodo.elementos[i - 1].id_usuario) return false;
        if (hayMinimo && id <= minimo) return false;
        if (hayMaximo && id >= maximo) return false;
    }
    claves += nodo.numClaves;

    if (esHoja(nodo)) {
        // 2: una hoja tiene todos los hijos en 0.
        for (const uint64_t hijo : nodo.hijos) {
            if (hijo != 0) return false;
        }
        // 3: todas las hojas a la misma profundidad.
        if (nivelHojas == -1) nivelHojas = nivel;
        return nivelHojas == nivel;
    }

    // 2: un nodo interno con n claves tiene n + 1 hijos no nulos (y n >= 1).
    if (nodo.numClaves == 0) return false;
    for (size_t j = 0; j < ORDEN_M; ++j) {
        const bool debeTenerHijo = j <= nodo.numClaves;
        if ((nodo.hijos[j] != 0) != debeTenerHijo) return false;
    }
    for (size_t j = 0; j <= nodo.numClaves; ++j) {
        const bool hayMin = j == 0 ? hayMinimo : true;
        const uint32_t min = j == 0 ? minimo : nodo.elementos[j - 1].id_usuario;
        const bool hayMax = j == nodo.numClaves ? hayMaximo : true;
        const uint32_t max = j == nodo.numClaves ? maximo : nodo.elementos[j].id_usuario;
        if (!validarSubarbol(nodo.hijos[j], nivel + 1, nivelHojas, hayMin, min, hayMax, max, claves)) return false;
    }
    return true;
}

}  // namespace tecflix

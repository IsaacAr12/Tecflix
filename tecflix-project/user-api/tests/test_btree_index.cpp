#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <random>
#include <vector>

#include "btree_index.hpp"
#include "carpeta_temporal.hpp"

using namespace tecflix;
using tecflix::usuarios::pruebas::CarpetaTemporal;

namespace {

constexpr uint64_t kTamanoCabecera = 8;

// Offset de prueba distinto para cada id, para detectar valores cruzados.
uint64_t offsetDe(uint32_t id) { return 16ULL + static_cast<uint64_t>(id) * 176ULL; }

std::vector<uint32_t> idsAscendentes(uint32_t cantidad) {
    std::vector<uint32_t> ids(cantidad);
    std::iota(ids.begin(), ids.end(), 1U);
    return ids;
}

std::vector<uint32_t> idsAleatorios(uint32_t cantidad, unsigned semilla) {
    std::vector<uint32_t> ids = idsAscendentes(cantidad);
    std::mt19937 generador(semilla);
    std::shuffle(ids.begin(), ids.end(), generador);
    return ids;
}

void insertarTodos(BTreeIndex& indice, const std::vector<uint32_t>& ids) {
    for (const uint32_t id : ids) ASSERT_TRUE(indice.insertar(id, offsetDe(id))) << "id " << id;
}

void verificarContiene(BTreeIndex& indice, uint32_t cantidad) {
    for (uint32_t id = 1; id <= cantidad; ++id) {
        const auto encontrado = indice.buscar(id);
        ASSERT_TRUE(encontrado.has_value()) << "falta el id " << id;
        ASSERT_EQ(*encontrado, offsetDe(id)) << "offset incorrecto para el id " << id;
    }
}

// Lee y escribe nodos directamente en el archivo para simular corrupción.
NodoBTree leerNodoCrudo(const std::string& archivo, uint64_t posicion) {
    NodoBTree nodo;
    std::ifstream entrada(archivo, std::ios::binary);
    entrada.seekg(static_cast<std::streamoff>(posicion));
    entrada.read(reinterpret_cast<char*>(&nodo), sizeof(nodo));
    return nodo;
}

void escribirNodoCrudo(const std::string& archivo, uint64_t posicion, const NodoBTree& nodo) {
    std::fstream salida(archivo, std::ios::in | std::ios::out | std::ios::binary);
    salida.seekp(static_cast<std::streamoff>(posicion));
    salida.write(reinterpret_cast<const char*>(&nodo), sizeof(nodo));
}

void escribirBytes(const std::string& archivo, const std::string& contenido) {
    std::ofstream salida(archivo, std::ios::binary | std::ios::trunc);
    salida.write(contenido.data(), static_cast<std::streamsize>(contenido.size()));
}

uint64_t leerRaizDeCabecera(const std::string& archivo) {
    uint64_t raiz = 0;
    std::ifstream entrada(archivo, std::ios::binary);
    entrada.read(reinterpret_cast<char*>(&raiz), sizeof(raiz));
    return raiz;
}

}  // namespace

TEST(BTreeIndexTest, ArchivoNuevoTieneCabeceraYRaizVacia) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    BTreeIndex indice(archivo);

    EXPECT_TRUE(indice.saludable());
    EXPECT_EQ(std::filesystem::file_size(archivo), kTamanoCabecera + sizeof(NodoBTree));
    EXPECT_EQ(leerRaizDeCabecera(archivo), kTamanoCabecera);  // la raíz está en el byte 8
    EXPECT_EQ(indice.contarClaves(), 0U);
    EXPECT_EQ(indice.altura(), 1);
    EXPECT_TRUE(indice.validarEstructura());
    EXPECT_FALSE(indice.buscar(1).has_value());
}

TEST(BTreeIndexTest, ArchivoVacioSeInicializa) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    escribirBytes(archivo, "");

    BTreeIndex indice(archivo);

    EXPECT_TRUE(indice.insertar(5, 99));
    EXPECT_EQ(indice.buscar(5), std::optional<uint64_t>(99));
}

TEST(BTreeIndexTest, InsertaYBuscaSinDividir) {
    CarpetaTemporal carpeta;
    BTreeIndex indice(carpeta.archivo("indice.idx"));

    EXPECT_TRUE(indice.insertar(20, 200));
    EXPECT_TRUE(indice.insertar(10, 100));
    EXPECT_TRUE(indice.insertar(30, 300));

    EXPECT_EQ(indice.buscar(10), std::optional<uint64_t>(100));
    EXPECT_EQ(indice.buscar(20), std::optional<uint64_t>(200));
    EXPECT_EQ(indice.buscar(30), std::optional<uint64_t>(300));
    EXPECT_FALSE(indice.buscar(25).has_value());
    EXPECT_FALSE(indice.buscar(0).has_value());
    EXPECT_EQ(indice.altura(), 1);
    EXPECT_EQ(indice.contarClaves(), 3U);
}

TEST(BTreeIndexTest, IdRepetidoSeRechazaSinTocarElArchivo) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    BTreeIndex indice(archivo);
    ASSERT_TRUE(indice.insertar(7, 70));
    const auto tamanoAntes = std::filesystem::file_size(archivo);

    EXPECT_FALSE(indice.insertar(7, 999));

    EXPECT_EQ(indice.buscar(7), std::optional<uint64_t>(70));  // conserva el valor original
    EXPECT_EQ(indice.contarClaves(), 1U);
    EXPECT_EQ(std::filesystem::file_size(archivo), tamanoAntes);
}

TEST(BTreeIndexTest, LaRaizSeDivideAlLlegarALaQuintaClave) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    BTreeIndex indice(archivo);
    insertarTodos(indice, {1, 2, 3, 4});
    EXPECT_EQ(indice.altura(), 1);
    EXPECT_EQ(leerRaizDeCabecera(archivo), kTamanoCabecera);

    // La raíz está llena (4 claves): al insertar la quinta se divide y crece el árbol.
    ASSERT_TRUE(indice.insertar(5, offsetDe(5)));

    EXPECT_EQ(indice.altura(), 2);
    EXPECT_TRUE(indice.validarEstructura());
    EXPECT_EQ(indice.contarClaves(), 5U);
    verificarContiene(indice, 5);
    // La cabecera se actualizó en el momento, no al cerrar.
    EXPECT_NE(leerRaizDeCabecera(archivo), kTamanoCabecera);
}

TEST(BTreeIndexTest, ValidaLaEstructuraDespuesDeCadaInsercion) {
    CarpetaTemporal carpeta;
    BTreeIndex indice(carpeta.archivo("indice.idx"));
    const auto ids = idsAleatorios(300, 7);

    uint32_t insertados = 0;
    for (const uint32_t id : ids) {
        ASSERT_TRUE(indice.insertar(id, offsetDe(id)));
        ++insertados;
        ASSERT_TRUE(indice.validarEstructura()) << "estructura inválida tras " << insertados << " inserciones";
        ASSERT_EQ(indice.contarClaves(), insertados);
    }
    verificarContiene(indice, 300);
}

TEST(BTreeIndexTest, InsertaCincoMilIdsEnOrdenAscendente) {
    CarpetaTemporal carpeta;
    BTreeIndex indice(carpeta.archivo("indice.idx"));

    insertarTodos(indice, idsAscendentes(5000));

    EXPECT_TRUE(indice.validarEstructura());
    EXPECT_EQ(indice.contarClaves(), 5000U);
    EXPECT_LE(indice.altura(), 14);  // crecimiento logarítmico
    verificarContiene(indice, 5000);
    EXPECT_FALSE(indice.buscar(5001).has_value());
    EXPECT_FALSE(indice.buscar(0).has_value());
}

TEST(BTreeIndexTest, InsertaCincoMilIdsEnOrdenDescendente) {
    CarpetaTemporal carpeta;
    BTreeIndex indice(carpeta.archivo("indice.idx"));
    auto ids = idsAscendentes(5000);
    std::reverse(ids.begin(), ids.end());

    insertarTodos(indice, ids);

    EXPECT_TRUE(indice.validarEstructura());
    EXPECT_EQ(indice.contarClaves(), 5000U);
    EXPECT_LE(indice.altura(), 14);
    verificarContiene(indice, 5000);
}

TEST(BTreeIndexTest, InsertaCincoMilIdsEnOrdenAleatorio) {
    CarpetaTemporal carpeta;
    BTreeIndex indice(carpeta.archivo("indice.idx"));

    insertarTodos(indice, idsAleatorios(5000, 20260));

    EXPECT_TRUE(indice.validarEstructura());
    EXPECT_EQ(indice.contarClaves(), 5000U);
    EXPECT_LE(indice.altura(), 14);
    verificarContiene(indice, 5000);
    for (uint32_t ausente : {0U, 5001U, 100000U, 4294967295U}) EXPECT_FALSE(indice.buscar(ausente).has_value());
}

TEST(BTreeIndexTest, SoportaElIdMaximoDeUint32) {
    CarpetaTemporal carpeta;
    BTreeIndex indice(carpeta.archivo("indice.idx"));
    ASSERT_TRUE(indice.insertar(4294967295U, 1234));
    ASSERT_TRUE(indice.insertar(1, 5678));

    EXPECT_EQ(indice.buscar(4294967295U), std::optional<uint64_t>(1234));
    EXPECT_EQ(indice.buscar(1), std::optional<uint64_t>(5678));
}

TEST(BTreeIndexTest, ConservaLosDatosAlCerrarYReabrir) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, idsAleatorios(2000, 1));
    }

    {
        BTreeIndex reabierto(archivo);
        EXPECT_TRUE(reabierto.validarEstructura());
        EXPECT_EQ(reabierto.contarClaves(), 2000U);
        verificarContiene(reabierto, 2000);
        // Se puede seguir insertando después de reabrir.
        for (uint32_t id = 2001; id <= 2500; ++id) ASSERT_TRUE(reabierto.insertar(id, offsetDe(id)));
    }

    BTreeIndex tercera(archivo);
    EXPECT_TRUE(tercera.validarEstructura());
    EXPECT_EQ(tercera.contarClaves(), 2500U);
    verificarContiene(tercera, 2500);
}

TEST(BTreeIndexTest, NoSobrescribeNodosAlDividir) {
    // Cada división agrega el nodo al final: el archivo siempre es múltiplo del tamaño del nodo
    // más la cabecera, y crece sin pisar páginas anteriores.
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    BTreeIndex indice(archivo);
    insertarTodos(indice, idsAleatorios(1000, 3));

    const auto tamano = std::filesystem::file_size(archivo);
    EXPECT_EQ((tamano - kTamanoCabecera) % sizeof(NodoBTree), 0U);
    EXPECT_GT(tamano, kTamanoCabecera + sizeof(NodoBTree) * 100);
}

TEST(BTreeIndexTest, ArchivoTruncadoSeRechaza) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    escribirBytes(archivo, "1234567890");  // 10 bytes: no alcanza ni para la cabecera y un nodo

    EXPECT_THROW(BTreeIndex indice(archivo), ErrorAlmacenamiento);
}

TEST(BTreeIndexTest, TamanoQueNoEsMultiploDelNodoSeRechaza) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, {1, 2, 3});
    }
    std::filesystem::resize_file(archivo, std::filesystem::file_size(archivo) - 5);

    EXPECT_THROW(BTreeIndex indice(archivo), ErrorAlmacenamiento);
}

TEST(BTreeIndexTest, CabeceraConRaizInvalidaSeRechaza) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, {1, 2, 3});
    }
    for (const uint64_t raizMala : {uint64_t{0}, uint64_t{3}, uint64_t{9}, uint64_t{1000000}}) {
        std::fstream cabecera(archivo, std::ios::in | std::ios::out | std::ios::binary);
        cabecera.write(reinterpret_cast<const char*>(&raizMala), sizeof(raizMala));
        cabecera.close();
        EXPECT_THROW(BTreeIndex indice(archivo), ErrorAlmacenamiento) << "raíz " << raizMala;
    }
}

TEST(BTreeIndexTest, NodoConDemasiadasClavesSeDetecta) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, {1, 2, 3});
    }
    NodoBTree nodo = leerNodoCrudo(archivo, kTamanoCabecera);
    nodo.numClaves = 99;
    escribirNodoCrudo(archivo, kTamanoCabecera, nodo);

    BTreeIndex indice(archivo);
    EXPECT_THROW(indice.buscar(1), ErrorAlmacenamiento);
}

TEST(BTreeIndexTest, ValidarEstructuraDetectaClavesDesordenadas) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, {10, 20, 30});
    }
    NodoBTree nodo = leerNodoCrudo(archivo, kTamanoCabecera);
    std::swap(nodo.elementos[0], nodo.elementos[2]);  // 30, 20, 10
    escribirNodoCrudo(archivo, kTamanoCabecera, nodo);

    BTreeIndex indice(archivo);
    EXPECT_FALSE(indice.validarEstructura());
}

TEST(BTreeIndexTest, ValidarEstructuraDetectaClaveFueraDelRangoDelPadre) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, {1, 2, 3, 4, 5});
    }
    const uint64_t posicionRaiz = leerRaizDeCabecera(archivo);
    NodoBTree raiz = leerNodoCrudo(archivo, posicionRaiz);
    ASSERT_EQ(raiz.numClaves, 1U);
    // Se sube la clave de la raíz por debajo de las del hijo izquierdo.
    raiz.elementos[0].id_usuario = 1;
    escribirNodoCrudo(archivo, posicionRaiz, raiz);

    BTreeIndex indice(archivo);
    EXPECT_FALSE(indice.validarEstructura());
}

TEST(BTreeIndexTest, ValidarEstructuraDetectaNodoInternoSinClaves) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, {1, 2, 3, 4, 5});
    }
    const uint64_t posicionRaiz = leerRaizDeCabecera(archivo);
    NodoBTree raiz = leerNodoCrudo(archivo, posicionRaiz);
    raiz.numClaves = 0;
    escribirNodoCrudo(archivo, posicionRaiz, raiz);

    BTreeIndex indice(archivo);
    EXPECT_FALSE(indice.validarEstructura());
}

TEST(BTreeIndexTest, ValidarEstructuraDetectaHojasAProfundidadesDistintas) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, idsAscendentes(40));
    }
    // Se hace que el segundo hijo de la raíz apunte al mismo nodo que su primer hijo, pero
    // se acorta el primer hijo para que sea una hoja: queda una hoja a otra profundidad.
    const uint64_t posicionRaiz = leerRaizDeCabecera(archivo);
    NodoBTree raiz = leerNodoCrudo(archivo, posicionRaiz);
    ASSERT_NE(raiz.hijos[0], 0U);
    NodoBTree primerHijo = leerNodoCrudo(archivo, raiz.hijos[0]);
    ASSERT_NE(primerHijo.hijos[0], 0U) << "con 40 ids la raíz debe tener hijos internos";
    primerHijo.hijos.fill(0);
    escribirNodoCrudo(archivo, raiz.hijos[0], primerHijo);

    BTreeIndex indice(archivo);
    EXPECT_FALSE(indice.validarEstructura());
}

TEST(BTreeIndexTest, ValidarEstructuraDetectaHojaConHijos) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, {1, 2, 3});
    }
    NodoBTree nodo = leerNodoCrudo(archivo, kTamanoCabecera);
    nodo.hijos[3] = 0;     // sigue siendo hoja por hijos[0] == 0...
    nodo.hijos[2] = 8;     // ...pero con un hijo suelto
    escribirNodoCrudo(archivo, kTamanoCabecera, nodo);

    BTreeIndex indice(archivo);
    EXPECT_FALSE(indice.validarEstructura());
}

TEST(BTreeIndexTest, ValidarEstructuraDetectaHijosFaltantesEnNodoInterno) {
    CarpetaTemporal carpeta;
    const std::string archivo = carpeta.archivo("indice.idx");
    {
        BTreeIndex indice(archivo);
        insertarTodos(indice, {1, 2, 3, 4, 5});
    }
    const uint64_t posicionRaiz = leerRaizDeCabecera(archivo);
    NodoBTree raiz = leerNodoCrudo(archivo, posicionRaiz);
    raiz.hijos[1] = 0;  // la raíz tiene 1 clave y necesita 2 hijos
    escribirNodoCrudo(archivo, posicionRaiz, raiz);

    BTreeIndex indice(archivo);
    EXPECT_FALSE(indice.validarEstructura());
}

// ---------------------------------------------------------------------------
// Optimización O3 (SPEC 22.3): caché LRU de nodos. Se repiten las pruebas del árbol con la
// caché activa (incluida una caché diminuta, que expulsa nodos todo el tiempo) y se exige
// que el archivo resultante sea idéntico byte a byte al de la V1.0.
// ---------------------------------------------------------------------------

namespace {

std::string contenidoDe(const std::string& archivo) {
    std::ifstream entrada(archivo, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(entrada), std::istreambuf_iterator<char>());
}

}  // namespace

class BTreeIndexConCache : public ::testing::TestWithParam<size_t> {};

TEST_P(BTreeIndexConCache, MismaEstructuraYResultadosQueSinCache) {
    CarpetaTemporal carpeta;
    const std::string sinCache = carpeta.archivo("sin_cache.idx");
    const std::string conCache = carpeta.archivo("con_cache.idx");
    const std::vector<uint32_t> ids = idsAleatorios(3000, 2103);
    {
        BTreeIndex v1(sinCache);
        BTreeIndex v2(conCache, GetParam());
        insertarTodos(v1, ids);
        insertarTodos(v2, ids);
        EXPECT_FALSE(v2.insertar(ids.front(), 1));  // repetido, igual que en la V1.0
        EXPECT_TRUE(v2.validarEstructura());
        EXPECT_EQ(v2.contarClaves(), 3000u);
        EXPECT_EQ(v2.altura(), v1.altura());
        verificarContiene(v2, 3000);
        EXPECT_FALSE(v2.buscar(3001).has_value());
        EXPECT_LE(v2.nodosEnCache(), GetParam());
    }
    EXPECT_EQ(contenidoDe(conCache), contenidoDe(sinCache));

    // Al reabrir (caché vacía) los datos siguen ahí.
    BTreeIndex reabierto(conCache, GetParam());
    verificarContiene(reabierto, 3000);
}

INSTANTIATE_TEST_SUITE_P(Capacidades, BTreeIndexConCache, ::testing::Values(size_t{1}, size_t{4}, size_t{256}));

TEST(BTreeIndexCache, UnaBusquedaRepetidaNoLeeElDisco) {
    CarpetaTemporal carpeta;
    BTreeIndex indice(carpeta.archivo("indice.idx"), 256);
    insertarTodos(indice, idsAscendentes(500));
    ASSERT_GE(indice.altura(), 3);

    BTreeIndex reabierto(carpeta.archivo("indice.idx"), 256);
    reabierto.buscar(250);
    const uint64_t lecturas = reabierto.lecturasDesdeDisco();
    EXPECT_GE(lecturas, 3u);  // la primera vez baja por el disco desde la raíz
    reabierto.buscar(250);
    reabierto.buscar(251);  // camino casi igual: la raíz y los niveles altos ya están en memoria
    EXPECT_LE(reabierto.lecturasDesdeDisco(), lecturas + 1);

    // Sin caché, cada búsqueda vuelve a leer todo el camino (comportamiento de la V1.0).
    BTreeIndex sinCache(carpeta.archivo("indice.idx"));
    sinCache.buscar(250);
    const uint64_t primera = sinCache.lecturasDesdeDisco();
    sinCache.buscar(250);
    EXPECT_EQ(sinCache.lecturasDesdeDisco(), 2 * primera);
    EXPECT_EQ(sinCache.nodosEnCache(), 0u);
}

TEST(BTreeIndexCache, LaCacheSeLlenaHastaSuCapacidad) {
    CarpetaTemporal carpeta;
    BTreeIndex indice(carpeta.archivo("indice.idx"), 3);
    insertarTodos(indice, idsAscendentes(200));
    EXPECT_EQ(indice.nodosEnCache(), 3u);
    verificarContiene(indice, 200);
}

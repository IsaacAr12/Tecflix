// Pruebas de TablaOperaciones (SPEC 17.6): acierto, vencimiento con reloj inyectado, límite de
// entradas y exportar/importar para la instantánea.
#include <gtest/gtest.h>

#include <thread>
#include <vector>

#include "almacen_liderazgo_memoria.hpp"
#include "tabla_operaciones.hpp"

using namespace tecflix::usuarios;
using namespace tecflix::usuarios::pruebas;
using nlohmann::json;

namespace {

TablaOperaciones tablaCon(RelojManual& reloj, size_t maximo = 100000) {
    TablaOperaciones::Opciones opciones;
    opciones.reloj = reloj.funcion();
    opciones.maximo = maximo;
    return TablaOperaciones(opciones);
}

}  // namespace

TEST(TablaOperaciones, GuardaYDevuelveLaMismaRespuesta) {
    RelojManual reloj;
    TablaOperaciones tabla = tablaCon(reloj);
    EXPECT_FALSE(tabla.buscar("op-1").has_value());
    tabla.guardar("op-1", {{"usado_bytes", 10}});
    ASSERT_TRUE(tabla.buscar("op-1").has_value());
    EXPECT_EQ((*tabla.buscar("op-1"))["usado_bytes"], 10);
    EXPECT_EQ(tabla.tamano(), 1u);
}

TEST(TablaOperaciones, IgnoraIdsVacios) {
    TablaOperaciones tabla;
    tabla.guardar("", {{"x", 1}});
    EXPECT_EQ(tabla.tamano(), 0u);
}

TEST(TablaOperaciones, LasEntradasVencenALosDiezMinutos) {
    RelojManual reloj;
    TablaOperaciones tabla = tablaCon(reloj);
    tabla.guardar("vieja", {{"n", 1}});
    reloj.avanzar(std::chrono::minutes(9));
    tabla.guardar("nueva", {{"n", 2}});
    EXPECT_TRUE(tabla.buscar("vieja").has_value());

    reloj.avanzar(std::chrono::minutes(1));
    EXPECT_FALSE(tabla.buscar("vieja").has_value());
    EXPECT_TRUE(tabla.buscar("nueva").has_value());

    reloj.avanzar(std::chrono::minutes(9));
    EXPECT_EQ(tabla.tamano(), 0u);
}

TEST(TablaOperaciones, GuardarDeNuevoConservaElVencimientoOriginal) {
    RelojManual reloj;
    TablaOperaciones tabla = tablaCon(reloj);
    tabla.guardar("op", {{"n", 1}});
    reloj.avanzar(std::chrono::minutes(5));
    tabla.guardar("op", {{"n", 2}});
    EXPECT_EQ((*tabla.buscar("op"))["n"], 2);
    reloj.avanzar(std::chrono::minutes(5));
    EXPECT_FALSE(tabla.buscar("op").has_value());
}

TEST(TablaOperaciones, AlLlenarseExpulsaLaMasAntigua) {
    RelojManual reloj;
    TablaOperaciones tabla = tablaCon(reloj, 3);
    for (int i = 1; i <= 4; ++i) tabla.guardar("op-" + std::to_string(i), {{"n", i}});
    EXPECT_EQ(tabla.tamano(), 3u);
    EXPECT_FALSE(tabla.buscar("op-1").has_value());
    EXPECT_TRUE(tabla.buscar("op-4").has_value());
}

TEST(TablaOperaciones, ExportaEImportaParaLaInstantanea) {
    RelojManual reloj;
    TablaOperaciones origen = tablaCon(reloj);
    origen.guardar("a", {{"n", 1}});
    origen.guardar("b", {{"n", 2}});
    const json exportada = origen.exportar();
    EXPECT_EQ(exportada.size(), 2u);

    TablaOperaciones destino = tablaCon(reloj);
    destino.guardar("se-borra", {{"n", 0}});
    destino.importar(exportada);
    EXPECT_EQ(destino.tamano(), 2u);
    EXPECT_FALSE(destino.buscar("se-borra").has_value());
    EXPECT_EQ((*destino.buscar("b"))["n"], 2);

    // Lo importado vence a los 10 minutos desde la importación.
    reloj.avanzar(std::chrono::minutes(10));
    EXPECT_EQ(destino.tamano(), 0u);

    destino.importar(json::array());  // algo que no es un objeto deja la tabla vacía
    EXPECT_EQ(destino.tamano(), 0u);
}

TEST(TablaOperaciones, EsSeguraEntreHilos) {
    TablaOperaciones tabla;
    std::vector<std::thread> hilos;
    for (int h = 0; h < 8; ++h) {
        hilos.emplace_back([&tabla, h] {
            for (int i = 0; i < 200; ++i) {
                const std::string id = "h" + std::to_string(h) + "-" + std::to_string(i);
                tabla.guardar(id, {{"i", i}});
                EXPECT_TRUE(tabla.buscar(id).has_value());
            }
        });
    }
    for (auto& hilo : hilos) hilo.join();
    EXPECT_EQ(tabla.tamano(), 1600u);
}

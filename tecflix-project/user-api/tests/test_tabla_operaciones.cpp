#include <gtest/gtest.h>

#include "tabla_operaciones.hpp"

using namespace tecflix::usuarios;
using nlohmann::json;

namespace {

struct Reloj {
    int64_t ahora = 1000;
    TablaOperaciones::Reloj funcion() {
        return [this] { return ahora; };
    }
};

}  // namespace

TEST(TablaOperaciones, GuardaYDevuelveLaMismaRespuesta) {
    Reloj reloj;
    TablaOperaciones tabla(reloj.funcion());
    EXPECT_FALSE(tabla.buscar("op-1"));
    tabla.guardar("op-1", json{{"usado_bytes", 10}});
    ASSERT_TRUE(tabla.buscar("op-1"));
    EXPECT_EQ((*tabla.buscar("op-1"))["usado_bytes"], 10);
    EXPECT_EQ(tabla.tamano(), 1u);
}

TEST(TablaOperaciones, IgnoraIdsVacios) {
    TablaOperaciones tabla;
    tabla.guardar("", json{{"x", 1}});
    EXPECT_EQ(tabla.tamano(), 0u);
}

TEST(TablaOperaciones, LasEntradasVencenALosDiezMinutos) {
    Reloj reloj;
    TablaOperaciones tabla(reloj.funcion());
    tabla.guardar("vieja", json(1));
    reloj.ahora += 300;
    tabla.guardar("nueva", json(2));
    reloj.ahora += 299;  // la vieja tiene 599 s
    EXPECT_TRUE(tabla.buscar("vieja"));
    reloj.ahora += 1;  // 600 s
    EXPECT_FALSE(tabla.buscar("vieja"));
    EXPECT_TRUE(tabla.buscar("nueva"));
    reloj.ahora += 300;
    EXPECT_FALSE(tabla.buscar("nueva"));
    EXPECT_EQ(tabla.tamano(), 0u);
}

TEST(TablaOperaciones, AlLlenarseDescartaLaMasVieja) {
    Reloj reloj;
    TablaOperaciones tabla(reloj.funcion(), 600, 3);
    tabla.guardar("a", json(1));
    tabla.guardar("b", json(2));
    tabla.guardar("c", json(3));
    tabla.guardar("a", json(10));  // reemplazar no agrega una entrada
    EXPECT_EQ(tabla.tamano(), 3u);
    tabla.guardar("d", json(4));
    EXPECT_EQ(tabla.tamano(), 3u);
    EXPECT_FALSE(tabla.buscar("a"));
    EXPECT_TRUE(tabla.buscar("d"));
}

TEST(TablaOperaciones, ExportaEImportaConElMomentoOriginal) {
    Reloj reloj;
    TablaOperaciones origen(reloj.funcion());
    origen.guardar("a", json{{"usado_bytes", 1}});
    reloj.ahora += 100;
    origen.guardar("b", json{{"usado_bytes", 2}});
    const json exportado = origen.exportar();
    ASSERT_EQ(exportado.size(), 2u);
    EXPECT_EQ(exportado[0][0], "a");

    TablaOperaciones destino(reloj.funcion());
    destino.guardar("se-borra", json(0));
    destino.importar(exportado);
    EXPECT_FALSE(destino.buscar("se-borra"));
    EXPECT_EQ((*destino.buscar("b"))["usado_bytes"], 2);
    // "a" se guardó 100 s antes: vence 100 s antes que "b".
    reloj.ahora += 500;
    EXPECT_FALSE(destino.buscar("a"));
    EXPECT_TRUE(destino.buscar("b"));
}

TEST(TablaOperaciones, ImportarIgnoraElementosMalFormados) {
    Reloj reloj;
    TablaOperaciones tabla(reloj.funcion());
    tabla.importar(json::array({json::array({"ok", 1, 1000}), json("texto"), json::array({1, 2, 3}),
                                json::array({"sin-momento", 1, "x"}), json::array({"corto", 1})}));
    EXPECT_EQ(tabla.tamano(), 1u);
    tabla.importar(json::object());
    EXPECT_EQ(tabla.tamano(), 0u);
}

TEST(TablaOperaciones, RelojDelSistema) { EXPECT_GT(TablaOperaciones::relojDelSistema(), 1700000000); }

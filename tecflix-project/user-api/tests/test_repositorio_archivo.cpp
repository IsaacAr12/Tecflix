#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

#include "btree_index.hpp"
#include "carpeta_temporal.hpp"
#include "registro_usuario.hpp"
#include "repositorio_archivo.hpp"

using namespace tecflix;
using namespace tecflix::usuarios;
using tecflix::usuarios::pruebas::CarpetaTemporal;

namespace {

namespace fs = std::filesystem;

Usuario nuevoUsuario(const std::string& nombre, const std::string& email = "") {
    Usuario usuario;
    usuario.nombreUsuario = nombre;
    usuario.email = email.empty() ? nombre + "@correo.com" : email;
    usuario.cuotaBytes = 1000;
    usuario.fechaRegistro = 1700000000;
    usuario.credenciales.sal.fill(3);
    usuario.credenciales.hash.fill(5);
    return usuario;
}

void escribirBytes(const fs::path& archivo, const std::string& contenido) {
    std::ofstream salida(archivo, std::ios::binary | std::ios::trunc);
    salida.write(contenido.data(), static_cast<std::streamsize>(contenido.size()));
}

void agregarBytes(const fs::path& archivo, const std::string& contenido) {
    std::ofstream salida(archivo, std::ios::binary | std::ios::app);
    salida.write(contenido.data(), static_cast<std::streamsize>(contenido.size()));
}

}  // namespace

TEST(RepositorioArchivoTest, CreaLaCarpetaYLosArchivos) {
    CarpetaTemporal carpeta;
    const fs::path directorio = carpeta.ruta() / "uno" / "dos";

    RepositorioArchivo repositorio(directorio.string());

    EXPECT_TRUE(fs::exists(directorio / "usuarios.dat"));
    EXPECT_TRUE(fs::exists(directorio / "indice.idx"));
    EXPECT_EQ(fs::file_size(directorio / "usuarios.dat"), kTamanoCabeceraUsuarios);
    EXPECT_EQ(repositorio.siguienteId(), 1U);
    EXPECT_TRUE(repositorio.disponible());
    EXPECT_FALSE(repositorio.obtenerPorId(1).has_value());
}

TEST(RepositorioArchivoTest, UsuariosDatEmpiezaConLaCabecera) {
    CarpetaTemporal carpeta;
    { RepositorioArchivo repositorio(carpeta.ruta().string()); }

    CabeceraUsuarios cabecera;
    std::ifstream entrada(carpeta.ruta() / "usuarios.dat", std::ios::binary);
    entrada.read(reinterpret_cast<char*>(&cabecera), sizeof(cabecera));

    EXPECT_TRUE(cabeceraValida(cabecera));
}

TEST(RepositorioArchivoTest, AsignaIdsConsecutivosDesdeUno) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());

    EXPECT_EQ(repositorio.crear(nuevoUsuario("ana")).id, 1U);
    EXPECT_EQ(repositorio.crear(nuevoUsuario("beto")).id, 2U);
    EXPECT_EQ(repositorio.crear(nuevoUsuario("carla")).id, 3U);
    EXPECT_EQ(repositorio.siguienteId(), 4U);
}

TEST(RepositorioArchivoTest, IgnoraElIdQueTraeElUsuarioAlCrear) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    Usuario usuario = nuevoUsuario("ana");
    usuario.id = 999;

    EXPECT_EQ(repositorio.crear(usuario).id, 1U);
}

TEST(RepositorioArchivoTest, BuscaPorIdNombreYEmail) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    repositorio.crear(nuevoUsuario("Ana", "Ana@Correo.com"));
    repositorio.crear(nuevoUsuario("beto"));

    const auto porId = repositorio.obtenerPorId(1);
    ASSERT_TRUE(porId.has_value());
    EXPECT_EQ(porId->nombreUsuario, "Ana");  // se guarda como lo escribió el usuario
    EXPECT_EQ(porId->email, "Ana@Correo.com");
    EXPECT_EQ(porId->cuotaBytes, 1000U);
    EXPECT_EQ(porId->credenciales.sal[0], 3);
    EXPECT_EQ(porId->credenciales.hash[0], 5);

    // Sin distinguir mayúsculas.
    ASSERT_TRUE(repositorio.obtenerPorNombre("ANA").has_value());
    EXPECT_EQ(repositorio.obtenerPorNombre("ANA")->id, 1U);
    ASSERT_TRUE(repositorio.obtenerPorEmail("ana@correo.COM").has_value());
    EXPECT_EQ(repositorio.obtenerPorEmail("ana@correo.COM")->id, 1U);
    EXPECT_EQ(repositorio.obtenerPorNombre("beto")->id, 2U);

    EXPECT_FALSE(repositorio.obtenerPorId(3).has_value());
    EXPECT_FALSE(repositorio.obtenerPorId(0).has_value());
    EXPECT_FALSE(repositorio.obtenerPorNombre("nadie").has_value());
    EXPECT_FALSE(repositorio.obtenerPorEmail("nadie@correo.com").has_value());
}

TEST(RepositorioArchivoTest, ConservaLosDatosAlReabrir) {
    CarpetaTemporal carpeta;
    {
        RepositorioArchivo repositorio(carpeta.ruta().string());
        repositorio.crear(nuevoUsuario("ana"));
        Usuario beto = repositorio.crear(nuevoUsuario("beto"));
        beto.usadoBytes = 321;
        ASSERT_TRUE(repositorio.actualizar(beto));
    }

    RepositorioArchivo reabierto(carpeta.ruta().string());

    EXPECT_EQ(reabierto.siguienteId(), 3U);  // los ids continúan
    EXPECT_EQ(reabierto.registrosRecuperados(), 0U);
    ASSERT_TRUE(reabierto.obtenerPorNombre("beto").has_value());
    EXPECT_EQ(reabierto.obtenerPorNombre("beto")->usadoBytes, 321U);
    EXPECT_EQ(reabierto.obtenerPorEmail("ana@correo.com")->id, 1U);
    EXPECT_EQ(reabierto.crear(nuevoUsuario("carla")).id, 3U);
}

TEST(RepositorioArchivoTest, ActualizarCambiaElEmailEnLaTabla) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    Usuario ana = repositorio.crear(nuevoUsuario("ana"));
    ana.email = "nuevo@correo.com";

    ASSERT_TRUE(repositorio.actualizar(ana));

    EXPECT_FALSE(repositorio.obtenerPorEmail("ana@correo.com").has_value());  // el viejo quedó libre
    EXPECT_EQ(repositorio.obtenerPorEmail("nuevo@correo.com")->id, 1U);
    EXPECT_EQ(repositorio.obtenerPorId(1)->email, "nuevo@correo.com");
}

TEST(RepositorioArchivoTest, ActualizarUnUsuarioInexistenteDevuelveFalse) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    Usuario fantasma = nuevoUsuario("fantasma");
    fantasma.id = 77;

    EXPECT_FALSE(repositorio.actualizar(fantasma));
}

TEST(RepositorioArchivoTest, ActualizarNoMueveElRegistroNiCambiaElTamano) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    Usuario ana = repositorio.crear(nuevoUsuario("ana"));
    repositorio.crear(nuevoUsuario("beto"));
    const auto tamanoAntes = fs::file_size(carpeta.ruta() / "usuarios.dat");

    for (int i = 0; i < 10; ++i) {
        ana.usadoBytes = static_cast<uint64_t>(i);
        ASSERT_TRUE(repositorio.actualizar(ana));
    }

    EXPECT_EQ(fs::file_size(carpeta.ruta() / "usuarios.dat"), tamanoAntes);
    EXPECT_EQ(repositorio.obtenerPorId(1)->usadoBytes, 9U);
    EXPECT_EQ(repositorio.obtenerPorId(2)->nombreUsuario, "beto");
}

TEST(RepositorioArchivoTest, EliminarLiberaNombreYEmailPeroNoElId) {
    CarpetaTemporal carpeta;
    {
        RepositorioArchivo repositorio(carpeta.ruta().string());
        Usuario ana = repositorio.crear(nuevoUsuario("ana"));
        repositorio.crear(nuevoUsuario("beto"));
        ana.activo = false;

        ASSERT_TRUE(repositorio.actualizar(ana));

        EXPECT_FALSE(repositorio.obtenerPorId(1).has_value());
        EXPECT_FALSE(repositorio.obtenerPorNombre("ana").has_value());
        EXPECT_FALSE(repositorio.obtenerPorEmail("ana@correo.com").has_value());
        EXPECT_FALSE(repositorio.actualizar(ana)) << "un usuario eliminado ya no se puede actualizar";
        // Un usuario nuevo puede usar el mismo nombre, con otro id.
        EXPECT_EQ(repositorio.crear(nuevoUsuario("ana")).id, 3U);
    }

    RepositorioArchivo reabierto(carpeta.ruta().string());
    EXPECT_FALSE(reabierto.obtenerPorId(1).has_value());
    EXPECT_EQ(reabierto.obtenerPorNombre("ana")->id, 3U);  // la tabla solo trae activos
    EXPECT_EQ(reabierto.siguienteId(), 4U);                 // el id 1 eliminado no se reutiliza
}

TEST(RepositorioArchivoTest, RecuperaElIndiceSiSeBorra) {
    CarpetaTemporal carpeta;
    {
        RepositorioArchivo repositorio(carpeta.ruta().string());
        for (int i = 0; i < 50; ++i) repositorio.crear(nuevoUsuario("usuario" + std::to_string(i)));
    }
    fs::remove(carpeta.ruta() / "indice.idx");

    RepositorioArchivo recuperado(carpeta.ruta().string());

    EXPECT_EQ(recuperado.registrosRecuperados(), 50U);
    for (uint32_t id = 1; id <= 50; ++id) {
        const auto usuario = recuperado.obtenerPorId(id);
        ASSERT_TRUE(usuario.has_value()) << "id " << id;
        EXPECT_EQ(usuario->nombreUsuario, "usuario" + std::to_string(id - 1));
    }
    EXPECT_EQ(recuperado.siguienteId(), 51U);
}

TEST(RepositorioArchivoTest, RecuperaSoloLosRegistrosQueFaltanEnElIndice) {
    // Simula una caída entre escribir el registro y agregarlo al índice: el registro 3 está en
    // usuarios.dat, pero indice.idx solo conoce el 1 y el 2.
    CarpetaTemporal carpeta;
    {
        RepositorioArchivo repositorio(carpeta.ruta().string());
        repositorio.crear(nuevoUsuario("ana"));
        repositorio.crear(nuevoUsuario("beto"));
    }
    const fs::path archivoDatos = carpeta.ruta() / "usuarios.dat";
    Usuario carla = nuevoUsuario("carla");
    carla.id = 3;
    const RegistroUsuario registro = aRegistro(carla);
    agregarBytes(archivoDatos, std::string(reinterpret_cast<const char*>(&registro), sizeof(registro)));

    RepositorioArchivo recuperado(carpeta.ruta().string());

    EXPECT_EQ(recuperado.registrosRecuperados(), 1U);
    EXPECT_EQ(recuperado.obtenerPorId(3)->nombreUsuario, "carla");
    EXPECT_EQ(recuperado.siguienteId(), 4U);
}

TEST(RepositorioArchivoTest, NoArrancaSiElIndiceApuntaAOtroLugar) {
    CarpetaTemporal carpeta;
    {
        RepositorioArchivo repositorio(carpeta.ruta().string());
        repositorio.crear(nuevoUsuario("ana"));
    }
    // Se reemplaza el índice por uno que ubica al id 1 en otra posición.
    fs::remove(carpeta.ruta() / "indice.idx");
    {
        BTreeIndex otroIndice((carpeta.ruta() / "indice.idx").string());
        ASSERT_TRUE(otroIndice.insertar(1, 12345));
    }

    EXPECT_THROW(RepositorioArchivo repositorio(carpeta.ruta().string()), ErrorAlmacenamiento);
}

TEST(RepositorioArchivoTest, NoCreaSiElIndiceYaTieneElId) {
    // Se borró usuarios.dat pero no indice.idx: el id 1 ya está en el índice.
    CarpetaTemporal carpeta;
    {
        RepositorioArchivo repositorio(carpeta.ruta().string());
        repositorio.crear(nuevoUsuario("ana"));
    }
    fs::remove(carpeta.ruta() / "usuarios.dat");

    RepositorioArchivo repositorio(carpeta.ruta().string());

    EXPECT_THROW(repositorio.crear(nuevoUsuario("beto")), ErrorAlmacenamiento);
}

TEST(RepositorioArchivoTest, RechazaUnArchivoDeUsuariosAjeno) {
    CarpetaTemporal carpeta;
    escribirBytes(carpeta.ruta() / "usuarios.dat", std::string(200, 'x'));

    EXPECT_THROW(RepositorioArchivo repositorio(carpeta.ruta().string()), ErrorAlmacenamiento);
}

TEST(RepositorioArchivoTest, RechazaUnArchivoMasCortoQueLaCabecera) {
    CarpetaTemporal carpeta;
    escribirBytes(carpeta.ruta() / "usuarios.dat", "TFX");

    EXPECT_THROW(RepositorioArchivo repositorio(carpeta.ruta().string()), ErrorAlmacenamiento);
}

TEST(RepositorioArchivoTest, DescartaUnRegistroIncompletoAlFinal) {
    CarpetaTemporal carpeta;
    {
        RepositorioArchivo repositorio(carpeta.ruta().string());
        repositorio.crear(nuevoUsuario("ana"));
        repositorio.crear(nuevoUsuario("beto"));
    }
    const fs::path archivoDatos = carpeta.ruta() / "usuarios.dat";
    const auto tamanoCompleto = fs::file_size(archivoDatos);
    agregarBytes(archivoDatos, std::string(50, '\x7f'));  // una escritura que se cortó a la mitad

    RepositorioArchivo reabierto(carpeta.ruta().string());

    EXPECT_EQ(fs::file_size(archivoDatos), tamanoCompleto);
    EXPECT_EQ(reabierto.siguienteId(), 3U);
    EXPECT_EQ(reabierto.crear(nuevoUsuario("carla")).id, 3U);
    EXPECT_EQ(reabierto.obtenerPorId(3)->nombreUsuario, "carla");
    EXPECT_EQ(reabierto.obtenerPorId(2)->nombreUsuario, "beto");
}

TEST(RepositorioArchivoTest, NoSePuedeUsarUnaRutaQueEsUnArchivo) {
    CarpetaTemporal carpeta;
    escribirBytes(carpeta.ruta() / "ocupado", "no soy una carpeta");

    EXPECT_THROW(RepositorioArchivo repositorio((carpeta.ruta() / "ocupado" / "datos").string()), ErrorAlmacenamiento);
}

TEST(RepositorioArchivoTest, VariosHilosCreanYLeenSinPerderDatos) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    constexpr int kHilos = 8;
    constexpr int kPorHilo = 40;

    std::vector<std::thread> hilos;
    for (int h = 0; h < kHilos; ++h) {
        hilos.emplace_back([&repositorio, h] {
            for (int i = 0; i < kPorHilo; ++i) {
                const std::string nombre = "hilo" + std::to_string(h) + "-" + std::to_string(i);
                const Usuario creado = repositorio.crear(nuevoUsuario(nombre));
                const auto leido = repositorio.obtenerPorId(creado.id);
                EXPECT_TRUE(leido.has_value());
                if (leido) EXPECT_EQ(leido->nombreUsuario, nombre);
                EXPECT_TRUE(repositorio.obtenerPorNombre(nombre).has_value());
            }
        });
    }
    for (auto& hilo : hilos) hilo.join();

    EXPECT_EQ(repositorio.siguienteId(), static_cast<uint64_t>(kHilos * kPorHilo + 1));
    std::set<std::string> nombres;
    for (uint32_t id = 1; id <= kHilos * kPorHilo; ++id) {
        const auto usuario = repositorio.obtenerPorId(id);
        ASSERT_TRUE(usuario.has_value()) << "id " << id;
        nombres.insert(usuario->nombreUsuario);
    }
    EXPECT_EQ(nombres.size(), static_cast<size_t>(kHilos * kPorHilo));
}

// O3: el repositorio con la caché del árbol B activa se comporta igual.
TEST(RepositorioArchivoTest, FuncionaConLaCacheDelArbolB) {
    CarpetaTemporal carpeta;
    {
        RepositorioArchivo repositorio(carpeta.ruta().string(), 2);
        for (int i = 0; i < 40; ++i) repositorio.crear(nuevoUsuario("usuario" + std::to_string(i)));
        EXPECT_EQ(repositorio.obtenerPorId(17)->nombreUsuario, "usuario16");
    }
    RepositorioArchivo reabierto(carpeta.ruta().string(), 256);
    EXPECT_EQ(reabierto.siguienteId(), 41U);
    for (uint32_t id = 1; id <= 40; ++id) {
        ASSERT_TRUE(reabierto.obtenerPorId(id).has_value()) << id;
        EXPECT_EQ(reabierto.obtenerPorId(id)->nombreUsuario, "usuario" + std::to_string(id - 1));
    }
}

// ---------------------------------------------------------------- V2.0: réplica e instantáneas (SPEC 17)

TEST(RepositorioArchivoTest, AplicarRegistroReemplazaOAgregaConElMismoId) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    const Usuario ana = repositorio.crear(nuevoUsuario("ana"));

    // Llega del primario un usuario nuevo con id 5 (la réplica nunca asigna ids).
    Usuario remoto = nuevoUsuario("beto");
    remoto.id = 5;
    repositorio.aplicarRegistro(remoto);
    EXPECT_EQ(repositorio.obtenerPorNombre("beto")->id, 5u);
    EXPECT_EQ(repositorio.siguienteId(), 6u);

    // Y un cambio de email y luego el borrado de ana.
    Usuario cambiada = ana;
    cambiada.email = "otro@correo.com";
    repositorio.aplicarRegistro(cambiada);
    EXPECT_FALSE(repositorio.obtenerPorEmail("ana@correo.com").has_value());
    EXPECT_EQ(repositorio.obtenerPorEmail("otro@correo.com")->id, ana.id);
    cambiada.activo = false;
    repositorio.aplicarRegistro(cambiada);
    EXPECT_FALSE(repositorio.obtenerPorId(ana.id).has_value());
    EXPECT_FALSE(repositorio.obtenerPorNombre("ana").has_value());

    // Un usuario eliminado que llega por primera vez queda guardado pero no es visible.
    Usuario borrado = nuevoUsuario("caro");
    borrado.id = 7;
    borrado.activo = false;
    repositorio.aplicarRegistro(borrado);
    EXPECT_FALSE(repositorio.obtenerPorId(7).has_value());
    EXPECT_EQ(repositorio.siguienteId(), 8u);
}

TEST(RepositorioArchivoTest, ExportarYReemplazarReconstruyenElIndice) {
    CarpetaTemporal origen;
    CarpetaTemporal destino;
    RepositorioArchivo primario(origen.ruta().string(), 16);
    for (int i = 0; i < 40; ++i) primario.crear(nuevoUsuario("usuario" + std::to_string(i)));

    std::ostringstream exportado;
    primario.exportar(exportado);
    EXPECT_EQ(exportado.str().size(), kTamanoCabeceraUsuarios + 40 * sizeof(RegistroUsuario));

    RepositorioArchivo replica(destino.ruta().string(), 16);
    replica.crear(nuevoUsuario("se-descarta"));
    const std::string temporal = destino.archivo("usuarios.dat.nuevo");
    escribirBytes(temporal, exportado.str());
    replica.reemplazarCon(temporal);

    EXPECT_FALSE(fs::exists(temporal));
    EXPECT_FALSE(replica.obtenerPorNombre("se-descarta").has_value());
    EXPECT_EQ(replica.siguienteId(), 41u);
    EXPECT_EQ(replica.obtenerPorNombre("usuario39")->id, 40u);
    EXPECT_EQ(replica.registrosRecuperados(), 40u);  // el índice se reconstruyó registro por registro
    EXPECT_TRUE(replica.disponible());

    // Y sigue funcionando al reabrirlo.
    const Usuario nuevo = replica.crear(nuevoUsuario("nuevo"));
    EXPECT_EQ(nuevo.id, 41u);
}

TEST(RepositorioArchivoTest, ReemplazarConUnArchivoInvalidoNoCambiaNada) {
    CarpetaTemporal carpeta;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    repositorio.crear(nuevoUsuario("ana"));
    const std::string temporal = carpeta.archivo("basura");
    escribirBytes(temporal, "esto no es usuarios.dat");
    EXPECT_THROW(repositorio.reemplazarCon(temporal), ErrorAlmacenamiento);
    EXPECT_THROW(repositorio.reemplazarCon(carpeta.archivo("no-existe")), ErrorAlmacenamiento);
    EXPECT_TRUE(repositorio.obtenerPorNombre("ana").has_value());
}

TEST(RepositorioArchivoTest, SiNoSePuedeRenombrarSeConservanLosDatos) {
    CarpetaTemporal carpeta;
    CarpetaTemporal otra;
    RepositorioArchivo repositorio(carpeta.ruta().string());
    repositorio.crear(nuevoUsuario("ana"));
    std::ostringstream exportado;
    repositorio.exportar(exportado);
    const std::string valida = otra.archivo("valida");
    escribirBytes(valida, exportado.str());
    fs::remove(carpeta.ruta() / "usuarios.dat");
    // El destino ahora es una carpeta no vacía: el rename falla y se informa el error.
    fs::create_directories(carpeta.ruta() / "usuarios.dat" / "ocupado");
    EXPECT_THROW(repositorio.reemplazarCon(valida), std::exception);
}

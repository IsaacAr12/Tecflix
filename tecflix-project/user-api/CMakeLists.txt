cmake_minimum_required(VERSION 3.24)
project(TecflixUserAPI VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(TECFLIX_PRUEBAS "Compilar las pruebas unitarias" ON)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_BINARY_DIR}/common)

# Hash de contraseñas (PBKDF2, SPEC 11.6). Del sistema: libssl-dev.
find_package(OpenSSL REQUIRED)

# Driver de MongoDB para el documento de liderazgo (SPEC 17.2). Misma versión que Metadata;
# usa la libmongoc del sistema (libmongoc-dev).
set(ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_VERSION 3.10.2 CACHE STRING "" FORCE)
set(MONGOCXX_OVERRIDE_DEFAULT_INSTALL_PREFIX OFF CACHE BOOL "" FORCE)
FetchContent_Declare(mongo-cxx-driver
    GIT_REPOSITORY https://github.com/mongodb/mongo-cxx-driver.git
    GIT_TAG r3.10.2
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(mongo-cxx-driver)

add_library(usuarios_core STATIC
    src/btree_index.cpp
    src/usuario.cpp
    src/registro_usuario.cpp
    src/hasher_clave.cpp
    src/repositorio_archivo.cpp
    src/servicio_usuarios.cpp
    src/controlador_usuarios.cpp
    src/tabla_operaciones.cpp
    src/gestor_liderazgo.cpp
    src/cliente_par.cpp
    src/replicador.cpp
    src/almacen_liderazgo_mongo.cpp
)
target_include_directories(usuarios_core PUBLIC include)
target_link_libraries(usuarios_core PUBLIC tecflix_common OpenSSL::Crypto mongocxx_static)
target_compile_options(usuarios_core PRIVATE -Wall -Wextra)
tecflix_cobertura(usuarios_core)

add_executable(user_api src/main.cpp)
target_link_libraries(user_api PRIVATE usuarios_core)

if(TECFLIX_PRUEBAS)
    enable_testing()
    add_executable(usuarios_tests
        tests/test_btree_index.cpp
        tests/test_usuario_y_registro.cpp
        tests/test_repositorio_archivo.cpp
        tests/test_servicio_usuarios.cpp
        tests/test_controlador_usuarios.cpp
        tests/test_tabla_operaciones.cpp
        tests/test_gestor_liderazgo.cpp
        tests/test_replicador.cpp
        tests/test_replicacion_dos_nodos.cpp
        tests/test_almacen_liderazgo_mongo.cpp
        ${TECFLIX_PRUEBAS_COMMON}
    )
    target_include_directories(usuarios_tests PRIVATE tests ${TECFLIX_DIR_PRUEBAS_COMMON})
    target_link_libraries(usuarios_tests PRIVATE usuarios_core ${TECFLIX_LIBS_PRUEBAS_COMMON} GTest::gmock_main)
    tecflix_cobertura(usuarios_tests)
    include(GoogleTest)
    gtest_discover_tests(usuarios_tests DISCOVERY_TIMEOUT 60)
endif()

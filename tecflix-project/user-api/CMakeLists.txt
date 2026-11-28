cmake_minimum_required(VERSION 3.24)
project(TecflixUserAPI VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(TECFLIX_PRUEBAS "Compilar las pruebas unitarias" ON)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_BINARY_DIR}/common)

# Hash de contraseñas (PBKDF2, SPEC 11.6). Del sistema: libssl-dev.
find_package(OpenSSL REQUIRED)

add_library(usuarios_core STATIC
    src/btree_index.cpp
    src/usuario.cpp
    src/registro_usuario.cpp
    src/hasher_clave.cpp
    src/repositorio_archivo.cpp
    src/servicio_usuarios.cpp
    src/controlador_usuarios.cpp
)
target_include_directories(usuarios_core PUBLIC include)
target_link_libraries(usuarios_core PUBLIC tecflix_common OpenSSL::Crypto)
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
        ${TECFLIX_PRUEBAS_COMMON}
    )
    target_include_directories(usuarios_tests PRIVATE tests ${TECFLIX_DIR_PRUEBAS_COMMON})
    target_link_libraries(usuarios_tests PRIVATE usuarios_core ${TECFLIX_LIBS_PRUEBAS_COMMON} GTest::gmock_main)
    tecflix_cobertura(usuarios_tests)
    include(GoogleTest)
    gtest_discover_tests(usuarios_tests DISCOVERY_TIMEOUT 60)
endif()

cmake_minimum_required(VERSION 3.20)

project(minidb
    VERSION 1.0.0
    DESCRIPTION "Mini sistema gestor de base de datos persistente"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

option(MINIDB_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(MINIDB_BUILD_TESTS "Build the unit and integration tests" ON)

# Warnings applied to every target. -Wconversion and -Wsign-conversion are
# deliberately enabled: this codebase does a lot of narrowing arithmetic on page
# offsets (size_t -> uint16_t), and those are exactly the warnings that catch
# slot-directory bugs.
add_library(minidb_warnings INTERFACE)
target_compile_options(minidb_warnings INTERFACE
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wconversion
    -Wsign-conversion
    -Wnull-dereference)

# Sanitizers live here instead of a dedicated cmake/ module: it is four lines.
add_library(minidb_sanitizers INTERFACE)
if(MINIDB_ENABLE_SANITIZERS)
    target_compile_options(minidb_sanitizers INTERFACE
        -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(minidb_sanitizers INTERFACE
        -fsanitize=address,undefined)
endif()

add_library(minidb_core
    src/common/serialization.cpp
    src/common/value.cpp
    src/storage/disk_manager.cpp
    src/buffer/lru_replacer.cpp
    src/buffer/buffer_pool_manager.cpp
    src/catalog/schema.cpp
    src/storage/record.cpp
    src/storage/table_page.cpp
    src/catalog/catalog.cpp
    src/storage/table_heap.cpp
    src/index/bplus_tree.cpp)

target_include_directories(minidb_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(minidb_core PUBLIC minidb_warnings minidb_sanitizers)

# El analizador lexico es independiente del motor de almacenamiento: no usa
# minidb_core y se compila (y se prueba) por separado.
add_library(minidb_lexer
    src/lexer/token.cpp
    src/lexer/keywords.cpp
    src/lexer/lexer.cpp)

target_include_directories(minidb_lexer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(minidb_lexer PUBLIC minidb_warnings minidb_sanitizers)

# Programa de linea de comandos: sql_lexer [archivo | -e "sentencia"]
add_executable(sql_lexer src/lexer/sql_lexer_main.cpp)
target_link_libraries(sql_lexer PRIVATE minidb_lexer)

# Analizador sintactico LL(1) (Practica 5). Vive en parser_ll1/ y solo depende
# del analizador lexico.
add_library(minidb_parser
    parser_ll1/src/grammar.cpp
    parser_ll1/src/parse_table.cpp
    parser_ll1/src/parser.cpp)

target_include_directories(minidb_parser PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/parser_ll1/include)
target_link_libraries(minidb_parser PUBLIC minidb_lexer minidb_warnings minidb_sanitizers)

# Programa de linea de comandos: sql_parser [-q] [archivo | -e "sentencia"]
add_executable(sql_parser parser_ll1/src/sql_parser_main.cpp)
target_link_libraries(sql_parser PRIVATE minidb_parser)

# Analizador semantico, tabla de simbolos y AST (Practica 6). Vive en
# semantic_analyzer/ y se apoya en el lexer y el parser LL(1) sin modificarlos.
add_library(minidb_semantic
    semantic_analyzer/src/text_util.cpp
    semantic_analyzer/src/data_type.cpp
    semantic_analyzer/src/catalog_manager.cpp
    semantic_analyzer/src/ast.cpp
    semantic_analyzer/src/ast_builder.cpp
    semantic_analyzer/src/ast_printer.cpp
    semantic_analyzer/src/semantic_analyzer.cpp
    semantic_analyzer/src/pipeline.cpp)

target_include_directories(minidb_semantic PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/semantic_analyzer/include)
target_link_libraries(minidb_semantic PUBLIC minidb_parser minidb_warnings minidb_sanitizers)

# Programa de linea de comandos: sql_semantic [-c catalogo.csv] [archivo | -e "sentencia"]
add_executable(sql_semantic semantic_analyzer/src/sql_semantic_main.cpp)
target_link_libraries(sql_semantic PRIVATE minidb_semantic)

# Motor de ejecucion (Trabajo Final). Vive en execution_engine/: adaptador de
# almacenamiento thread-safe sobre los archivos de la Fase 1, evaluador de
# expresiones del AST y ejecutor de consultas.
add_library(minidb_exec
    execution_engine/src/tuple.cpp
    execution_engine/src/storage_engine.cpp
    execution_engine/src/expression_evaluator.cpp
    execution_engine/src/query_executor.cpp)

target_include_directories(minidb_exec PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/execution_engine/include)
target_link_libraries(minidb_exec PUBLIC minidb_core minidb_semantic Threads::Threads)

# Genera los archivos de datos (un archivo de la Fase 1 por tabla) con datos
# sinteticos deterministas: db_populate [-c catalogo.csv] [-r raiz] [--rows N]
add_executable(db_populate execution_engine/tools/populate_db.cpp)
target_link_libraries(db_populate PRIVATE minidb_exec)

# Capa de red (Trabajo Final): protocolo con prefijo de longitud sobre TCP, cliente
# y servidor concurrente (un hilo por cliente). Vive en network/.
add_library(minidb_net_common
    network/src/socket_util.cpp
    network/src/protocol.cpp
    network/src/tcp_client.cpp)
target_include_directories(minidb_net_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/network/include)
target_link_libraries(minidb_net_common PUBLIC minidb_warnings minidb_sanitizers Threads::Threads)

add_library(minidb_net_server network/src/tcp_server.cpp)
target_link_libraries(minidb_net_server PUBLIC minidb_net_common minidb_exec)

# Servidor: db_server [-c catalogo.csv] [-d raiz_datos] [-p puerto] ...
add_executable(db_server network/src/db_server_main.cpp)
target_link_libraries(db_server PRIVATE minidb_net_server)

# Cliente interactivo (REPL): db_client [-h host] [-p puerto] [-e "SELECT ...;"]
add_executable(db_client network/src/db_client_main.cpp)
target_link_libraries(db_client PRIVATE minidb_net_common)

# TODO: habilitar cuando se suban los fuentes que faltan (src/database, parser,
# execution, vector, index/hash_index y src/btree_demo.cpp); hoy solo existe
# src/main.cpp, que depende de minidb/database/database.hpp.
# add_executable(minidb src/main.cpp)
# target_link_libraries(minidb PRIVATE minidb_core)
# add_executable(btree_demo src/btree_demo.cpp)
# target_link_libraries(btree_demo PRIVATE minidb_core)

if(MINIDB_BUILD_TESTS)
    find_package(GTest REQUIRED)
    enable_testing()
    include(GoogleTest)

    # Each test file becomes its own CTest target so a failure names the
    # component that broke.
    set(MINIDB_TEST_SOURCES
        tests/serialization_test.cpp
        tests/disk_manager_test.cpp
        tests/buffer_pool_test.cpp
        tests/table_page_test.cpp
        tests/table_heap_test.cpp
        tests/bplus_tree_test.cpp)

    # Las pruebas del analizador lexico no necesitan el motor de almacenamiento:
    # se enlazan solo contra minidb_lexer.
    add_executable(lexer_test tests/lexer_test.cpp)
    target_link_libraries(lexer_test PRIVATE minidb_lexer GTest::gtest_main)
    gtest_discover_tests(lexer_test DISCOVERY_MODE PRE_TEST)

    add_executable(parser_test parser_ll1/tests/parser_test.cpp)
    target_link_libraries(parser_test PRIVATE minidb_parser GTest::gtest_main)
    gtest_discover_tests(parser_test DISCOVERY_MODE PRE_TEST)

    add_executable(semantic_test semantic_analyzer/tests/semantic_test.cpp)
    target_link_libraries(semantic_test PRIVATE minidb_semantic GTest::gtest_main)
    target_compile_definitions(semantic_test PRIVATE
        MINIDB_CATALOG_CSV="${CMAKE_CURRENT_SOURCE_DIR}/semantic_analyzer/catalog/esquema.csv")
    gtest_discover_tests(semantic_test DISCOVERY_MODE PRE_TEST)

    add_executable(execution_test execution_engine/tests/execution_test.cpp)
    target_include_directories(execution_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/execution_engine/tests)
    target_link_libraries(execution_test PRIVATE minidb_exec GTest::gtest_main)
    gtest_discover_tests(execution_test DISCOVERY_MODE PRE_TEST)

    add_executable(network_test network/tests/network_test.cpp)
    target_include_directories(network_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/execution_engine/tests)
    target_link_libraries(network_test PRIVATE minidb_net_server GTest::gtest_main)
    gtest_discover_tests(network_test DISCOVERY_MODE PRE_TEST)

    foreach(test_source IN LISTS MINIDB_TEST_SOURCES)
        get_filename_component(test_name ${test_source} NAME_WE)
        add_executable(${test_name} ${test_source})
        target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(${test_name} PRIVATE minidb_core GTest::gtest_main)
        # PRE_TEST enumerates the cases when ctest runs rather than at build
        # time. The default POST_BUILD mode races with parallel builds and can
        # silently register a stale, partial list of tests, which would hide
        # failures.
        gtest_discover_tests(${test_name} DISCOVERY_MODE PRE_TEST)
    endforeach()
endif()

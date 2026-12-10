cmake_minimum_required(VERSION 3.20)

project(lusql
  VERSION 0.1.0
  DESCRIPTION "SQL engine napisan od nule u C++20"
  LANGUAGES CXX)

# ---------------------------------------------------------------------------
# Osnovne postavke
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

get_property(LUSQL_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT LUSQL_MULTI_CONFIG AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Tip builda (Debug, Release, RelWithDebInfo, MinSizeRel)" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

# ---------------------------------------------------------------------------
# Opcije
# ---------------------------------------------------------------------------
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(LUSQL_SANITIZE_DEFAULT ON)
else()
  set(LUSQL_SANITIZE_DEFAULT OFF)
endif()
option(LUSQL_SANITIZE "AddressSanitizer + UndefinedBehaviorSanitizer za lusql ciljeve" ${LUSQL_SANITIZE_DEFAULT})
option(LUSQL_BUILD_TESTS "Gradi lusql_tests (GoogleTest, korak 1.2)" ON)

# ---------------------------------------------------------------------------
# Zajednički flagovi kao INTERFACE ciljevi (NE globalno, da vanjski kod
# poput GoogleTesta ne pada na -Werror).
# ---------------------------------------------------------------------------

# Upozorenja: linkati PRIVATE na svaki lusql cilj.
add_library(lusql_warnings INTERFACE)
add_library(lusql::warnings ALIAS lusql_warnings)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(lusql_warnings INTERFACE -Wall -Wextra -Wpedantic -Werror)
else()
  message(WARNING "lusql: nepodržan kompajler ${CMAKE_CXX_COMPILER_ID}, upozorenja nisu postavljena")
endif()

# Sanitizeri: lusql_core ih linka PUBLIC pa ih dobiva svaki cilj koji linka
# jezgru (lusql, lusql_bench, lusql_tests) — i na compile i na link.
add_library(lusql_sanitizers INTERFACE)
add_library(lusql::sanitizers ALIAS lusql_sanitizers)
if(LUSQL_SANITIZE)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    set(LUSQL_SANITIZER_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_compile_options(lusql_sanitizers INTERFACE ${LUSQL_SANITIZER_FLAGS})
    target_link_options(lusql_sanitizers INTERFACE ${LUSQL_SANITIZER_FLAGS})
  else()
    message(WARNING "lusql: LUSQL_SANITIZE nije podržan za ${CMAKE_CXX_COMPILER_ID}")
  endif()
endif()

# ---------------------------------------------------------------------------
# lusql_core — statička biblioteka jezgre (bez vanjskih ovisnosti, §1)
# ---------------------------------------------------------------------------
add_library(lusql_core STATIC
  src/common/version.cpp
  src/common/type.cpp
  src/common/value.cpp
  src/common/tri.cpp
  src/common/compare.cpp
  src/common/error.cpp
  src/common/ident.cpp
  src/catalog/catalog.cpp
  src/catalog/catalog_io.cpp
  src/catalog/schema.cpp
  src/storage/in_memory_storage.cpp
  src/storage/db_dir.cpp
  src/storage/fault.cpp
  src/storage/page_format.cpp
  src/storage/row_codec.cpp
  src/storage/table_heap.cpp
  src/storage/pager.cpp
  src/storage/buffer_pool.cpp
  src/storage/pool_page_source.cpp
  src/storage/storage_contract.cpp
  src/storage/journal.cpp
  src/storage/persistent_storage.cpp
  src/index/value_key.cpp
  src/index/hash_index.cpp
  src/index/btree_index.cpp
  src/sql/token.cpp
  src/sql/keywords.cpp
  src/sql/tokenizer.cpp
  src/sql/ast_printer.cpp
  src/sql/parser.cpp
  src/sql/script.cpp
  src/analyzer/scope.cpp
  src/analyzer/binder.cpp
  src/analyzer/bound_printer.cpp
  src/executor/eval.cpp
  src/executor/scan.cpp
  src/executor/operators.cpp
  src/executor/build.cpp
  src/executor/select.cpp
  src/executor/dml.cpp
  src/engine/ddl.cpp
  src/engine/engine.cpp
  src/planner/planner.cpp
  src/planner/plan_printer.cpp
)
add_library(lusql::core ALIAS lusql_core)
target_include_directories(lusql_core
  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(lusql_core PRIVATE LUSQL_VERSION_STRING="${PROJECT_VERSION}")
target_link_libraries(lusql_core
  PUBLIC  lusql::sanitizers
  PRIVATE lusql::warnings)

# ---------------------------------------------------------------------------
# lusql — CLI (REPL dolazi u fazi 10)
# ---------------------------------------------------------------------------
# Formatter i REPL su u zasebnoj biblioteci da ih testovi mogu linkati; lusql_core ostaje bez CLI-ja.
add_library(lusql_cli STATIC
  src/cli/format.cpp
  src/cli/repl.cpp
)
add_library(lusql::cli ALIAS lusql_cli)
target_include_directories(lusql_cli PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(lusql_cli
  PUBLIC  lusql::core
  PRIVATE lusql::warnings)

# ---------------------------------------------------------------------------
# lusql_ui — web konzola (faza 12): HTTP server nad POSIX socketima, bez vanjskih biblioteka
# ---------------------------------------------------------------------------
# Namjerno ne linka lusql_cli: UI ne smije koristiti formatter ni REPL (§11), samo javni Engine API.
# index.html se ugrađuje kao bajtni niz (raw string literal ne dolazi u obzir: -Woverlength-strings).
set(LUSQL_UI_HTML_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/ui/index_html.cpp)
add_custom_command(OUTPUT ${LUSQL_UI_HTML_CPP}
  COMMAND ${CMAKE_COMMAND}
          -DIN=${CMAKE_CURRENT_SOURCE_DIR}/src/ui/index.html
          -DOUT=${LUSQL_UI_HTML_CPP}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/embed_file.cmake
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/index.html
          ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/embed_file.cmake
  COMMENT "Ugradnja src/ui/index.html"
  VERBATIM)

add_library(lusql_ui STATIC
  src/ui/json.cpp
  src/ui/http.cpp
  src/ui/serialize.cpp
  src/ui/server.cpp
  src/ui/router.cpp
  src/ui/console.cpp
  ${LUSQL_UI_HTML_CPP}
)
add_library(lusql::ui ALIAS lusql_ui)
target_include_directories(lusql_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(lusql_ui
  PUBLIC  lusql::core
  PRIVATE lusql::warnings)

add_executable(lusql src/cli/main.cpp)
target_link_libraries(lusql PRIVATE lusql::cli lusql::ui lusql::core lusql::warnings)

# ---------------------------------------------------------------------------
# lusql_bench — benchmark indeksa (faza 13)
# ---------------------------------------------------------------------------
add_executable(lusql_bench bench/bench_main.cpp)
target_link_libraries(lusql_bench PRIVATE lusql::core lusql::warnings)

# ---------------------------------------------------------------------------
# lusql_tests — definira se u tests/CMakeLists.txt (korak 1.2)
# ---------------------------------------------------------------------------
enable_testing()
if(LUSQL_BUILD_TESTS AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt)
  add_subdirectory(tests)
endif()

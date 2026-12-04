# Testovi (korak 1.2). GoogleTest se povlači samo ovdje i linka samo na
# lusql_tests; lusql_core ostaje bez vanjskih ovisnosti.
include(FetchContent)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# Jedna datoteka po modulu; novi moduli se dodaju u ovaj popis.
add_executable(lusql_tests
  unit/smoke_test.cpp
)
target_include_directories(lusql_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(lusql_tests PRIVATE lusql::core lusql::warnings GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(lusql_tests)

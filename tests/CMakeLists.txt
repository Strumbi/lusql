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
  unit/analyzer_scope_test.cpp
  unit/ast_test.cpp
  unit/binder_ddl_test.cpp
  unit/binder_dml_test.cpp
  unit/binder_rebind_test.cpp
  unit/binder_select_test.cpp
  unit/binder_types_test.cpp
  unit/cli_format_test.cpp
  unit/cli_repl_test.cpp
  unit/catalog_serialize_test.cpp
  unit/catalog_storage_index_test.cpp
  unit/catalog_test.cpp
  unit/catalog_validation_test.cpp
  unit/compare_test.cpp
  unit/db_dir_atomic_test.cpp
  unit/db_dir_test.cpp
  unit/ddl_test.cpp
  unit/dml_atomicity_test.cpp
  unit/dml_test.cpp
  unit/engine_errors_test.cpp
  unit/engine_explain_test.cpp
  unit/engine_meta_test.cpp
  unit/engine_persistent_ddl_test.cpp
  unit/engine_persistent_open_test.cpp
  unit/persistent_open_test.cpp
  unit/engine_statement_boundary_test.cpp
  unit/engine_storage_stats_test.cpp
  unit/journal_test.cpp
  unit/persistent_storage_test.cpp
  unit/engine_no_cache_test.cpp
  unit/engine_test.cpp
  unit/error_test.cpp
  unit/executor_eval_test.cpp
  unit/executor_operator_test.cpp
  unit/executor_index_scan_test.cpp
  unit/executor_join_test.cpp
  unit/executor_index_key_guard_test.cpp
  unit/planner_test.cpp
  unit/plan_printer_test.cpp
  unit/select_test.cpp
  unit/btree_index_test.cpp
  unit/buffer_pool_test.cpp
  unit/hash_index_test.cpp
  unit/value_key_test.cpp
  unit/ident_test.cpp
  unit/in_memory_storage_test.cpp
  unit/index_property_test.cpp
  unit/page_format_test.cpp
  unit/pager_test.cpp
  unit/parser_test.cpp
  unit/pipeline_e2e_test.cpp
  unit/pool_page_source_test.cpp
  unit/rid_test.cpp
  unit/row_codec_test.cpp
  unit/schema_test.cpp
  unit/script_test.cpp
  unit/smoke_test.cpp
  unit/storage_contract_test.cpp
  unit/storage_engine_test.cpp
  unit/storage_index_test.cpp
  unit/table_heap_test.cpp
  unit/tokenizer_test.cpp
  unit/tri_test.cpp
  unit/type_test.cpp
  unit/ui_http_test.cpp
  unit/ui_index_html_test.cpp
  unit/ui_json_test.cpp
  unit/ui_router_test.cpp
  unit/ui_serialize_test.cpp
  unit/ui_server_test.cpp
  unit/ui_url_test.cpp
  unit/value_test.cpp
  persistence/big_data_test.cpp
  persistence/crash_test.cpp
)
target_include_directories(lusql_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(lusql_tests PRIVATE lusql::cli lusql::ui lusql::core lusql::warnings GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(lusql_tests)

# Golden testovi (korak 1.5): .sql/.out parovi u tests/golden, popunjava se u fazi 10.
set(LUSQL_GOLDEN_RUNNER ${CMAKE_CURRENT_SOURCE_DIR}/golden/run_golden.sh)
set(LUSQL_GOLDEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/golden)
add_dependencies(lusql_tests lusql)  # ctest zahtijeva izgradjenu lusql binarku
add_test(NAME golden
  COMMAND ${LUSQL_GOLDEN_RUNNER} $<TARGET_FILE:lusql> ${LUSQL_GOLDEN_DIR})
# Korak 11c.6: iste skripte i ISTE .out datoteke nad trajnom pohranom (--db <temp> --pool 16).
# Svaka razlika izlaza je nalaz (razlika ponašanja storagea); .out se ne mijenja.
add_test(NAME golden_persistent
  COMMAND ${LUSQL_GOLDEN_RUNNER} $<TARGET_FILE:lusql> ${LUSQL_GOLDEN_DIR} --persistent)
# Korak 11c.6: rad pod `ulimit -v` uz --pool 16 i 50x više podataka. Skripta se sama preskače
# (izlaz 77 -> ctest "Skipped") osim na Linuxu uz LUSQL_SANITIZE=OFF: ASan rezervira golem
# virtualni prostor, a RLIMIT_AS se na macOS-u ne provodi. Vidi zaglavlje ulimit_test.sh.
add_test(NAME ulimit_pool
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/persistence/ulimit_test.sh $<TARGET_FILE:lusql>
          ${LUSQL_SANITIZE} ${CMAKE_SYSTEM_NAME})
set_tests_properties(ulimit_pool PROPERTIES SKIP_RETURN_CODE 77)
# Faza 10 (10.6): izlazni kodovi binarke (0 / 1 / 2) i --db.
add_test(NAME cli_exit_codes
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/cli_exit_codes.sh $<TARGET_FILE:lusql>)
# Faza 12 (12.1): web konzola end-to-end (lusql --serve 0, /dev/tcp, SIGTERM/SIGINT, flock).
add_test(NAME ui_serve
  COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/ui_serve.sh $<TARGET_FILE:lusql>)
set_tests_properties(ui_serve PROPERTIES TIMEOUT 120)
add_custom_target(golden
  COMMAND ${LUSQL_GOLDEN_RUNNER} $<TARGET_FILE:lusql> ${LUSQL_GOLDEN_DIR}
  DEPENDS lusql USES_TERMINAL)
add_custom_target(golden-update
  COMMAND ${LUSQL_GOLDEN_RUNNER} $<TARGET_FILE:lusql> ${LUSQL_GOLDEN_DIR} --update-golden
  DEPENDS lusql USES_TERMINAL)

# Golden nad demo skriptama (13.3): demo/demo.sql (script mode) i demo/demo-plan.txt (REPL preko stdina).
# Ocekivani izlazi su u tests/golden_demo/; skripte se ne kopiraju. Regeneracija: target demo-golden-update.
set(LUSQL_DEMO_GOLDEN ${CMAKE_CURRENT_SOURCE_DIR}/demo_golden.sh)
add_test(NAME demo_golden_script
  COMMAND bash ${LUSQL_DEMO_GOLDEN} $<TARGET_FILE:lusql> ${PROJECT_SOURCE_DIR} script)
add_test(NAME demo_golden_repl
  COMMAND bash ${LUSQL_DEMO_GOLDEN} $<TARGET_FILE:lusql> ${PROJECT_SOURCE_DIR} repl)
add_custom_target(demo-golden-update
  COMMAND bash ${LUSQL_DEMO_GOLDEN} $<TARGET_FILE:lusql> ${PROJECT_SOURCE_DIR} script --update-golden
  COMMAND bash ${LUSQL_DEMO_GOLDEN} $<TARGET_FILE:lusql> ${PROJECT_SOURCE_DIR} repl --update-golden
  DEPENDS lusql USES_TERMINAL)

# Korak 3.5: catalog smije ovisiti samo o common/ (type, error, ident).
add_test(NAME catalog_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/catalog
          -DMODULE=catalog
          "-DALLOWED=common/ident.h|lusql/type.h|lusql/error.h"
          "-DALLOWED_PREFIXES=catalog/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

# Korak 4.1: storage smije ovisiti samo o common/, lusql/ i catalog/schema.h (ne catalog/catalog.h).
add_test(NAME storage_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/storage
          -DMODULE=storage
          "-DALLOWED=catalog/schema.h"
          "-DALLOWED_PREFIXES=storage/|common/|lusql/|index/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

# Korak 5.1: index je list — smije ovisiti samo o common/ i lusql/ (ne catalog/, storage/, pipeline).
add_test(NAME index_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/index
          -DMODULE=index
          "-DALLOWED="
          "-DALLOWED_PREFIXES=index/|common/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

# Korak 6.x: sql (tokenizer, kasnije parser) smije ovisiti samo o common/ i lusql/.
add_test(NAME sql_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/sql
          -DMODULE=sql
          "-DALLOWED="
          "-DALLOWED_PREFIXES=sql/|common/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

# Korak 8.7: analyzer smije ovisiti samo o sql/ast.h, catalog/, common/ i lusql/ — nikad o
# storage/, index/, planner/, executor/, engine/ ni sql/parser.h. Strukturni dokaz da binder
# ne može dotaknuti redove prije izvršavanja.
add_test(NAME analyzer_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/analyzer
          -DMODULE=analyzer
          "-DALLOWED=sql/ast.h"
          "-DALLOWED_PREFIXES=analyzer/|common/|lusql/|catalog/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

# Faza 9: executor smije ovisiti samo o bound stablu, shemi, StorageEngine sučelju, layoutu
# slotova i index/index.h — nikad o InMemoryStorage, sql/ ni engine/ (executor radi preko apstrakcije).
# index/index.h je dopušten jer IndexScan zove virtualne metode (lookup/range/supportsRange) preko
# const Index& koju vraća StorageEngine::index(); to je čisto sučelje bez obrnute ovisnosti.
# planner/plan.h je dopušten (9b) jer executor/build.cpp prevodi stablo plana u operatore:
# smjer Planner -> Executor je arhitektura iz CLAUDE.md. planner/planner.h ostaje zabranjen —
# executor izvršava planove, ne gradi ih.
add_test(NAME executor_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/executor
          -DMODULE=executor
          "-DALLOWED=analyzer/bound.h|catalog/schema.h|storage/storage_engine.h|planner/slot_layout.h|planner/plan.h|index/index.h"
          "-DALLOWED_PREFIXES=executor/|common/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

# Dokaz da executor_deps može pasti: ista skripta nad trajnim fixtureom s 3 nedopuštena includea
# (tests/fixtures/deps/executor_bad/bad.h, ne kompajlira se). Test je zelen samo ako skripta pada.
# ALLOWED mora biti identičan onom u executor_deps.
add_test(NAME executor_deps_selftest
  COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/deps/executor_bad
          -DMODULE=executor
          "-DALLOWED=analyzer/bound.h|catalog/schema.h|storage/storage_engine.h|planner/slot_layout.h|planner/plan.h|index/index.h"
          "-DALLOWED_PREFIXES=executor/|common/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)
set_tests_properties(executor_deps_selftest PROPERTIES
  PASS_REGULAR_EXPRESSION "executor krši ovisnosti: 3 nedopuštenih includea")

# Faza 9b: planer smije ovisiti samo o bound stablu, shemi, planner/, common/ i lusql/ —
# nikad o storage/, index/, executor/, sql/, engine/ ni catalog/catalog.h. Brojeve redaka prima
# kao ulaz (executor::rowCountsOf), pa ne treba storage.
add_test(NAME planner_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/planner
          -DMODULE=planner
          "-DALLOWED=analyzer/bound.h|catalog/schema.h"
          "-DALLOWED_PREFIXES=planner/|common/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

# Dokaz da planner_deps može pasti (tests/fixtures/deps/planner_bad/bad.h, 3 nedopuštena includea).
# ALLOWED mora biti identičan onom u planner_deps.
add_test(NAME planner_deps_selftest
  COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/deps/planner_bad
          -DMODULE=planner
          "-DALLOWED=analyzer/bound.h|catalog/schema.h"
          "-DALLOWED_PREFIXES=planner/|common/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)
set_tests_properties(planner_deps_selftest PROPERTIES
  PASS_REGULAR_EXPRESSION "planner krši ovisnosti: 3 nedopuštenih includea")

# Faza 10: engine je jedino mjesto koje povezuje pipeline (parser, binder, planer, executor, DDL)
# i storage sučelje. Zabranjeno ostaje: index/, unutrašnjost executora (operator.h, operators.h,
# scan.h, eval.h, build.h), planner/slot_layout.h, analyzer/scope.h, bound_printer.h,
# sql/tokenizer.h, sql/token.h, cli/ i ui/. (Faza 11 svjesno dodaje storage/persistent_storage.h.)
set(LUSQL_ENGINE_ALLOWED
  "analyzer/binder.h|analyzer/bound.h|catalog/catalog.h|catalog/schema.h|storage/storage_engine.h|storage/pool_stats.h|storage/in_memory_storage.h|storage/persistent_storage.h|planner/planner.h|planner/plan.h|planner/plan_printer.h|executor/select.h|executor/dml.h|sql/parser.h|sql/script.h|sql/ast.h")
add_test(NAME engine_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/engine
          -DMODULE=engine
          "-DALLOWED=${LUSQL_ENGINE_ALLOWED}"
          "-DALLOWED_PREFIXES=engine/|common/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

# Dokaz da engine_deps može pasti (tests/fixtures/deps/engine_bad/bad.h, 3 nedopuštena includea).
# ALLOWED je isti kao u engine_deps (ista varijabla).
add_test(NAME engine_deps_selftest
  COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/deps/engine_bad
          -DMODULE=engine
          "-DALLOWED=${LUSQL_ENGINE_ALLOWED}"
          "-DALLOWED_PREFIXES=engine/|common/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)
set_tests_properties(engine_deps_selftest PROPERTIES
  PASS_REGULAR_EXPRESSION "engine krši ovisnosti: 3 nedopuštenih includea")

# Javni API (include/lusql) smije uključivati samo lusql/ i std — nikad ništa iz src/.
add_test(NAME public_api_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/include/lusql
          -DMODULE=public_api
          "-DALLOWED="
          "-DALLOWED_PREFIXES=lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

add_test(NAME public_api_deps_selftest
  COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/deps/public_api_bad
          -DMODULE=public_api
          "-DALLOWED="
          "-DALLOWED_PREFIXES=lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)
set_tests_properties(public_api_deps_selftest PROPERTIES
  PASS_REGULAR_EXPRESSION "public_api krši ovisnosti: 3 nedopuštenih includea")

# Korak 12.4: UI sloj samo poziva Engine preko javnog API-ja i serijalizira Result u JSON — nikakva
# logika enginea. Dopušteno je samo ui/ i lusql/ (ALLOWED prazan; ni cli/, ni common/). Tekstualna
# provjera je nužna jer linker ne pomaže: lusql_core je statička biblioteka internih simbola pa bi
# include internog headera prošao link bez greške.
add_test(NAME ui_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/ui
          -DMODULE=ui
          "-DALLOWED="
          "-DALLOWED_PREFIXES=ui/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

# Dokaz da ui_deps može pasti (tests/fixtures/deps/ui_bad/bad.h, 3 nedopuštena includea).
add_test(NAME ui_deps_selftest
  COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/deps/ui_bad
          -DMODULE=ui
          "-DALLOWED="
          "-DALLOWED_PREFIXES=ui/|lusql/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)
set_tests_properties(ui_deps_selftest PROPERTIES
  PASS_REGULAR_EXPRESSION "ui krši ovisnosti: 3 nedopuštenih includea")

# CLI smije koristiti cli/, lusql/ i ui/ (naredba za web konzolu), ali ne unutrašnjost enginea.
add_test(NAME cli_deps
  COMMAND ${CMAKE_COMMAND} -DDIR=${PROJECT_SOURCE_DIR}/src/cli
          -DMODULE=cli
          "-DALLOWED="
          "-DALLOWED_PREFIXES=cli/|lusql/|ui/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)

add_test(NAME cli_deps_selftest
  COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/deps/cli_bad
          -DMODULE=cli
          "-DALLOWED="
          "-DALLOWED_PREFIXES=cli/|lusql/|ui/"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_module_deps.cmake)
set_tests_properties(cli_deps_selftest PROPERTIES
  PASS_REGULAR_EXPRESSION "cli krši ovisnosti: 3 nedopuštenih includea")

# Kompilacijski dokaz samodostatnosti javnog headera: nema src/ u include pathu (lusql::core
# izlaže samo include/), uključuje samo <lusql/engine.h>.
add_executable(lusql_public_api_check public_api/check.cpp)
target_link_libraries(lusql_public_api_check PRIVATE lusql::core lusql::warnings)
add_test(NAME public_api_check COMMAND lusql_public_api_check)

# Benchmark (faza 13.1): smoke provjerava SAMO exit kod 0 (planovi, identični retci, očekivani
# brojevi). Ubrzanje se nikad ne provjerava: u Debug+ASan buildu je besmisleno i nestabilno.
add_test(NAME bench_smoke COMMAND lusql_bench --rows 2000 --reps 3 --warmup 1)
add_test(NAME bench_badargs COMMAND lusql_bench --rows abc)
set_tests_properties(bench_badargs PROPERTIES WILL_FAIL FALSE PASS_REGULAR_EXPRESSION "needs a non-negative integer")
add_test(NAME bench_badargs_exit
  COMMAND ${CMAKE_COMMAND} -DCMD=$<TARGET_FILE:lusql_bench> -P ${CMAKE_CURRENT_SOURCE_DIR}/bench_exit2.cmake)

# Provjerava da lusql_bench --rows abc završava s izlaznim kodom 2 (krivi argumenti).
execute_process(COMMAND ${CMD} --rows abc RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
if(NOT rc EQUAL 2)
  message(FATAL_ERROR "očekivan izlazni kod 2, dobiven: ${rc}")
endif()

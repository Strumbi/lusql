# Provjera ovisnosti modula catalog (korak 3.5, zahtjevi §1).
# Poziv: cmake -DDIR=<src/catalog> -P check_catalog_deps.cmake
# Glob je ovdje namjeran: ovo je testna skripta, ne popis izvora za build, a
# nova datoteka u catalogu mora biti automatski provjerena.
# U -P načinu politike nisu postavljene; bez ovoga CMake 3.x ne prepoznaje IN_LIST (CMP0057).
cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED DIR OR NOT IS_DIRECTORY "${DIR}")
  message(FATAL_ERROR "DIR nije postavljen ili nije direktorij: '${DIR}'")
endif()

file(GLOB files "${DIR}/*.h" "${DIR}/*.cpp")
list(LENGTH files nfiles)
if(nfiles EQUAL 0)
  message(FATAL_ERROR "Nema .h/.cpp datoteka u ${DIR}")
endif()

set(allowed_quoted "common/ident.h" "lusql/type.h" "lusql/error.h")
set(violations 0)
foreach(f IN LISTS files)
  file(STRINGS "${f}" lines REGEX "^[ \t]*#[ \t]*include")
  foreach(line IN LISTS lines)
    if(line MATCHES "#[ \t]*include[ \t]*<[^>]+>")
      continue()
    elseif(line MATCHES "#[ \t]*include[ \t]*\"([^\"]+)\"")
      set(inc "${CMAKE_MATCH_1}")
      if(inc MATCHES "^catalog/" OR inc IN_LIST allowed_quoted)
        continue()
      endif()
      message(SEND_ERROR "${f}: nedopusten include \"${inc}\"")
      math(EXPR violations "${violations}+1")
    else()
      message(SEND_ERROR "${f}: neprepoznat include: ${line}")
      math(EXPR violations "${violations}+1")
    endif()
  endforeach()
endforeach()

if(violations GREATER 0)
  message(FATAL_ERROR "catalog krši ovisnosti: ${violations} nedopuštenih includea")
endif()
message(STATUS "catalog_deps OK (${nfiles} datoteka)")

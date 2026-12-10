# Pretvara index.html u generirani .cpp s bajtnim nizom (poziva se kao cmake -P).
# Ulaz: -DIN=<index.html> -DOUT=<index_html.cpp>
# Zašto ne raw string literal: -Woverlength-strings i sudar delimitera (vidi PLAN faze 12, odjeljak 6).

if(NOT IN OR NOT OUT)
  message(FATAL_ERROR "embed_file.cmake: treba -DIN=<ulaz> -DOUT=<izlaz>")
endif()

file(READ "${IN}" HEX_CONTENT HEX)
if(HEX_CONTENT STREQUAL "")
  message(FATAL_ERROR "embed_file.cmake: ulazna datoteka je prazna: ${IN}")
endif()

string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," BYTES "${HEX_CONTENT}")

set(GENERATED "// Generirano iz index.html (src/ui/embed_file.cmake); ne uređuj ručno.
#include \"ui/assets.h\"

namespace lusql::ui {
namespace {
constexpr unsigned char kData[] = {${BYTES}};
} // namespace

std::string_view indexHtml() noexcept {
    return {reinterpret_cast<const char*>(kData), sizeof kData};
}

} // namespace lusql::ui
")

get_filename_component(OUT_DIR "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${OUT_DIR}")
file(WRITE "${OUT}.tmp" "${GENERATED}")
# ONLY_IF_DIFFERENT: nepromijenjen HTML ne mijenja vremensku oznaku, pa nema nepotrebnog rebuilda.
file(COPY_FILE "${OUT}.tmp" "${OUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUT}.tmp")

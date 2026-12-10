#pragma once

// Ugrađeni statični resursi web konzole. Implementaciju generira build iz src/ui/index.html
// (src/ui/embed_file.cmake), pa se ništa ne poslužuje s diska.

#include <string_view>

namespace lusql::ui {

// Sadržaj index.html (UTF-8). Vrijedi cijelo vrijeme života procesa.
std::string_view indexHtml() noexcept;

} // namespace lusql::ui

#pragma once

#include <string_view>

namespace lusql {

// Verzija projekta iz CMakeLists.txt (project(... VERSION ...)).
std::string_view version() noexcept;

}  // namespace lusql

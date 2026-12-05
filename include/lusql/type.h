#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace lusql {

// Tipovi stupaca (§2). INTEGER i BIGINT su isti tip (Integer), TEXT i VARCHAR isti tip (Text).
enum class Type : std::uint8_t { Integer, Text, Boolean, Double };

// Parsira ime tipa neovisno o velikim/malim slovima. Prihvaća točno:
// INTEGER, BIGINT, TEXT, VARCHAR, BOOLEAN, DOUBLE. Za sve ostalo vraća nullopt
// (grešku "unknown type: X" baca pozivatelj).
std::optional<Type> parseType(std::string_view name) noexcept;

// Kanonsko ime tipa: "INTEGER", "TEXT", "BOOLEAN", "DOUBLE".
std::string_view typeName(Type t) noexcept;

}  // namespace lusql

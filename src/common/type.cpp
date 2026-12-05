#include "lusql/type.h"

#include <array>
#include <cstddef>
#include <utility>

namespace lusql {

namespace {

// ASCII pretvorba u velika slova (bez <locale> i std::toupper).
constexpr char asciiUpper(char c) noexcept {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

// Usporedba bez obzira na velika/mala slova; `upper` mora biti zadan velikim slovima.
constexpr bool equalsIgnoreCase(std::string_view s, std::string_view upper) noexcept {
    if (s.size() != upper.size()) {
        return false;
    }
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (asciiUpper(s[i]) != upper[i]) {
            return false;
        }
    }
    return true;
}

constexpr std::array<std::pair<std::string_view, Type>, 6> kTypeNames{{
    {"INTEGER", Type::Integer},
    {"BIGINT", Type::Integer},
    {"TEXT", Type::Text},
    {"VARCHAR", Type::Text},
    {"BOOLEAN", Type::Boolean},
    {"DOUBLE", Type::Double},
}};

}  // namespace

std::optional<Type> parseType(std::string_view name) noexcept {
    for (const auto& [spelling, type] : kTypeNames) {
        if (equalsIgnoreCase(name, spelling)) {
            return type;
        }
    }
    return std::nullopt;
}

std::string_view typeName(Type t) noexcept {
    switch (t) {
        case Type::Integer:
            return "INTEGER";
        case Type::Text:
            return "TEXT";
        case Type::Boolean:
            return "BOOLEAN";
        case Type::Double:
            return "DOUBLE";
    }
    return "UNKNOWN";  // nedostižno za valjane enum vrijednosti
}

}  // namespace lusql

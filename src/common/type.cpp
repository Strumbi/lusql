#include "lusql/type.h"

#include "common/ident.h"

#include <array>
#include <utility>

namespace lusql {

namespace {

constexpr std::array<std::pair<std::string_view, Type>, 6> kTypeNames{{
    {"INTEGER", Type::Integer},
    {"BIGINT", Type::Integer},
    {"TEXT", Type::Text},
    {"VARCHAR", Type::Text},
    {"BOOLEAN", Type::Boolean},
    {"DOUBLE", Type::Double},
}};

} // namespace

std::optional<Type> parseType(std::string_view name) noexcept {
    for (const auto& [spelling, type] : kTypeNames) {
        if (identEquals(name, spelling)) {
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
    return "UNKNOWN"; // nedostižno za valjane enum vrijednosti
}

} // namespace lusql

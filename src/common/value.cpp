#include "lusql/value.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <type_traits>
#include <utility>

namespace lusql {

// Redoslijed alternativa je dio sučelja (typeOf i ispis ovise o njemu).
// Zaštita konstrukcije: C++20 (P0608) isključuje sužavajuće konverzije i konverziju u bool iz
// ne-bool tipova, pa Value{"abc"} drži std::string, a Value{1} drži int64_t (provjerava value_test).
static_assert(std::is_same_v<std::variant_alternative_t<1, Value>, std::int64_t>);
static_assert(std::is_same_v<std::variant_alternative_t<2, Value>, std::string>);
static_assert(std::is_same_v<std::variant_alternative_t<3, Value>, bool>);
static_assert(std::is_same_v<std::variant_alternative_t<4, Value>, double>);

namespace {

std::string formatDouble(double d) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.15g", d);
    if (std::strtod(buf, nullptr) != d) {
        std::snprintf(buf, sizeof buf, "%.17g", d);
    }
    std::string out(buf);
    bool onlyDigits = !out.empty();
    for (char c : out) {
        if (!((c >= '0' && c <= '9') || c == '-')) {
            onlyDigits = false;
            break;
        }
    }
    if (onlyDigits) {
        out += ".0";
    }
    return out;
}

std::string quoteText(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    out += '\'';
    for (char c : s) {
        if (c == '\'') {
            out += '\'';
        }
        out += c;
    }
    out += '\'';
    return out;
}

}  // namespace

bool isNull(const Value& v) noexcept { return std::holds_alternative<Null>(v); }

std::optional<Type> typeOf(const Value& v) noexcept {
    switch (v.index()) {
        case 1:
            return Type::Integer;
        case 2:
            return Type::Text;
        case 3:
            return Type::Boolean;
        case 4:
            return Type::Double;
        default:
            return std::nullopt;  // NULL (ili valueless_by_exception)
    }
}

std::string toString(const Value& v) {
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return std::to_string(*i);
    }
    if (const auto* s = std::get_if<std::string>(&v)) {
        return *s;
    }
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b ? "TRUE" : "FALSE";
    }
    if (const auto* d = std::get_if<double>(&v)) {
        return formatDouble(*d);
    }
    return "NULL";
}

std::string toSqlLiteral(const Value& v) {
    if (const auto* s = std::get_if<std::string>(&v)) {
        return quoteText(*s);
    }
    return toString(v);
}

Value makeInt(std::int64_t v) { return Value{std::in_place_type<std::int64_t>, v}; }
Value makeText(std::string v) { return Value{std::in_place_type<std::string>, std::move(v)}; }
Value makeBool(bool v) { return Value{std::in_place_type<bool>, v}; }
Value makeDouble(double v) { return Value{std::in_place_type<double>, v}; }

}  // namespace lusql

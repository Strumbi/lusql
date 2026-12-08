#include "common/compare.h"

#include <cmath>
#include <compare>
#include <string>
#include <variant>

#include "lusql/error.h"

namespace lusql {

namespace {

// Primjenjuje operator na troznačni poredak. Unordered (NaN) daje True samo za Ne.
Tri applyOp(std::partial_ordering ord, CmpOp op) noexcept {
    if (ord == std::partial_ordering::unordered) {
        return toTri(op == CmpOp::Ne);
    }
    switch (op) {
    case CmpOp::Eq:
        return toTri(ord == 0);
    case CmpOp::Ne:
        return toTri(ord != 0);
    case CmpOp::Lt:
        return toTri(ord < 0);
    case CmpOp::Le:
        return toTri(ord <= 0);
    case CmpOp::Gt:
        return toTri(ord > 0);
    case CmpOp::Ge:
        return toTri(ord >= 0);
    }
    return Tri::Unknown; // nedostižno za valjane enum vrijednosti
}

} // namespace

bool comparable(Type l, Type r) noexcept {
    return l == r;
}

bool assignable(Type column, Type value) noexcept {
    return column == value || (column == Type::Double && value == Type::Integer);
}

Tri compare(const Value& l, CmpOp op, const Value& r) {
    if (isNull(l) || isNull(r)) {
        return Tri::Unknown;
    }
    const Type lt = *typeOf(l);
    const Type rt = *typeOf(r);
    if (!comparable(lt, rt)) {
        std::string detail = "cannot compare ";
        detail.append(typeName(lt));
        detail += " with ";
        detail.append(typeName(rt));
        throw errors::internal(detail);
    }

    std::partial_ordering ord = std::partial_ordering::unordered;
    switch (lt) {
    case Type::Integer:
        ord = std::get<std::int64_t>(l) <=> std::get<std::int64_t>(r);
        break;
    case Type::Text: {
        const int c = std::get<std::string>(l).compare(std::get<std::string>(r));
        ord = c <=> 0;
        break;
    }
    case Type::Boolean:
        ord = static_cast<int>(std::get<bool>(l)) <=> static_cast<int>(std::get<bool>(r));
        break;
    case Type::Double:
        ord = std::get<double>(l) <=> std::get<double>(r);
        break;
    }
    return applyOp(ord, op);
}

bool isIndexableKey(const Value& v) noexcept {
    if (isNull(v)) {
        return false;
    }
    const double* d = std::get_if<double>(&v);
    return d == nullptr || !std::isnan(*d);
}

std::string_view cmpOpSymbol(CmpOp op) noexcept {
    switch (op) {
    case CmpOp::Eq:
        return "=";
    case CmpOp::Ne:
        return "<>";
    case CmpOp::Lt:
        return "<";
    case CmpOp::Le:
        return "<=";
    case CmpOp::Gt:
        return ">";
    case CmpOp::Ge:
        return ">=";
    }
    return "?"; // nedostižno za valjane enum vrijednosti
}

CmpOp flip(CmpOp op) noexcept {
    switch (op) {
    case CmpOp::Lt:
        return CmpOp::Gt;
    case CmpOp::Gt:
        return CmpOp::Lt;
    case CmpOp::Le:
        return CmpOp::Ge;
    case CmpOp::Ge:
        return CmpOp::Le;
    case CmpOp::Eq:
    case CmpOp::Ne:
        return op;
    }
    return op; // nedostižno za valjane enum vrijednosti
}

} // namespace lusql

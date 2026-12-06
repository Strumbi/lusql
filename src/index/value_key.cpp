#include "index/value_key.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <variant>

#include "common/compare.h"
#include "lusql/error.h"

namespace lusql {

bool isIndexable(const Value& v) noexcept {
    if (isNull(v))
        return false;
    if (const double* d = std::get_if<double>(&v))
        return !std::isnan(*d);
    return true;
}

bool keyEquals(const Value& a, const Value& b) {
    if (a.index() != b.index())
        return false;
    return compare(a, CmpOp::Eq, b) == Tri::True;
}

bool keyLess(const Value& a, const Value& b) {
    if (a.index() != b.index())
        return a.index() < b.index();
    return compare(a, CmpOp::Lt, b) == Tri::True;
}

std::size_t keyHash(const Value& v) noexcept {
    std::size_t h = std::visit(
        [](const auto& x) -> std::size_t {
            using T = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<T, Null>) {
                return 0;
            } else if constexpr (std::is_same_v<T, double>) {
                double d = x;
                if (d == 0.0)
                    d = 0.0; // normalizira -0.0
                return std::hash<double>{}(d);
            } else {
                return std::hash<T>{}(x);
            }
        },
        v);
    const std::size_t idx = v.index();
    return h ^ (idx * static_cast<std::size_t>(0x9E3779B97F4A7C15ULL) + (h << 6) + (h >> 2));
}

void checkKeyType(Type t, const Value& v) {
    if (!isIndexable(v))
        return;
    auto vt = typeOf(v);
    if (vt && *vt == t)
        return;
    std::string got = vt ? std::string(typeName(*vt)) : std::string("NULL");
    throw errors::internal("index: key type mismatch: expected " + std::string(typeName(t)) +
                           ", got " + got);
}

} // namespace lusql

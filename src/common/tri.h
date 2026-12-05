#pragma once

#include <cstdint>
#include <iosfwd>
#include <string_view>

namespace lusql {

// Logička vrijednost s tri stanja (§2, "Logika s tri vrijednosti").
// UNKNOWN nastaje iz usporedbe s NULL-om; WHERE i JOIN ON propuštaju samo True.
enum class Tri : std::uint8_t { False, True, Unknown };

// AND: False ako je ijedna strana False; True samo ako su obje True; inače Unknown.
constexpr Tri triAnd(Tri a, Tri b) noexcept {
    if (a == Tri::False || b == Tri::False) {
        return Tri::False;
    }
    if (a == Tri::True && b == Tri::True) {
        return Tri::True;
    }
    return Tri::Unknown;
}

// OR: True ako je ijedna strana True; False samo ako su obje False; inače Unknown.
constexpr Tri triOr(Tri a, Tri b) noexcept {
    if (a == Tri::True || b == Tri::True) {
        return Tri::True;
    }
    if (a == Tri::False && b == Tri::False) {
        return Tri::False;
    }
    return Tri::Unknown;
}

// NOT: True <-> False, Unknown ostaje Unknown.
constexpr Tri triNot(Tri a) noexcept {
    switch (a) {
        case Tri::False:
            return Tri::True;
        case Tri::True:
            return Tri::False;
        case Tri::Unknown:
            return Tri::Unknown;
    }
    return Tri::Unknown;  // nedostižno za valjane enum vrijednosti
}

constexpr Tri toTri(bool b) noexcept { return b ? Tri::True : Tri::False; }

// Filter i JOIN ON propuštaju red samo ako je predikat True (Unknown se odbacuje).
constexpr bool isTrue(Tri t) noexcept { return t == Tri::True; }

// "TRUE", "FALSE" ili "UNKNOWN".
std::string_view triName(Tri t) noexcept;

std::ostream& operator<<(std::ostream& os, Tri t);

}  // namespace lusql

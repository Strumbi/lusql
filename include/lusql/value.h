#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "lusql/type.h"

namespace lusql {

// SQL NULL. Nema tip; svaka usporedba s NULL-om je UNKNOWN (vidi compare()).
struct Null {
    friend bool operator==(Null, Null) = default;
};

// Vrijednost jednog polja (§2). Redoslijed alternativa je fiksan:
// 0 = NULL, 1 = INTEGER, 2 = TEXT, 3 = BOOLEAN, 4 = DOUBLE.
// Napomena: operator== od std::variant je strukturna jednakost, samo za kontejnere i testove.
// SQL semantika usporedbe ide isključivo kroz compare().
using Value = std::variant<Null, std::int64_t, std::string, bool, double>;

// Red tablice ili rezultata; pozicija u vektoru odgovara poziciji stupca.
using Row = std::vector<Value>;

inline constexpr Null kNull{};

bool isNull(const Value& v) noexcept;

// Tip vrijednosti; NULL nema tip pa vraća nullopt.
std::optional<Type> typeOf(const Value& v) noexcept;

// Tekst za ispis rezultata: NULL, 42, sirovi tekst, TRUE/FALSE, 2.5 / 2.0.
std::string toString(const Value& v);

// SQL literal za plan i poruke: tekst u jednostrukim navodnicima s udvostručenim ',
// ostali tipovi kao toString().
std::string toSqlLiteral(const Value& v);

// Eksplicitni konstruktori (izbjegavaju dvosmislenost konverzija literala).
Value makeInt(std::int64_t v);
Value makeText(std::string v);
Value makeBool(bool v);
Value makeDouble(double v);

}  // namespace lusql

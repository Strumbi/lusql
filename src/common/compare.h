#pragma once

#include <cstdint>
#include <string_view>

#include "common/tri.h"
#include "lusql/type.h"
#include "lusql/value.h"

namespace lusql {

// Operatori usporedbe (§3: =, <>, <, <=, >, >=).
enum class CmpOp : std::uint8_t { Eq, Ne, Lt, Le, Gt, Ge };

// JEDINA usporedba vrijednosti u engineu (§2, §13).
// - Bilo koja strana NULL -> Unknown (provjerava se prije tipova; NULL = NULL je Unknown).
// - Nekompatibilni tipovi -> InternalError "internal error: cannot compare <L> with <R>"
//   (analyzer ih mora odbiti ranije, kroz comparable()).
// - INTEGER: numerički; TEXT: bajtno, leksikografski, case-sensitive; BOOLEAN: FALSE < TRUE;
//   DOUBLE: numerički, NaN je neusporediv (Ne -> True, ostali -> False).
Tri compare(const Value& l, CmpOp op, const Value& r);

// Smiju li se vrijednosti tipova l i r uspoređivati. Istinito samo za jednake tipove
// (INTEGER i DOUBLE se ne uspoređuju). Isto pravilo koristi analyzer (faza 8).
bool comparable(Type l, Type r) noexcept;

// "=", "<>", "<", "<=", ">", ">=".
std::string_view cmpOpSymbol(CmpOp op) noexcept;

// Operator za zamijenjene strane: a op b == b flip(op) a. Lt<->Gt, Le<->Ge, Eq i Ne ostaju.
CmpOp flip(CmpOp op) noexcept;

}  // namespace lusql

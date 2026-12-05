#pragma once

#include "common/ident.h"

#include <string>
#include <string_view>

namespace lusql {

// JEDINA funkcija preko koje catalog gradi ključeve za imena (tablica, stupaca, indeksa).
// Pravilo (korak 3.3): usporedba ne razlikuje velika i mala slova (ASCII fold, vidi
// common/ident.h), a u TableSchema::name, ColumnDef::name i IndexDef čuva se izvorni oblik.
// Usporedba bez alokacije ide preko identEquals, koji po definiciji daje isto što i
// nameKey(a) == nameKey(b).
inline std::string nameKey(std::string_view name) {
    return identKey(name);
}

} // namespace lusql

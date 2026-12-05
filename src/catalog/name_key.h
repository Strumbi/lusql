#pragma once

#include <string>
#include <string_view>

namespace lusql {

// JEDINA funkcija preko koje catalog uspoređuje imena (tablica, stupaca, indeksa).
// Do koraka 3.3 vraća ime nepromijenjeno (identitet); tada će zvati identKey.
inline std::string nameKey(std::string_view name) {
    return std::string(name);
}

} // namespace lusql

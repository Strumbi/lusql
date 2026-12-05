#pragma once

#include <string>
#include <string_view>

namespace lusql {

// Pravilo za imena tablica, stupaca i indeksa (§3, korak 3.3): usporedba ne razlikuje
// velika i mala slova, a izvorni oblik imena čuva se za ispis.
// Fold je samo ASCII (A–Z → a–z). Bajtovi >= 0x80 (npr. UTF-8 "Č") uspoređuju se doslovno:
// nema locale ni kolacije, pa "Č" i "č" nisu isto ime.

// A–Z → a–z, svi ostali bajtovi (i negativni `char`) ostaju nepromijenjeni.
constexpr char asciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

// Ključ za usporedbu/pretragu: ime s ASCII slovima pretvorenim u mala.
std::string identKey(std::string_view s);

// Isto kao identKey(a) == identKey(b), ali bez alokacije.
bool identEquals(std::string_view a, std::string_view b) noexcept;

} // namespace lusql

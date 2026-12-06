#pragma once

#include <span>
#include <string_view>

#include "sql/token.h"

namespace lusql {

// Jedan redak tablice rezerviranih riječi (korak 6.4).
struct KeywordEntry {
    std::string_view word; // kanonski oblik, VELIKA slova
    TokenKind kind;        // KwXxx ili ReservedUnsupported
    std::string_view
        feature; // za ReservedUnsupported: tekst za errors::unsupported ("GROUP BY"); inače ""
};

// Traži riječ bez obzira na velika i mala slova (identEquals); nullptr ako nije rezervirana.
const KeywordEntry* findKeyword(std::string_view word) noexcept;

// Cijela tablica, za testove i dokumentaciju.
std::span<const KeywordEntry> allKeywords() noexcept;

} // namespace lusql

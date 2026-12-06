#include "sql/keywords.h"

#include <array>

#include "common/ident.h"

namespace lusql {

namespace {

using K = TokenKind;

// Jedina tablica rezerviranih riječi u kodu (korak 6.4).
// Namjerno NISU rezervirane: imena tipova (parser prima bilo koji identifikator,
// pa "unknown type" javlja analyzer), HASH/BTREE, agregati (COUNT, SUM, AVG, MIN, MAX)
// te BY, KEY i ALL.
constexpr auto kKeywords = std::to_array<KeywordEntry>({
    // podržane (§4)
    {"SELECT", K::KwSelect, ""},
    {"FROM", K::KwFrom, ""},
    {"WHERE", K::KwWhere, ""},
    {"INSERT", K::KwInsert, ""},
    {"INTO", K::KwInto, ""},
    {"VALUES", K::KwValues, ""},
    {"UPDATE", K::KwUpdate, ""},
    {"SET", K::KwSet, ""},
    {"DELETE", K::KwDelete, ""},
    {"CREATE", K::KwCreate, ""},
    {"TABLE", K::KwTable, ""},
    {"DROP", K::KwDrop, ""},
    {"ALTER", K::KwAlter, ""},
    {"ADD", K::KwAdd, ""},
    {"COLUMN", K::KwColumn, ""},
    {"INDEX", K::KwIndex, ""},
    {"ON", K::KwOn, ""},
    {"USING", K::KwUsing, ""},
    {"IF", K::KwIf, ""},
    {"EXISTS", K::KwExists, ""},
    {"JOIN", K::KwJoin, ""},
    {"INNER", K::KwInner, ""},
    {"AS", K::KwAs, ""},
    {"AND", K::KwAnd, ""},
    {"OR", K::KwOr, ""},
    {"NOT", K::KwNot, ""},
    {"IS", K::KwIs, ""},
    {"BETWEEN", K::KwBetween, ""},
    {"NULL", K::KwNull, ""},
    {"TRUE", K::KwTrue, ""},
    {"FALSE", K::KwFalse, ""},
    // izvan opsega: parser baca errors::unsupported(feature, pos)
    {"GROUP", K::ReservedUnsupported, "GROUP BY"},
    {"HAVING", K::ReservedUnsupported, "HAVING"},
    {"ORDER", K::ReservedUnsupported, "ORDER BY"},
    {"LIMIT", K::ReservedUnsupported, "LIMIT"},
    {"OFFSET", K::ReservedUnsupported, "OFFSET"},
    {"DISTINCT", K::ReservedUnsupported, "DISTINCT"},
    {"LEFT", K::ReservedUnsupported, "outer join"},
    {"RIGHT", K::ReservedUnsupported, "outer join"},
    {"FULL", K::ReservedUnsupported, "outer join"},
    {"OUTER", K::ReservedUnsupported, "outer join"},
    {"CROSS", K::ReservedUnsupported, "CROSS JOIN"},
    {"NATURAL", K::ReservedUnsupported, "NATURAL JOIN"},
    {"UNION", K::ReservedUnsupported, "UNION"},
    {"INTERSECT", K::ReservedUnsupported, "INTERSECT"},
    {"EXCEPT", K::ReservedUnsupported, "EXCEPT"},
    {"PRIMARY", K::ReservedUnsupported, "PRIMARY KEY"},
    {"UNIQUE", K::ReservedUnsupported, "UNIQUE"},
    {"FOREIGN", K::ReservedUnsupported, "FOREIGN KEY"},
    {"REFERENCES", K::ReservedUnsupported, "FOREIGN KEY"},
    {"CHECK", K::ReservedUnsupported, "CHECK"},
    {"CONSTRAINT", K::ReservedUnsupported, "constraints"},
    {"DEFAULT", K::ReservedUnsupported, "DEFAULT"},
    {"VIEW", K::ReservedUnsupported, "views"},
    {"BEGIN", K::ReservedUnsupported, "transactions"},
    {"COMMIT", K::ReservedUnsupported, "transactions"},
    {"ROLLBACK", K::ReservedUnsupported, "transactions"},
    {"TRANSACTION", K::ReservedUnsupported, "transactions"},
    {"IN", K::ReservedUnsupported, "IN"},
    {"LIKE", K::ReservedUnsupported, "LIKE"},
    {"CASE", K::ReservedUnsupported, "CASE"},
});

} // namespace

const KeywordEntry* findKeyword(std::string_view word) noexcept {
    for (const auto& entry : kKeywords) {
        if (identEquals(word, entry.word)) {
            return &entry;
        }
    }
    return nullptr;
}

std::span<const KeywordEntry> allKeywords() noexcept {
    return kKeywords;
}

} // namespace lusql

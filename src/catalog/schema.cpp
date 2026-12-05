#include "catalog/schema.h"

#include "catalog/name_key.h"
#include "common/ident.h"

namespace lusql {

std::string_view indexKindName(IndexKind k) noexcept {
    switch (k) {
    case IndexKind::Hash:
        return "HASH";
    case IndexKind::BTree:
        return "BTREE";
    }
    return "?";
}

std::optional<std::size_t> TableSchema::columnIndex(std::string_view colName) const noexcept {
    // identEquals == (nameKey(a) == nameKey(b)), ali bez alokacije (pa nema try/catch).
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (identEquals(columns[i].name, colName)) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace lusql

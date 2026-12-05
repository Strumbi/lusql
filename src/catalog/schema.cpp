#include "catalog/schema.h"

#include "catalog/name_key.h"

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
    try {
        const std::string key = nameKey(colName);
        for (std::size_t i = 0; i < columns.size(); ++i) {
            if (nameKey(columns[i].name) == key) {
                return i;
            }
        }
    } catch (...) {
        // alokacija ključa nije uspjela; tretiraj kao "nema"
    }
    return std::nullopt;
}

} // namespace lusql

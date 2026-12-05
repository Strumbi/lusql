#pragma once

#include "lusql/type.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lusql {

// Stabilan identifikator tablice. Kreće od 1 i ne koristi se ponovno.
using TableId = std::uint32_t;
inline constexpr TableId kInvalidTableId = 0;

enum class IndexKind : std::uint8_t { Hash, BTree };

// "HASH" / "BTREE".
std::string_view indexKindName(IndexKind k) noexcept;

struct ColumnDef {
    std::string name;
    Type type;
    friend bool operator==(const ColumnDef&, const ColumnDef&) = default;
};

struct IndexDef {
    std::string name;
    std::string table;
    std::string column;
    IndexKind kind;
    friend bool operator==(const IndexDef&, const IndexDef&) = default;
};

// Samo metapodaci, bez redaka i vrijednosti.
struct TableSchema {
    TableId id = kInvalidTableId;
    std::string name;
    std::vector<ColumnDef> columns;
    std::vector<IndexDef> indexes; // po redoslijedu kreiranja

    // Pozicija stupca po imenu (usporedba kroz nameKey) ili nullopt.
    std::optional<std::size_t> columnIndex(std::string_view name) const noexcept;

    friend bool operator==(const TableSchema&, const TableSchema&) = default;
};

// parseType, ali baca errors::unknownType(spelling) (izvorni oblik) umjesto nullopt.
Type requireType(std::string_view spelling);

} // namespace lusql

// Zajedničke poruke i provjere ugovora StorageEngine-a (§7, korak 11c.2).
// InMemoryStorage i PersistentStorage bacaju ISTE greške bajt po bajt, jer korak 11c.6 pokreće isti
// test suite nad oba. Tekstovi su zaključani postojećim testovima; ne mijenjaju se.
#pragma once

#include "catalog/schema.h"
#include "common/rid.h"
#include "lusql/type.h"
#include "lusql/value.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace lusql::contract {

// "(page,slot)"
std::string ridText(RID r);

[[noreturn]] void unknownTable(TableId id);
[[noreturn]] void ridOutOfRange(RID rid, TableId id);
[[noreturn]] void ridDeleted(RID rid, TableId id);
[[noreturn]] void rowWidthMismatch(std::size_t got, TableId id, std::size_t width);
[[noreturn]] void typeMismatchAtColumn(std::size_t column);
[[noreturn]] void invalidTableId();
[[noreturn]] void tableExists(TableId id);
[[noreturn]] void tableNoColumns(TableId id);
[[noreturn]] void tableDroppedDuringScan(TableId id);
[[noreturn]] void indexExists(std::string_view name, TableId id);
[[noreturn]] void columnOutOfRange(std::size_t column, TableId id);
[[noreturn]] void unknownIndex(std::string_view name, TableId id);

// Širina i tipovi (NULL je dopušten svugdje); baca rowWidthMismatch / typeMismatchAtColumn.
void checkRow(std::span<const Type> types, TableId id, const Row& row);

} // namespace lusql::contract

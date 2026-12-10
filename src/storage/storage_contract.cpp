#include "storage/storage_contract.h"

#include "lusql/error.h"

namespace lusql::contract {

std::string ridText(RID r) {
    return "(" + std::to_string(r.page) + "," + std::to_string(r.slot) + ")";
}

void unknownTable(TableId id) {
    throw errors::internal("storage: unknown table id " + std::to_string(id));
}

void ridOutOfRange(RID rid, TableId id) {
    throw errors::internal("storage: rid " + ridText(rid) + " out of range in table " +
                           std::to_string(id));
}

void ridDeleted(RID rid, TableId id) {
    throw errors::internal("storage: rid " + ridText(rid) + " is deleted in table " +
                           std::to_string(id));
}

void rowWidthMismatch(std::size_t got, TableId id, std::size_t width) {
    throw errors::internal("storage: row has " + std::to_string(got) + " values, table " +
                           std::to_string(id) + " has " + std::to_string(width) + " columns");
}

void typeMismatchAtColumn(std::size_t column) {
    throw errors::internal("storage: type mismatch at column " + std::to_string(column));
}

void invalidTableId() {
    throw errors::internal("storage: invalid table id 0");
}

void tableExists(TableId id) {
    throw errors::internal("storage: table id " + std::to_string(id) + " already exists");
}

void tableNoColumns(TableId id) {
    throw errors::internal("storage: table " + std::to_string(id) + " has no columns");
}

void tableDroppedDuringScan(TableId id) {
    throw errors::internal("storage: table " + std::to_string(id) + " dropped during scan");
}

void indexExists(std::string_view name, TableId id) {
    throw errors::internal("storage: index " + std::string(name) + " already exists in table " +
                           std::to_string(id));
}

void columnOutOfRange(std::size_t column, TableId id) {
    throw errors::internal("storage: column " + std::to_string(column) + " out of range in table " +
                           std::to_string(id));
}

void unknownIndex(std::string_view name, TableId id) {
    throw errors::internal("storage: unknown index " + std::string(name) + " in table " +
                           std::to_string(id));
}

void checkRow(std::span<const Type> types, TableId id, const Row& row) {
    if (row.size() != types.size())
        rowWidthMismatch(row.size(), id, types.size());
    for (std::size_t i = 0; i < row.size(); ++i) {
        if (isNull(row[i]))
            continue;
        if (typeOf(row[i]) != types[i])
            typeMismatchAtColumn(i);
    }
}

} // namespace lusql::contract

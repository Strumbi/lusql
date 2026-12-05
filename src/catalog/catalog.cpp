#include "catalog/catalog.h"

#include "catalog/name_key.h"
#include "common/ident.h"
#include "lusql/error.h"

#include <utility>

namespace lusql {

TableId Catalog::createTable(std::string_view name, std::vector<ColumnDef> columns) {
    if (name.empty() || columns.empty()) {
        throw errors::internal("createTable: empty name or no columns");
    }
    for (const ColumnDef& c : columns) {
        if (c.name.empty()) {
            throw errors::internal("createTable: empty column name");
        }
    }
    std::string key = nameKey(name);
    if (tables_.count(key) != 0) {
        throw errors::tableExists(name);
    }
    for (std::size_t i = 1; i < columns.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (identEquals(columns[i].name, columns[j].name)) {
                throw errors::duplicateColumn(columns[i].name);
            }
        }
    }
    TableSchema schema;
    schema.id = nextTableId_;
    schema.name = std::string(name);
    schema.columns = std::move(columns);
    tables_.emplace(std::move(key), std::move(schema));
    return nextTableId_++;
}

TableSchema Catalog::dropTable(std::string_view name) {
    auto it = tables_.find(nameKey(name));
    if (it == tables_.end()) {
        throw errors::noSuchTable(name);
    }
    TableSchema removed = std::move(it->second);
    tables_.erase(it);
    return removed;
}

std::size_t Catalog::addColumn(std::string_view table, ColumnDef column) {
    if (column.name.empty()) {
        throw errors::internal("addColumn: empty column name");
    }
    auto it = tables_.find(nameKey(table));
    if (it == tables_.end()) {
        throw errors::noSuchTable(table);
    }
    if (it->second.columnIndex(column.name)) {
        throw errors::duplicateColumn(column.name);
    }
    it->second.columns.push_back(std::move(column));
    return it->second.columns.size() - 1;
}

IndexDef Catalog::createIndex(std::string_view indexName, std::string_view table,
                              std::string_view column, IndexKind kind) {
    if (indexName.empty()) {
        throw errors::internal("createIndex: empty index name");
    }
    auto it = tables_.find(nameKey(table));
    if (it == tables_.end()) {
        throw errors::noSuchTable(table);
    }
    TableSchema& schema = it->second;
    auto pos = schema.columnIndex(column);
    if (!pos) {
        throw errors::noSuchColumn(column);
    }
    for (const auto& [key, t] : tables_) {
        for (const IndexDef& ix : t.indexes) {
            if (identEquals(ix.name, indexName)) {
                throw errors::indexExists(indexName);
            }
        }
    }
    IndexDef def{std::string(indexName), schema.name, schema.columns[*pos].name, kind};
    schema.indexes.push_back(def);
    return def;
}

std::vector<IndexDef> Catalog::dropIndexesOf(std::string_view table) {
    auto it = tables_.find(nameKey(table));
    if (it == tables_.end()) {
        throw errors::noSuchTable(table);
    }
    std::vector<IndexDef> removed = std::move(it->second.indexes);
    it->second.indexes.clear();
    return removed;
}

const TableSchema& Catalog::getTable(std::string_view name) const {
    const TableSchema* t = findTable(name);
    if (t == nullptr) {
        throw errors::noSuchTable(name);
    }
    return *t;
}

const TableSchema* Catalog::findTable(std::string_view name) const noexcept {
    auto it = tables_.find(nameKey(name));
    return it == tables_.end() ? nullptr : &it->second;
}

bool Catalog::hasTable(std::string_view name) const noexcept {
    return findTable(name) != nullptr;
}

std::vector<std::string> Catalog::listTables() const {
    std::vector<std::string> names;
    names.reserve(tables_.size());
    for (const auto& [key, schema] : tables_) {
        names.push_back(schema.name);
    }
    return names;
}

std::vector<const TableSchema*> Catalog::tables() const {
    std::vector<const TableSchema*> out;
    out.reserve(tables_.size());
    for (const auto& [key, schema] : tables_) {
        out.push_back(&schema);
    }
    return out;
}

std::optional<std::size_t> Catalog::columnIndex(std::string_view table,
                                                std::string_view column) const {
    return getTable(table).columnIndex(column);
}

} // namespace lusql

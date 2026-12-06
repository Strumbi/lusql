#include "analyzer/scope.h"

#include <optional>
#include <utility>

#include "common/ident.h"
#include "lusql/error.h"

namespace lusql::analyzer {

std::size_t Scope::addTable(TableSchema schema, std::string qualifier) {
    for (const bound::BoundTableRef& t : tables_) {
        if (identEquals(t.qualifier, qualifier)) {
            throw errors::duplicateAlias(qualifier);
        }
    }
    tables_.push_back(bound::BoundTableRef{std::move(schema), std::move(qualifier)});
    return tables_.size() - 1;
}

bound::BoundColumn Scope::resolve(const ast::ColumnRef& ref, std::size_t visibleSlots) const {
    if (visibleSlots > tables_.size()) {
        throw errors::internal("scope: visible slots out of range");
    }

    if (ref.qualifier) {
        for (std::size_t slot = 0; slot < visibleSlots; ++slot) {
            const bound::BoundTableRef& t = tables_[slot];
            if (!identEquals(t.qualifier, *ref.qualifier)) {
                continue;
            }
            if (auto idx = t.schema.columnIndex(ref.name)) {
                return bound::BoundColumn{slot, *idx, t.schema.columns[*idx].type};
            }
            break; // kvalifikatori su jedinstveni, pa nema drugog kandidata
        }
        std::string written = *ref.qualifier;
        written += '.';
        written += ref.name;
        throw errors::noSuchColumn(written);
    }

    std::optional<bound::BoundColumn> found;
    for (std::size_t slot = 0; slot < visibleSlots; ++slot) {
        const TableSchema& s = tables_[slot].schema;
        if (auto idx = s.columnIndex(ref.name)) {
            if (found) {
                throw errors::ambiguousColumn(ref.name);
            }
            found = bound::BoundColumn{slot, *idx, s.columns[*idx].type};
        }
    }
    if (!found) {
        throw errors::noSuchColumn(ref.name);
    }
    return *found;
}

const bound::BoundTableRef& Scope::table(std::size_t slot) const {
    if (slot >= tables_.size()) {
        throw errors::internal("scope: slot out of range");
    }
    return tables_[slot];
}

std::vector<bound::BoundTableRef> Scope::release() noexcept {
    return std::exchange(tables_, {});
}

} // namespace lusql::analyzer

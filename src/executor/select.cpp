#include "executor/select.h"

#include <optional>
#include <string>
#include <utility>

#include "executor/build.h"
#include "executor/operator.h"
#include "lusql/error.h"

namespace lusql::executor {

std::vector<std::size_t> rowCountsOf(const bound::BoundSelect& s, StorageEngine& storage) {
    std::vector<std::size_t> counts;
    if (s.tables.size() < 2) {
        return counts;
    }
    counts.reserve(s.tables.size());
    for (const bound::BoundTableRef& t : s.tables) {
        counts.push_back(storage.rowCount(t.schema.id));
    }
    return counts;
}

SelectResult runSelect(const bound::BoundSelect& s, const planner::PlanNode& plan,
                       StorageEngine& storage) {
    SelectResult result;
    result.columns.reserve(s.output.size());
    for (const bound::OutputColumn& c : s.output) {
        result.columns.push_back(c.name);
    }

    OperatorPtr root = build(plan, storage);
    root->open();
    while (std::optional<Row> row = root->next()) {
        if (row->size() != result.columns.size()) {
            throw errors::internal("executor: result row has " + std::to_string(row->size()) +
                                   " values, expected " + std::to_string(result.columns.size()));
        }
        result.rows.push_back(std::move(*row));
    }
    root->close();
    return result;
}

} // namespace lusql::executor

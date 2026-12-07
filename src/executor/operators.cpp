#include "executor/operators.h"

#include <span>
#include <string>
#include <utility>

#include "common/tri.h"
#include "executor/eval.h"
#include "lusql/error.h"

namespace lusql::executor {

// ---------------------------------------------------------------------------
// Filter
// ---------------------------------------------------------------------------

Filter::Filter(OperatorPtr child, std::vector<const bound::BoundExpr*> conjuncts,
               planner::SlotLayout layout)
    : child_(std::move(child)), conjuncts_(std::move(conjuncts)), layout_(std::move(layout)) {
    if (!child_) {
        throw errors::internal("executor: Filter without child");
    }
    for (const bound::BoundExpr* c : conjuncts_) {
        if (c == nullptr) {
            throw errors::internal("executor: Filter with null conjunct");
        }
    }
}

void Filter::open() {
    open_ = false;
    child_->open();
    open_ = true;
}

std::optional<Row> Filter::next() {
    if (!open_) {
        throw errors::internal("executor: Filter::next() called before open()");
    }
    const std::span<const bound::BoundExpr* const> cs(conjuncts_);
    while (std::optional<Row> row = child_->next()) {
        if (isTrue(evalConjunction(cs, *row, layout_))) {
            return row;
        }
    }
    return std::nullopt;
}

void Filter::close() {
    open_ = false;
    child_->close();
}

// ---------------------------------------------------------------------------
// Project
// ---------------------------------------------------------------------------

Project::Project(OperatorPtr child, std::vector<std::size_t> positions)
    : child_(std::move(child)), positions_(std::move(positions)) {
    if (!child_) {
        throw errors::internal("executor: Project without child");
    }
}

void Project::open() {
    open_ = false;
    child_->open();
    open_ = true;
}

std::optional<Row> Project::next() {
    if (!open_) {
        throw errors::internal("executor: Project::next() called before open()");
    }
    std::optional<Row> in = child_->next();
    if (!in) {
        return std::nullopt;
    }
    Row out;
    out.reserve(positions_.size());
    for (const std::size_t p : positions_) {
        if (p >= in->size()) {
            throw errors::internal("executor: projection position " + std::to_string(p) +
                                   " out of range for row of " + std::to_string(in->size()) +
                                   " values");
        }
        // Ista pozicija se može tražiti više puta (SELECT a, a), pa se kopira.
        out.push_back((*in)[p]);
    }
    return out;
}

void Project::close() {
    open_ = false;
    child_->close();
}

} // namespace lusql::executor

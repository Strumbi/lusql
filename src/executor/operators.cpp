#include "executor/operators.h"

#include <iterator>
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

// ---------------------------------------------------------------------------
// NestedLoopJoin
// ---------------------------------------------------------------------------

NestedLoopJoin::NestedLoopJoin(OperatorPtr left, OperatorPtr right,
                               std::vector<const bound::BoundExpr*> conjuncts,
                               planner::SlotLayout layout, std::unique_ptr<OuterRowRef> outer)
    : left_(std::move(left)), right_(std::move(right)), conjuncts_(std::move(conjuncts)),
      layout_(std::move(layout)), outer_(std::move(outer)) {
    if (!left_ || !right_) {
        throw errors::internal("executor: NestedLoopJoin without child");
    }
    for (const bound::BoundExpr* c : conjuncts_) {
        if (c == nullptr) {
            throw errors::internal("executor: NestedLoopJoin with null conjunct");
        }
    }
}

void NestedLoopJoin::open() {
    // Ponovni open bez close(): prvo se počisti prethodno stanje.
    close();
    left_->open();
    open_ = true;
}

std::optional<Row> NestedLoopJoin::next() {
    if (!open_) {
        throw errors::internal("executor: NestedLoopJoin::next() called before open()");
    }
    const std::span<const bound::BoundExpr* const> cs(conjuncts_);
    for (;;) {
        if (!currentLeft_) {
            currentLeft_ = left_->next();
            if (!currentLeft_) {
                // Lijeva strana je gotova; desna se za prazan lijevi ulaz nikad ne otvara.
                return std::nullopt;
            }
            if (outer_) {
                outer_->row = &*currentLeft_;
            }
            right_->open();
            rightOpen_ = true;
        }
        while (std::optional<Row> r = right_->next()) {
            // Lijevi red se kopira jednom po paru, desni se premješta iza njega.
            Row joined;
            joined.reserve(currentLeft_->size() + r->size());
            joined.insert(joined.end(), currentLeft_->begin(), currentLeft_->end());
            joined.insert(joined.end(), std::make_move_iterator(r->begin()),
                          std::make_move_iterator(r->end()));
            if (isTrue(evalConjunction(cs, joined, layout_))) {
                return joined;
            }
        }
        right_->close();
        rightOpen_ = false;
        currentLeft_.reset();
        if (outer_) {
            outer_->row = nullptr;
        }
    }
}

void NestedLoopJoin::close() {
    open_ = false;
    if (rightOpen_) {
        rightOpen_ = false;
        right_->close();
    }
    currentLeft_.reset();
    if (outer_) {
        outer_->row = nullptr;
    }
    left_->close();
}

} // namespace lusql::executor

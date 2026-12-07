#include "planner/planner.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lusql/error.h"

namespace lusql::planner {

namespace {

void appendConjuncts(Conjuncts& out, const bound::BoundExpr* e) {
    if (e == nullptr) {
        return;
    }
    if (e->kind() == bound::BoundExprKind::And) {
        const auto& a = e->as<bound::BoundAnd>();
        appendConjuncts(out, a.left.get());
        appendConjuncts(out, a.right.get());
        return;
    }
    out.push_back(e);
}

void markSlots(const bound::BoundExpr& e, std::vector<bool>& out) {
    using bound::BoundExprKind;
    switch (e.kind()) {
    case BoundExprKind::Literal:
        return;
    case BoundExprKind::Column: {
        const std::size_t slot = e.as<bound::BoundColumnRef>().column.tableSlot;
        if (slot >= out.size()) {
            throw errors::internal("planner: column slot " + std::to_string(slot) +
                                   " out of range for " + std::to_string(out.size()) + " tables");
        }
        out[slot] = true;
        return;
    }
    case BoundExprKind::Compare: {
        const auto& c = e.as<bound::BoundCompare>();
        markSlots(*c.left, out);
        markSlots(*c.right, out);
        return;
    }
    case BoundExprKind::And: {
        const auto& a = e.as<bound::BoundAnd>();
        markSlots(*a.left, out);
        markSlots(*a.right, out);
        return;
    }
    case BoundExprKind::Or: {
        const auto& o = e.as<bound::BoundOr>();
        markSlots(*o.left, out);
        markSlots(*o.right, out);
        return;
    }
    case BoundExprKind::Not:
        markSlots(*e.as<bound::BoundNot>().operand, out);
        return;
    case BoundExprKind::IsNull:
        markSlots(*e.as<bound::BoundIsNull>().operand, out);
        return;
    case BoundExprKind::Between: {
        const auto& b = e.as<bound::BoundBetween>();
        markSlots(*b.operand, out);
        markSlots(*b.low, out);
        markSlots(*b.high, out);
        return;
    }
    }
}

// Redoslijed slotova u left-deep stablu (order[0] je krajnje lijevi scan).
// 9b.1: FROM redoslijed. Heuristika redoslijeda joina (9b.3) dolazi ovdje.
std::vector<std::size_t> chooseJoinOrder(const bound::BoundSelect& s,
                                         std::span<const std::size_t> /*rowCounts*/) {
    std::vector<std::size_t> order(s.tables.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    return order;
}

// Pristup tablici iz njezinih jednotabličnih konjunkata. Konjunkte koje pristup pokriva
// premješta u ScanAccess::consumed, a ostali ostaju u `filter` (rezidual).
// 9b.1: uvijek SeqScan. Odabir indeksa (9b.2) dolazi ovdje.
ScanAccess chooseAccess(const TableSchema& /*t*/, Conjuncts& /*filter*/) {
    return ScanAccess{};
}

std::unique_ptr<const ScanPlan> makeScan(const TableSchema& t, std::size_t slot,
                                         std::size_t slotCount, Conjuncts filter) {
    ScanAccess access = chooseAccess(t, filter);
    return std::make_unique<const ScanPlan>(slot, t.id, t.name, std::move(access),
                                            std::move(filter), SlotLayout::single(slotCount, slot));
}

} // namespace

Conjuncts splitConjuncts(const bound::BoundExpr* e) {
    Conjuncts out;
    appendConjuncts(out, e);
    return out;
}

std::vector<bool> referencedSlots(const bound::BoundExpr& e, std::size_t slotCount) {
    std::vector<bool> out(slotCount, false);
    markSlots(e, out);
    return out;
}

PlanPtr planSelect(const bound::BoundSelect& s, std::span<const std::size_t> rowCounts) {
    const std::size_t n = s.tables.size();
    if (n == 0 || s.joinConditions.size() + 1 != n) {
        throw errors::internal("planner: malformed SELECT (tables and join conditions)");
    }
    if (n >= 2 ? rowCounts.size() != n : rowCounts.size() > 1) {
        throw errors::internal("planner: expected " + std::to_string(n) + " row counts, got " +
                               std::to_string(rowCounts.size()));
    }

    const std::vector<std::size_t> order = chooseJoinOrder(s, rowCounts);
    if (order.size() != n) {
        throw errors::internal("planner: join order does not cover all tables");
    }
    // depth[slot] = pozicija slota u left-deep redoslijedu.
    std::vector<std::size_t> depth(n, n);
    for (std::size_t p = 0; p < n; ++p) {
        if (order[p] >= n || depth[order[p]] != n) {
            throw errors::internal("planner: join order is not a permutation of slots");
        }
        depth[order[p]] = p;
    }

    // 1. Skup konjunkata: ON uvjeti redom, zatim WHERE.
    Conjuncts all;
    for (const bound::BoundExprPtr& on : s.joinConditions) {
        appendConjuncts(all, on.get());
    }
    appendConjuncts(all, s.where.get());

    // 2. Dodjela: scanFilter po slotu, joinOn po poziciji u redoslijedu (0 se ne koristi).
    std::vector<Conjuncts> scanFilter(n);
    std::vector<Conjuncts> joinOn(n);
    for (const bound::BoundExpr* c : all) {
        const std::vector<bool> slots = referencedSlots(*c, n);
        std::size_t count = 0;
        std::size_t only = 0;
        std::size_t deepest = 0;
        for (std::size_t slot = 0; slot < n; ++slot) {
            if (slots[slot]) {
                ++count;
                only = slot;
                deepest = std::max(deepest, depth[slot]);
            }
        }
        if (count == 0) {
            scanFilter[order[0]].push_back(c);
        } else if (count == 1) {
            scanFilter[only].push_back(c);
        } else {
            joinOn[deepest].push_back(c);
        }
    }

    // 3. Left-deep stablo i layout spojenog reda.
    SlotLayout layout;
    layout.offset.assign(n, SlotLayout::kAbsent);
    layout.offset[order[0]] = 0;
    std::size_t width = s.tables[order[0]].schema.columns.size();
    PlanPtr cur = makeScan(s.tables[order[0]].schema, order[0], n, std::move(scanFilter[order[0]]));
    for (std::size_t p = 1; p < n; ++p) {
        const std::size_t slot = order[p];
        layout.offset[slot] = width;
        width += s.tables[slot].schema.columns.size();
        PlanPtr right = makeScan(s.tables[slot].schema, slot, n, std::move(scanFilter[slot]));
        cur = std::make_unique<const JoinPlan>(std::move(cur), std::move(right),
                                               std::move(joinOn[p]), layout);
    }

    // 4. Završni Project: stupci rezultata redoslijedom iz upita.
    std::vector<std::size_t> positions;
    std::vector<std::string> names;
    positions.reserve(s.output.size());
    names.reserve(s.output.size());
    bool identity = s.output.size() == width;
    for (const bound::OutputColumn& o : s.output) {
        const std::optional<std::size_t> pos = layout.position(o.source);
        if (!pos || *pos >= width) {
            throw errors::internal("planner: output column " + o.name + " is not in the plan");
        }
        identity = identity && *pos == positions.size();
        positions.push_back(*pos);
        names.push_back(o.name);
    }
    if (identity) {
        return cur;
    }
    return std::make_unique<const ProjectPlan>(std::move(cur), std::move(positions),
                                               std::move(names));
}

std::unique_ptr<const ScanPlan> planTableAccess(const TableSchema& t,
                                                const bound::BoundExpr* where) {
    Conjuncts filter = splitConjuncts(where);
    for (const bound::BoundExpr* c : filter) {
        (void)referencedSlots(*c, 1); // stupac izvan slota 0 -> internal
    }
    return makeScan(t, 0, 1, std::move(filter));
}

} // namespace lusql::planner

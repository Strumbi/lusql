#include "executor/eval.h"

#include <string>

#include "common/compare.h"
#include "lusql/error.h"

namespace lusql::executor {

namespace {

const Value& columnValue(const bound::BoundColumn& c, const Row& row,
                         const planner::SlotLayout& l) {
    const std::optional<std::size_t> pos = l.position(c);
    if (!pos) {
        throw errors::internal("executor: column #" + std::to_string(c.tableSlot) + "." +
                               std::to_string(c.columnIndex) + " is not in the row layout");
    }
    if (*pos >= row.size()) {
        throw errors::internal("executor: column position " + std::to_string(*pos) +
                               " out of range for row of " + std::to_string(row.size()) +
                               " values");
    }
    return row[*pos];
}

Value triToValue(Tri t) {
    switch (t) {
    case Tri::True:
        return makeBool(true);
    case Tri::False:
        return makeBool(false);
    case Tri::Unknown:
        return Value{kNull};
    }
    return Value{kNull}; // nedostižno za valjane enum vrijednosti
}

Tri valueToTri(const Value& v) {
    if (isNull(v)) {
        return Tri::Unknown;
    }
    if (const bool* b = std::get_if<bool>(&v)) {
        return toTri(*b);
    }
    throw errors::internal("executor: predicate operand is not BOOLEAN");
}

} // namespace

Value evalValue(const bound::BoundExpr& e, const Row& row, const planner::SlotLayout& l) {
    switch (e.kind()) {
    case bound::BoundExprKind::Literal:
        return e.as<bound::BoundLiteral>().value;
    case bound::BoundExprKind::Column:
        return columnValue(e.as<bound::BoundColumnRef>().column, row, l);
    case bound::BoundExprKind::Compare:
    case bound::BoundExprKind::And:
    case bound::BoundExprKind::Or:
    case bound::BoundExprKind::Not:
    case bound::BoundExprKind::IsNull:
    case bound::BoundExprKind::Between:
        return triToValue(evalPredicate(e, row, l));
    }
    throw errors::internal("executor: unknown expression kind");
}

Tri evalPredicate(const bound::BoundExpr& e, const Row& row, const planner::SlotLayout& l) {
    switch (e.kind()) {
    case bound::BoundExprKind::Literal:
        return valueToTri(e.as<bound::BoundLiteral>().value);
    case bound::BoundExprKind::Column:
        return valueToTri(columnValue(e.as<bound::BoundColumnRef>().column, row, l));
    case bound::BoundExprKind::Compare: {
        const auto& c = e.as<bound::BoundCompare>();
        return compare(evalValue(*c.left, row, l), c.op, evalValue(*c.right, row, l));
    }
    case bound::BoundExprKind::And: {
        const auto& a = e.as<bound::BoundAnd>();
        const Tri left = evalPredicate(*a.left, row, l);
        if (left == Tri::False) {
            return Tri::False;
        }
        return triAnd(left, evalPredicate(*a.right, row, l));
    }
    case bound::BoundExprKind::Or: {
        const auto& o = e.as<bound::BoundOr>();
        const Tri left = evalPredicate(*o.left, row, l);
        if (left == Tri::True) {
            return Tri::True;
        }
        return triOr(left, evalPredicate(*o.right, row, l));
    }
    case bound::BoundExprKind::Not:
        return triNot(evalPredicate(*e.as<bound::BoundNot>().operand, row, l));
    case bound::BoundExprKind::IsNull: {
        const auto& n = e.as<bound::BoundIsNull>();
        return toTri(isNull(evalValue(*n.operand, row, l)) != n.negated);
    }
    case bound::BoundExprKind::Between: {
        const auto& b = e.as<bound::BoundBetween>();
        const Value x = evalValue(*b.operand, row, l);
        const Tri in = triAnd(compare(x, CmpOp::Ge, evalValue(*b.low, row, l)),
                              compare(x, CmpOp::Le, evalValue(*b.high, row, l)));
        return b.negated ? triNot(in) : in;
    }
    }
    throw errors::internal("executor: unknown expression kind");
}

Tri evalConjunction(std::span<const bound::BoundExpr* const> cs, const Row& row,
                    const planner::SlotLayout& l) {
    Tri acc = Tri::True;
    for (const bound::BoundExpr* c : cs) {
        if (c == nullptr) {
            throw errors::internal("executor: null conjunct");
        }
        acc = triAnd(acc, evalPredicate(*c, row, l));
        if (acc == Tri::False) {
            return Tri::False;
        }
    }
    return acc;
}

} // namespace lusql::executor

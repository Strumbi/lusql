#include "planner/plan_printer.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/compare.h"
#include "lusql/error.h"
#include "lusql/value.h"

namespace lusql::planner {

namespace {

using bound::BoundExpr;
using bound::BoundExprKind;

// Prioriteti izraza (veći veže jače).
constexpr int kPrecOr = 1;
constexpr int kPrecAnd = 2;
constexpr int kPrecNot = 3;
constexpr int kPrecPredicate = 4;
constexpr int kPrecAtom = 5;

int precedence(const BoundExpr& e) noexcept {
    switch (e.kind()) {
    case BoundExprKind::Or:
        return kPrecOr;
    case BoundExprKind::And:
        return kPrecAnd;
    case BoundExprKind::Not:
        return kPrecNot;
    case BoundExprKind::Compare:
    case BoundExprKind::IsNull:
    case BoundExprKind::Between:
        return kPrecPredicate;
    case BoundExprKind::Literal:
    case BoundExprKind::Column:
        return kPrecAtom;
    }
    return kPrecAtom; // nedostižno za valjane enum vrijednosti
}

class Printer {
  public:
    explicit Printer(std::span<const bound::BoundTableRef> tables) noexcept : tables_(tables) {}

    std::string print(const PlanNode& root) {
        out_.clear();
        node(root, "", "");
        return std::move(out_);
    }

  private:
    // ownSlot: slot scana čiji se stupci ispisuju bez kvalifikatora; nullopt = svi kvalificirani.
    using Own = std::optional<std::size_t>;

    std::span<const bound::BoundTableRef> tables_;
    std::string out_;

    const bound::BoundTableRef& table(std::size_t slot) const {
        if (slot >= tables_.size()) {
            throw errors::internal("planner: plan printer has no table for slot " +
                                   std::to_string(slot));
        }
        return tables_[slot];
    }

    std::string columnName(const bound::BoundColumn& c, Own own) const {
        const bound::BoundTableRef& t = table(c.tableSlot);
        if (c.columnIndex >= t.schema.columns.size()) {
            throw errors::internal("planner: plan printer has no column " +
                                   std::to_string(c.columnIndex) + " in table " + t.schema.name);
        }
        const std::string& name = t.schema.columns[c.columnIndex].name;
        if (own && *own == c.tableSlot) {
            return name;
        }
        return t.qualifier + "." + name;
    }

    void expr(std::string& out, const BoundExpr& e, Own own, int minPrec) const {
        const bool paren = precedence(e) < minPrec;
        if (paren) {
            out += '(';
        }
        exprBody(out, e, own);
        if (paren) {
            out += ')';
        }
    }

    void exprBody(std::string& out, const BoundExpr& e, Own own) const {
        switch (e.kind()) {
        case BoundExprKind::Literal:
            out += toSqlLiteral(e.as<bound::BoundLiteral>().value);
            return;
        case BoundExprKind::Column:
            out += columnName(e.as<bound::BoundColumnRef>().column, own);
            return;
        case BoundExprKind::Compare: {
            const auto& c = e.as<bound::BoundCompare>();
            expr(out, *c.left, own, kPrecAtom);
            out += ' ';
            out += cmpOpSymbol(c.op);
            out += ' ';
            expr(out, *c.right, own, kPrecAtom);
            return;
        }
        case BoundExprKind::And: {
            const auto& a = e.as<bound::BoundAnd>();
            expr(out, *a.left, own, kPrecAnd);
            out += " AND ";
            expr(out, *a.right, own, kPrecAnd + 1);
            return;
        }
        case BoundExprKind::Or: {
            const auto& o = e.as<bound::BoundOr>();
            expr(out, *o.left, own, kPrecOr);
            out += " OR ";
            expr(out, *o.right, own, kPrecOr + 1);
            return;
        }
        case BoundExprKind::Not:
            out += "NOT ";
            expr(out, *e.as<bound::BoundNot>().operand, own, kPrecNot);
            return;
        case BoundExprKind::IsNull: {
            const auto& n = e.as<bound::BoundIsNull>();
            expr(out, *n.operand, own, kPrecAtom);
            out += n.negated ? " IS NOT NULL" : " IS NULL";
            return;
        }
        case BoundExprKind::Between: {
            const auto& b = e.as<bound::BoundBetween>();
            expr(out, *b.operand, own, kPrecAtom);
            out += b.negated ? " NOT BETWEEN " : " BETWEEN ";
            expr(out, *b.low, own, kPrecAtom);
            out += " AND ";
            expr(out, *b.high, own, kPrecAtom);
            return;
        }
        }
    }

    // Konjunkti spojeni s " AND "; uz više od jednog konjunkta OR/AND dobivaju zagrade.
    void conjuncts(std::string& out, const Conjuncts& cs, Own own) const {
        const int minPrec = cs.size() > 1 ? kPrecAnd + 1 : 0;
        for (std::size_t i = 0; i < cs.size(); ++i) {
            if (i > 0) {
                out += " AND ";
            }
            expr(out, *cs[i], own, minPrec);
        }
    }

    // Uvjet indeksa kad planer nije zabilježio pokrivene konjunkte (rekonstrukcija iz ključa).
    void accessCondition(std::string& out, const ScanPlan& s) const {
        const ScanAccess& a = s.access;
        const bound::BoundColumn col{s.slot, a.column, Type::Integer};
        const std::string name = columnName(col, s.slot);
        if (a.kind == Access::IndexEq) {
            out += name + " = " + toSqlLiteral(a.key);
            return;
        }
        const KeyRange& r = a.range;
        if (r.lo) {
            out += name + (r.loIncl ? " >= " : " > ") + toSqlLiteral(*r.lo);
        }
        if (r.hi) {
            if (r.lo) {
                out += " AND ";
            }
            out += name + (r.hiIncl ? " <= " : " < ") + toSqlLiteral(*r.hi);
        }
    }

    std::string scanLine(const ScanPlan& s) const {
        std::string line;
        const ScanAccess& a = s.access;
        switch (a.kind) {
        case Access::Seq:
            line = "SeqScan(" + s.tableName + ")";
            break;
        case Access::IndexEq:
        case Access::IndexRange:
            line = "IndexScan(" + s.tableName + ", " + a.index + ", ";
            if (a.consumed.empty()) {
                accessCondition(line, s);
            } else {
                conjuncts(line, a.consumed, s.slot);
            }
            line += ')';
            break;
        case Access::IndexParam: {
            const bound::BoundColumn col{s.slot, a.column, Type::Integer};
            line = "IndexScan(" + s.tableName + ", " + a.index + ", " + columnName(col, s.slot) +
                   " = " + columnName(a.outerColumn, std::nullopt) + ")";
            break;
        }
        }
        if (!s.filter.empty()) {
            line += " + Filter";
        }
        return line;
    }

    void child(const PlanNode& c, const std::string& prefix, bool last) {
        node(c, prefix + (last ? "└─ " : "├─ "), prefix + (last ? "   " : "│  "));
    }

    void node(const PlanNode& p, const std::string& linePrefix, const std::string& childPrefix) {
        out_ += linePrefix;
        switch (p.kind()) {
        case PlanKind::Scan:
            out_ += scanLine(p.as<ScanPlan>());
            out_ += '\n';
            return;
        case PlanKind::Join: {
            const auto& j = p.as<JoinPlan>();
            if (j.on.empty()) {
                out_ += "NestedLoopJoin(cross)\n";
            } else {
                out_ += "NestedLoopJoin(on: ";
                conjuncts(out_, j.on, std::nullopt);
                out_ += ")\n";
            }
            child(*j.left, childPrefix, false);
            child(*j.right, childPrefix, true);
            return;
        }
        case PlanKind::Project: {
            const auto& pr = p.as<ProjectPlan>();
            out_ += "Project([";
            for (std::size_t i = 0; i < pr.names.size(); ++i) {
                if (i > 0) {
                    out_ += ", ";
                }
                out_ += pr.names[i];
            }
            out_ += "])\n";
            child(*pr.child, childPrefix, true);
            return;
        }
        }
    }
};

} // namespace

std::string toString(const PlanNode& p, std::span<const bound::BoundTableRef> tables) {
    return Printer(tables).print(p);
}

std::string toString(const PlanNode& p, const TableSchema& t) {
    const std::vector<bound::BoundTableRef> tables{bound::BoundTableRef{t, t.name}};
    return toString(p, tables);
}

} // namespace lusql::planner

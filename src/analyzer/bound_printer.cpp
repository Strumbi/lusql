#include "analyzer/bound_printer.h"

#include <string>
#include <string_view>

#include "lusql/type.h"
#include "lusql/value.h"

namespace lusql::bound {

namespace {

void appendExpr(std::string& out, const BoundExpr& e);

void appendBinary(std::string& out, std::string_view head, const BoundExpr& l, const BoundExpr& r) {
    out += '(';
    out += head;
    out += ' ';
    appendExpr(out, l);
    out += ' ';
    appendExpr(out, r);
    out += ')';
}

void appendColumn(std::string& out, std::size_t slot, std::size_t column) {
    out += '#';
    out += std::to_string(slot);
    out += '.';
    out += std::to_string(column);
}

void appendExpr(std::string& out, const BoundExpr& e) {
    switch (e.kind()) {
    case BoundExprKind::Literal:
        out += toSqlLiteral(e.as<BoundLiteral>().value);
        return;
    case BoundExprKind::Column: {
        const BoundColumn& c = e.as<BoundColumnRef>().column;
        appendColumn(out, c.tableSlot, c.columnIndex);
        return;
    }
    case BoundExprKind::Compare: {
        const auto& c = e.as<BoundCompare>();
        appendBinary(out, cmpOpSymbol(c.op), *c.left, *c.right);
        return;
    }
    case BoundExprKind::And: {
        const auto& a = e.as<BoundAnd>();
        appendBinary(out, "AND", *a.left, *a.right);
        return;
    }
    case BoundExprKind::Or: {
        const auto& o = e.as<BoundOr>();
        appendBinary(out, "OR", *o.left, *o.right);
        return;
    }
    case BoundExprKind::Not:
        out += "(NOT ";
        appendExpr(out, *e.as<BoundNot>().operand);
        out += ')';
        return;
    case BoundExprKind::IsNull: {
        const auto& n = e.as<BoundIsNull>();
        out += n.negated ? "(IS NOT NULL " : "(IS NULL ";
        appendExpr(out, *n.operand);
        out += ')';
        return;
    }
    case BoundExprKind::Between: {
        const auto& b = e.as<BoundBetween>();
        out += b.negated ? "(NOT BETWEEN " : "(BETWEEN ";
        appendExpr(out, *b.operand);
        out += ' ';
        appendExpr(out, *b.low);
        out += ' ';
        appendExpr(out, *b.high);
        out += ')';
        return;
    }
    }
}

void appendWhere(std::string& out, const BoundExprPtr& where) {
    if (where) {
        out += " (WHERE ";
        appendExpr(out, *where);
        out += ')';
    }
}

void appendTableRef(std::string& out, std::size_t slot, const BoundTableRef& t) {
    out += "(#";
    out += std::to_string(slot);
    out += ' ';
    out += t.schema.name;
    out += " AS ";
    out += t.qualifier;
    out += ')';
}

void appendColumnDef(std::string& out, const ColumnDef& c) {
    out += '(';
    out += c.name;
    out += ' ';
    out += typeName(c.type);
    out += ')';
}

void appendSelect(std::string& out, const BoundSelect& s) {
    out += "(SELECT (OUTPUT";
    for (const OutputColumn& c : s.output) {
        out += " (";
        out += c.name;
        out += ' ';
        appendColumn(out, c.source.tableSlot, c.source.columnIndex);
        out += ' ';
        out += typeName(c.type);
        out += ')';
    }
    out += ") (FROM ";
    appendTableRef(out, 0, s.tables.front());
    out += ')';
    for (std::size_t i = 0; i < s.joinConditions.size(); ++i) {
        out += " (JOIN ";
        appendTableRef(out, i + 1, s.tables[i + 1]);
        out += ' ';
        appendExpr(out, *s.joinConditions[i]);
        out += ')';
    }
    appendWhere(out, s.where);
    out += ')';
}

} // namespace

std::string toString(const BoundExpr& e) {
    std::string out;
    appendExpr(out, e);
    return out;
}

std::string toString(const BoundStatement& s) {
    std::string out;
    switch (s.kind()) {
    case BoundStmtKind::CreateTable: {
        const auto& c = s.as<BoundCreateTable>();
        out += "(CREATE TABLE ";
        out += c.name;
        for (const ColumnDef& col : c.columns) {
            out += ' ';
            appendColumnDef(out, col);
        }
        out += ')';
        break;
    }
    case BoundStmtKind::DropTable: {
        const auto& d = s.as<BoundDropTable>();
        out += "(DROP TABLE ";
        out += d.name;
        if (!d.exists) {
            out += " NOOP";
        }
        out += ')';
        break;
    }
    case BoundStmtKind::AlterAddColumn: {
        const auto& a = s.as<BoundAlterAddColumn>();
        out += "(ALTER TABLE ";
        out += a.table.name;
        out += " ADD COLUMN ";
        appendColumnDef(out, a.column);
        out += ')';
        break;
    }
    case BoundStmtKind::CreateIndex: {
        const auto& c = s.as<BoundCreateIndex>();
        out += "(CREATE INDEX ";
        out += c.index;
        out += " ON ";
        out += c.table.name;
        out += " (";
        appendColumn(out, 0, c.column);
        out += ") USING ";
        out += indexKindName(c.indexKind);
        out += ')';
        break;
    }
    case BoundStmtKind::Insert: {
        const auto& ins = s.as<BoundInsert>();
        out += "(INSERT ";
        out += ins.table.name;
        out += " (VALUES";
        for (const auto& row : ins.rows) {
            out += " (";
            for (std::size_t i = 0; i < row.size(); ++i) {
                if (i != 0) {
                    out += ' ';
                }
                appendExpr(out, *row[i]);
            }
            out += ')';
        }
        out += "))";
        break;
    }
    case BoundStmtKind::Update: {
        const auto& u = s.as<BoundUpdate>();
        out += "(UPDATE ";
        out += u.table.name;
        out += " (SET";
        for (const BoundAssignment& a : u.assignments) {
            out += " (";
            appendColumn(out, 0, a.column);
            out += ' ';
            appendExpr(out, *a.value);
            out += ')';
        }
        out += ')';
        appendWhere(out, u.where);
        out += ')';
        break;
    }
    case BoundStmtKind::Delete: {
        const auto& d = s.as<BoundDelete>();
        out += "(DELETE ";
        out += d.table.name;
        appendWhere(out, d.where);
        out += ')';
        break;
    }
    case BoundStmtKind::Select:
        appendSelect(out, s.as<BoundSelect>());
        break;
    }
    return out;
}

} // namespace lusql::bound

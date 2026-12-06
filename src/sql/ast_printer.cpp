#include "sql/ast_printer.h"

#include <string_view>

#include "lusql/value.h"

namespace lusql::ast {

namespace {

void appendExpr(std::string& out, const Expr& e);

void appendBinary(std::string& out, std::string_view head, const Expr& l, const Expr& r) {
    out += '(';
    out += head;
    out += ' ';
    appendExpr(out, l);
    out += ' ';
    appendExpr(out, r);
    out += ')';
}

void appendColumnRef(std::string& out, const ColumnRef& c) {
    if (c.qualifier) {
        out += *c.qualifier;
        out += '.';
    }
    out += c.name;
}

void appendExpr(std::string& out, const Expr& e) {
    switch (e.kind()) {
    case ExprKind::Literal:
        out += toSqlLiteral(e.as<Literal>().value);
        return;
    case ExprKind::ColumnRef:
        appendColumnRef(out, e.as<ColumnRef>());
        return;
    case ExprKind::Compare: {
        const auto& c = e.as<Compare>();
        appendBinary(out, compareOpSymbol(c.op), *c.left, *c.right);
        return;
    }
    case ExprKind::And: {
        const auto& a = e.as<And>();
        appendBinary(out, "AND", *a.left, *a.right);
        return;
    }
    case ExprKind::Or: {
        const auto& o = e.as<Or>();
        appendBinary(out, "OR", *o.left, *o.right);
        return;
    }
    case ExprKind::Not:
        out += "(NOT ";
        appendExpr(out, *e.as<Not>().operand);
        out += ')';
        return;
    case ExprKind::IsNull: {
        const auto& n = e.as<IsNull>();
        out += n.negated ? "(IS NOT NULL " : "(IS NULL ";
        appendExpr(out, *n.operand);
        out += ')';
        return;
    }
    case ExprKind::Between: {
        const auto& b = e.as<Between>();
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

void appendColumnDef(std::string& out, const ColumnDef& c) {
    out += '(';
    out += c.name;
    out += ' ';
    out += c.typeName;
    out += ')';
}

// "tablica" ili "tablica alias"
void appendTableRef(std::string& out, const TableRef& t) {
    out += t.name;
    if (t.alias) {
        out += ' ';
        out += *t.alias;
    }
}

// " (WHERE e)" ili ništa
void appendWhere(std::string& out, const ExprPtr& where) {
    if (where) {
        out += " (WHERE ";
        appendExpr(out, *where);
        out += ')';
    }
}

std::string_view indexMethodName(IndexMethod m) noexcept {
    switch (m) {
    case IndexMethod::Hash:
        return "HASH";
    case IndexMethod::BTree:
        return "BTREE";
    }
    return "?"; // nedostižno za ispravnu vrijednost enuma
}

void appendStatement(std::string& out, const Statement& s) {
    switch (s.kind()) {
    case StmtKind::CreateTable: {
        const auto& c = s.as<CreateTable>();
        out += "(CREATE TABLE ";
        out += c.table;
        for (const ColumnDef& col : c.columns) {
            out += ' ';
            appendColumnDef(out, col);
        }
        out += ')';
        return;
    }
    case StmtKind::DropTable: {
        const auto& d = s.as<DropTable>();
        out += d.ifExists ? "(DROP TABLE IF EXISTS " : "(DROP TABLE ";
        out += d.table;
        out += ')';
        return;
    }
    case StmtKind::AlterAddColumn: {
        const auto& a = s.as<AlterAddColumn>();
        out += "(ALTER TABLE ";
        out += a.table;
        out += " ADD COLUMN ";
        appendColumnDef(out, a.column);
        out += ')';
        return;
    }
    case StmtKind::CreateIndex: {
        const auto& c = s.as<CreateIndex>();
        out += "(CREATE INDEX ";
        out += c.index;
        out += " ON ";
        out += c.table;
        out += " (";
        out += c.column;
        out += ") USING ";
        out += indexMethodName(c.method);
        out += ')';
        return;
    }
    case StmtKind::Insert: {
        const auto& ins = s.as<Insert>();
        out += "(INSERT ";
        out += ins.table;
        if (ins.columns) {
            out += " (COLUMNS";
            for (const std::string& col : *ins.columns) {
                out += ' ';
                out += col;
            }
            out += ')';
        }
        out += " (VALUES";
        for (const auto& row : ins.rows) {
            out += " (";
            bool first = true;
            for (const ExprPtr& v : row) {
                if (!first) {
                    out += ' ';
                }
                first = false;
                appendExpr(out, *v);
            }
            out += ')';
        }
        out += "))";
        return;
    }
    case StmtKind::Update: {
        const auto& u = s.as<Update>();
        out += "(UPDATE ";
        out += u.table;
        out += " (SET";
        for (const Assignment& a : u.assignments) {
            out += " (";
            out += a.column;
            out += ' ';
            appendExpr(out, *a.value);
            out += ')';
        }
        out += ')';
        appendWhere(out, u.where);
        out += ')';
        return;
    }
    case StmtKind::Delete: {
        const auto& d = s.as<Delete>();
        out += "(DELETE ";
        out += d.table;
        appendWhere(out, d.where);
        out += ')';
        return;
    }
    case StmtKind::Select: {
        const auto& sel = s.as<Select>();
        out += "(SELECT (";
        if (sel.star) {
            out += '*';
        } else {
            bool first = true;
            for (const auto& p : sel.projections) {
                if (!first) {
                    out += ' ';
                }
                first = false;
                appendColumnRef(out, *p);
            }
        }
        out += ") (FROM ";
        appendTableRef(out, sel.from);
        out += ')';
        for (const Join& j : sel.joins) {
            out += " (JOIN ";
            appendTableRef(out, j.table);
            out += ' ';
            appendExpr(out, *j.on);
            out += ')';
        }
        appendWhere(out, sel.where);
        out += ')';
        return;
    }
    }
}

} // namespace

std::string toString(const Expr& e) {
    std::string out;
    appendExpr(out, e);
    return out;
}

std::string toString(const Statement& s) {
    std::string out;
    appendStatement(out, s);
    return out;
}

} // namespace lusql::ast

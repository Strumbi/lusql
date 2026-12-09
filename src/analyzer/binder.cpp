#include "analyzer/binder.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "common/compare.h"
#include "common/ident.h"
#include "lusql/error.h"
#include "lusql/type.h"

namespace lusql::analyzer {

namespace {

using bound::BoundExprPtr;
using bound::ExprType;

std::string_view exprTypeName(const ExprType& t) noexcept {
    return t ? typeName(*t) : std::string_view("NULL");
}

CmpOp toCmpOp(ast::CompareOp op) noexcept {
    switch (op) {
    case ast::CompareOp::Eq:
        return CmpOp::Eq;
    case ast::CompareOp::NotEq:
        return CmpOp::Ne;
    case ast::CompareOp::Lt:
        return CmpOp::Lt;
    case ast::CompareOp::LtEq:
        return CmpOp::Le;
    case ast::CompareOp::Gt:
        return CmpOp::Gt;
    case ast::CompareOp::GtEq:
        return CmpOp::Ge;
    }
    return CmpOp::Eq; // nedostižno za valjane enum vrijednosti
}

// Netipizirani NULL je kompatibilan sa svime.
bool compatible(const ExprType& a, const ExprType& b) noexcept {
    return !a || !b || comparable(*a, *b);
}

void requireLogicalOperand(const bound::BoundExpr& e, std::string_view op) {
    if (e.type() && *e.type() != Type::Boolean) {
        std::string detail(op);
        detail += " operand must be BOOLEAN, got ";
        detail += typeName(*e.type());
        throw errors::typeMismatch(detail);
    }
}

// INSERT VALUES i UPDATE SET: netipizirani NULL ide svugdje, inače assignable(stupac, izraz).
void requireAssignable(const ColumnDef& column, const bound::BoundExpr& e) {
    if (e.type() && !assignable(column.type, *e.type())) {
        std::string detail = "cannot assign ";
        detail += typeName(*e.type());
        detail += " to ";
        detail += typeName(column.type);
        detail += " column ";
        detail += column.name;
        throw errors::typeMismatch(detail);
    }
}

std::string writtenName(const ast::ColumnRef& c) {
    if (!c.qualifier) {
        return c.name;
    }
    std::string out = *c.qualifier;
    out += '.';
    out += c.name;
    return out;
}

IndexKind toIndexKind(ast::IndexMethod m) noexcept {
    switch (m) {
    case ast::IndexMethod::Hash:
        return IndexKind::Hash;
    case ast::IndexMethod::BTree:
        return IndexKind::BTree;
    }
    return IndexKind::Hash; // nedostižno za valjane enum vrijednosti
}

} // namespace

BoundExprPtr bindExpr(const ast::Expr& e, const Scope& scope, std::size_t visibleSlots) {
    switch (e.kind()) {
    case ast::ExprKind::Literal:
        return std::make_unique<bound::BoundLiteral>(e.as<ast::Literal>().value);

    case ast::ExprKind::ColumnRef:
        return std::make_unique<bound::BoundColumnRef>(
            scope.resolve(e.as<ast::ColumnRef>(), visibleSlots));

    case ast::ExprKind::Compare: {
        const auto& c = e.as<ast::Compare>();
        BoundExprPtr l = bindExpr(*c.left, scope, visibleSlots);
        BoundExprPtr r = bindExpr(*c.right, scope, visibleSlots);
        const CmpOp op = toCmpOp(c.op);
        if (!compatible(l->type(), r->type())) {
            std::string detail(typeName(*l->type()));
            detail += ' ';
            detail += cmpOpSymbol(op);
            detail += ' ';
            detail += typeName(*r->type());
            throw errors::typeMismatch(detail);
        }
        return std::make_unique<bound::BoundCompare>(op, std::move(l), std::move(r));
    }

    case ast::ExprKind::And: {
        const auto& a = e.as<ast::And>();
        BoundExprPtr l = bindExpr(*a.left, scope, visibleSlots);
        BoundExprPtr r = bindExpr(*a.right, scope, visibleSlots);
        requireLogicalOperand(*l, "AND");
        requireLogicalOperand(*r, "AND");
        return std::make_unique<bound::BoundAnd>(std::move(l), std::move(r));
    }

    case ast::ExprKind::Or: {
        const auto& o = e.as<ast::Or>();
        BoundExprPtr l = bindExpr(*o.left, scope, visibleSlots);
        BoundExprPtr r = bindExpr(*o.right, scope, visibleSlots);
        requireLogicalOperand(*l, "OR");
        requireLogicalOperand(*r, "OR");
        return std::make_unique<bound::BoundOr>(std::move(l), std::move(r));
    }

    case ast::ExprKind::Not: {
        BoundExprPtr x = bindExpr(*e.as<ast::Not>().operand, scope, visibleSlots);
        requireLogicalOperand(*x, "NOT");
        return std::make_unique<bound::BoundNot>(std::move(x));
    }

    case ast::ExprKind::IsNull: {
        const auto& n = e.as<ast::IsNull>();
        BoundExprPtr x = bindExpr(*n.operand, scope, visibleSlots);
        return std::make_unique<bound::BoundIsNull>(std::move(x), n.negated);
    }

    case ast::ExprKind::Between: {
        const auto& b = e.as<ast::Between>();
        BoundExprPtr x = bindExpr(*b.operand, scope, visibleSlots);
        BoundExprPtr lo = bindExpr(*b.low, scope, visibleSlots);
        BoundExprPtr hi = bindExpr(*b.high, scope, visibleSlots);
        if (!compatible(x->type(), lo->type()) || !compatible(x->type(), hi->type()) ||
            !compatible(lo->type(), hi->type())) {
            std::string detail(exprTypeName(x->type()));
            detail += " BETWEEN ";
            detail += exprTypeName(lo->type());
            detail += " AND ";
            detail += exprTypeName(hi->type());
            throw errors::typeMismatch(detail);
        }
        return std::make_unique<bound::BoundBetween>(std::move(x), std::move(lo), std::move(hi),
                                                     b.negated);
    }
    }
    throw errors::internal("binder: unknown expression kind");
}

void requireBoolean(const bound::BoundExpr& e, std::string_view context) {
    if (e.type() && *e.type() != Type::Boolean) {
        std::string detail(context);
        detail += " must be BOOLEAN, got ";
        detail += typeName(*e.type());
        throw errors::typeMismatch(detail);
    }
}

TableSchema Binder::snapshot(std::string_view name) const {
    const TableSchema* s = catalog_.findTable(name);
    if (s == nullptr) {
        throw errors::noSuchTable(name);
    }
    return *s;
}

bound::BoundStmtPtr Binder::bind(const ast::Statement& stmt) const {
    switch (stmt.kind()) {
    case ast::StmtKind::Select:
        return bindSelect(stmt.as<ast::Select>());
    case ast::StmtKind::Delete:
        return bindDelete(stmt.as<ast::Delete>());
    case ast::StmtKind::Insert:
        return bindInsert(stmt.as<ast::Insert>());
    case ast::StmtKind::Update:
        return bindUpdate(stmt.as<ast::Update>());
    case ast::StmtKind::CreateTable:
        return bindCreateTable(stmt.as<ast::CreateTable>());
    case ast::StmtKind::DropTable:
        return bindDropTable(stmt.as<ast::DropTable>());
    case ast::StmtKind::AlterAddColumn:
        return bindAlterAddColumn(stmt.as<ast::AlterAddColumn>());
    case ast::StmtKind::CreateIndex:
        return bindCreateIndex(stmt.as<ast::CreateIndex>());
    }
    throw errors::internal("binder: unknown statement kind");
}

bound::BoundStmtPtr Binder::bindSelect(const ast::Select& s) const {
    // 1. Tablice u FROM/JOIN redoslijedu: postojanje, zatim jedinstvenost kvalifikatora.
    Scope scope;
    auto addRef = [&](const ast::TableRef& ref) {
        TableSchema schema = snapshot(ref.name);
        scope.addTable(std::move(schema), ref.alias ? *ref.alias : ref.name);
    };
    addRef(s.from);
    for (const ast::Join& j : s.joins) {
        addRef(j.table);
    }
    const std::size_t all = scope.size();

    // 2. Projekcije (vide sve tablice).
    std::vector<bound::OutputColumn> output;
    if (s.star) {
        for (std::size_t slot = 0; slot < all; ++slot) {
            const TableSchema& schema = scope.table(slot).schema;
            for (std::size_t i = 0; i < schema.columns.size(); ++i) {
                const ColumnDef& c = schema.columns[i];
                output.push_back(bound::OutputColumn{c.name, c.type, {slot, i, c.type}});
            }
        }
    } else {
        output.reserve(s.projections.size());
        for (const auto& p : s.projections) {
            bound::BoundColumn col = scope.resolve(*p, all);
            output.push_back(bound::OutputColumn{writtenName(*p), col.type, col});
        }
    }

    // 3. ON uvjeti redom; joins[i] vidi slotove 0..i+1.
    std::vector<BoundExprPtr> ons;
    ons.reserve(s.joins.size());
    for (std::size_t i = 0; i < s.joins.size(); ++i) {
        BoundExprPtr on = bindExpr(*s.joins[i].on, scope, i + 2);
        requireBoolean(*on, "ON");
        ons.push_back(std::move(on));
    }

    // 4. WHERE (vidi sve tablice).
    BoundExprPtr where;
    if (s.where) {
        where = bindExpr(*s.where, scope, all);
        requireBoolean(*where, "WHERE");
    }

    return std::make_unique<bound::BoundSelect>(scope.release(), std::move(ons), std::move(where),
                                                std::move(output));
}

bound::BoundStmtPtr Binder::bindCreateTable(const ast::CreateTable& c) const {
    // 1. Tablica ne smije postojati.
    if (catalog_.hasTable(c.table)) {
        throw errors::tableExists(c.table);
    }
    // 2. Stupci slijeva nadesno: prvo ponovljeno ime, pa nepoznat tip (isti redoslijed kao
    //    Catalog::createTable, tablica prije duplikata).
    std::vector<ColumnDef> columns;
    columns.reserve(c.columns.size());
    for (const ast::ColumnDef& col : c.columns) {
        for (const ColumnDef& prev : columns) {
            if (identEquals(prev.name, col.name)) {
                throw errors::duplicateColumn(col.name);
            }
        }
        columns.push_back(ColumnDef{col.name, requireType(col.typeName)});
    }
    return std::make_unique<bound::BoundCreateTable>(c.table, std::move(columns));
}

bound::BoundStmtPtr Binder::bindDropTable(const ast::DropTable& d) const {
    const TableSchema* s = catalog_.findTable(d.table);
    if (s == nullptr) {
        if (!d.ifExists) {
            throw errors::noSuchTable(d.table);
        }
        // IF EXISTS: no-op
        return std::make_unique<bound::BoundDropTable>(d.table, kInvalidTableId, false);
    }
    return std::make_unique<bound::BoundDropTable>(s->name, s->id, true);
}

bound::BoundStmtPtr Binder::bindAlterAddColumn(const ast::AlterAddColumn& a) const {
    // Tablica, ponovljeno ime, nepoznat tip (isti redoslijed kao Catalog::addColumn).
    TableSchema schema = snapshot(a.table);
    if (schema.columnIndex(a.column.name)) {
        throw errors::duplicateColumn(a.column.name);
    }
    ColumnDef column{a.column.name, requireType(a.column.typeName)};
    return std::make_unique<bound::BoundAlterAddColumn>(std::move(schema), std::move(column));
}

bound::BoundStmtPtr Binder::bindCreateIndex(const ast::CreateIndex& c) const {
    // Tablica, stupac, pa ime indeksa (isti redoslijed kao Catalog::createIndex).
    TableSchema schema = snapshot(c.table);
    const auto idx = schema.columnIndex(c.column);
    if (!idx) {
        throw errors::noSuchColumn(c.column);
    }
    // Ime indeksa je jedinstveno globalno, preko svih tablica.
    for (const TableSchema* t : catalog_.tables()) {
        for (const IndexDef& ix : t->indexes) {
            if (identEquals(ix.name, c.index)) {
                throw errors::indexExists(c.index);
            }
        }
    }
    return std::make_unique<bound::BoundCreateIndex>(c.index, std::move(schema), *idx,
                                                     toIndexKind(c.method));
}

bound::BoundStmtPtr Binder::bindInsert(const ast::Insert& ins) const {
    // 1. Tablica.
    TableSchema schema = snapshot(ins.table);
    const std::size_t width = schema.columns.size();

    // 2. Ciljni stupci: lista slijeva nadesno (nepoznat, pa ponovljen) ili svi redom.
    std::vector<std::size_t> targets;
    if (ins.columns) {
        std::vector<bool> seen(width, false);
        targets.reserve(ins.columns->size());
        for (const std::string& name : *ins.columns) {
            const auto idx = schema.columnIndex(name);
            if (!idx) {
                throw errors::noSuchColumn(name);
            }
            if (seen[*idx]) {
                throw errors::duplicateColumn(name);
            }
            seen[*idx] = true;
            targets.push_back(*idx);
        }
    } else {
        targets.reserve(width);
        for (std::size_t i = 0; i < width; ++i) {
            targets.push_back(i);
        }
    }

    // 3. Retci redom: broj vrijednosti, pa izrazi slijeva nadesno u praznom opsegu
    //    (referenca na stupac ne može biti razriješena) i provjera dodjele.
    // 4. Nenavedeni stupci dobivaju NULL; svaki red ima punu širinu, redoslijedom deklaracije.
    const Scope empty;
    std::vector<std::vector<BoundExprPtr>> rows;
    rows.reserve(ins.rows.size());
    for (const std::vector<ast::ExprPtr>& row : ins.rows) {
        if (row.size() != targets.size()) {
            throw errors::valueCount(targets.size(), row.size());
        }
        std::vector<BoundExprPtr> full(width);
        for (std::size_t i = 0; i < row.size(); ++i) {
            BoundExprPtr e = bindExpr(*row[i], empty, 0);
            requireAssignable(schema.columns[targets[i]], *e);
            full[targets[i]] = std::move(e);
        }
        for (BoundExprPtr& e : full) {
            if (!e) {
                e = std::make_unique<bound::BoundLiteral>(Value(kNull));
            }
        }
        rows.push_back(std::move(full));
    }

    return std::make_unique<bound::BoundInsert>(std::move(schema), std::move(rows));
}

bound::BoundStmtPtr Binder::bindUpdate(const ast::Update& u) const {
    // 1. Tablica (slot 0).
    Scope scope;
    scope.addTable(snapshot(u.table), u.table);
    const TableSchema& schema = scope.table(0).schema;

    // 2. Dodjele slijeva nadesno: stupac postoji, nije već dodijeljen, desna strana u opsegu
    //    tablice, pa provjera dodjele. Greška tipa ovdje pada prije vezanja WHERE-a.
    std::vector<bool> assigned(schema.columns.size(), false);
    std::vector<bound::BoundAssignment> assignments;
    assignments.reserve(u.assignments.size());
    for (const ast::Assignment& a : u.assignments) {
        const auto idx = schema.columnIndex(a.column);
        if (!idx) {
            throw errors::noSuchColumn(a.column);
        }
        if (assigned[*idx]) {
            throw errors::duplicateColumn(a.column);
        }
        assigned[*idx] = true;
        BoundExprPtr value = bindExpr(*a.value, scope, 1);
        requireAssignable(schema.columns[*idx], *value);
        assignments.push_back(bound::BoundAssignment{*idx, std::move(value)});
    }

    // 3. WHERE.
    BoundExprPtr where;
    if (u.where) {
        where = bindExpr(*u.where, scope, 1);
        requireBoolean(*where, "WHERE");
    }

    std::vector<bound::BoundTableRef> tables = scope.release();
    return std::make_unique<bound::BoundUpdate>(std::move(tables.front().schema),
                                                std::move(assignments), std::move(where));
}

bound::BoundStmtPtr Binder::bindDelete(const ast::Delete& d) const {
    Scope scope;
    scope.addTable(snapshot(d.table), d.table);

    BoundExprPtr where;
    if (d.where) {
        where = bindExpr(*d.where, scope, 1);
        requireBoolean(*where, "WHERE");
    }
    std::vector<bound::BoundTableRef> tables = scope.release();
    return std::make_unique<bound::BoundDelete>(std::move(tables.front().schema), std::move(where));
}

} // namespace lusql::analyzer

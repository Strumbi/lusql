#include "analyzer/binder.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "common/compare.h"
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

std::string writtenName(const ast::ColumnRef& c) {
    if (!c.qualifier) {
        return c.name;
    }
    std::string out = *c.qualifier;
    out += '.';
    out += c.name;
    return out;
}

const char* stmtKindName(ast::StmtKind k) noexcept {
    switch (k) {
    case ast::StmtKind::CreateTable:
        return "CreateTable";
    case ast::StmtKind::DropTable:
        return "DropTable";
    case ast::StmtKind::AlterAddColumn:
        return "AlterAddColumn";
    case ast::StmtKind::CreateIndex:
        return "CreateIndex";
    case ast::StmtKind::Insert:
        return "Insert";
    case ast::StmtKind::Update:
        return "Update";
    case ast::StmtKind::Delete:
        return "Delete";
    case ast::StmtKind::Select:
        return "Select";
    }
    return "?";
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
    case ast::StmtKind::CreateTable:
    case ast::StmtKind::DropTable:
    case ast::StmtKind::AlterAddColumn:
    case ast::StmtKind::CreateIndex:
    case ast::StmtKind::Insert:
    case ast::StmtKind::Update: {
        std::string detail = "binder: ";
        detail += stmtKindName(stmt.kind());
        detail += " not implemented";
        throw errors::internal(detail);
    }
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

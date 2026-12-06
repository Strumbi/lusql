#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "lusql/error.h"
#include "lusql/value.h"
#include "sql/ast.h"
#include "sql/ast_printer.h"
#include "sql/tokenizer.h"

namespace lusql {
namespace {

using namespace ast;

// ---- Gradnja čvorova (parsera još nema) ----

constexpr SourcePos kP{1, 1};

ExprPtr lit(Value v, SourcePos p = kP) {
    return std::make_unique<Literal>(std::move(v), p);
}
ExprPtr num(std::int64_t n) {
    return lit(makeInt(n));
}
ExprPtr str(std::string s) {
    return lit(makeText(std::move(s)));
}
ExprPtr boolean(bool b) {
    return lit(makeBool(b));
}
ExprPtr nul() {
    return lit(Value{kNull});
}
ExprPtr col(std::string name) {
    return std::make_unique<ColumnRef>(std::nullopt, std::move(name), kP);
}
ExprPtr col(std::string q, std::string name) {
    return std::make_unique<ColumnRef>(std::move(q), std::move(name), kP);
}
std::unique_ptr<const ColumnRef> proj(std::string name) {
    return std::make_unique<ColumnRef>(std::nullopt, std::move(name), kP);
}
std::unique_ptr<const ColumnRef> proj(std::string q, std::string name) {
    return std::make_unique<ColumnRef>(std::move(q), std::move(name), kP);
}
ExprPtr cmp(CompareOp op, ExprPtr l, ExprPtr r) {
    return std::make_unique<Compare>(op, std::move(l), std::move(r), kP);
}
ExprPtr eq(ExprPtr l, ExprPtr r) {
    return cmp(CompareOp::Eq, std::move(l), std::move(r));
}
ExprPtr land(ExprPtr l, ExprPtr r) {
    return std::make_unique<And>(std::move(l), std::move(r), kP);
}
ExprPtr lor(ExprPtr l, ExprPtr r) {
    return std::make_unique<Or>(std::move(l), std::move(r), kP);
}
ExprPtr lnot(ExprPtr o) {
    return std::make_unique<Not>(std::move(o), kP);
}
ExprPtr isNull(ExprPtr o, bool negated = false) {
    return std::make_unique<IsNull>(std::move(o), negated, kP);
}
ExprPtr between(ExprPtr o, ExprPtr lo, ExprPtr hi, bool negated = false) {
    return std::make_unique<Between>(std::move(o), std::move(lo), std::move(hi), negated, kP);
}

template <class... Es> std::vector<ExprPtr> exprs(Es... es) {
    std::vector<ExprPtr> v;
    (v.push_back(std::move(es)), ...);
    return v;
}

std::string show(const ExprPtr& e) {
    return ast::toString(*e);
}
std::string show(const StmtPtr& s) {
    return ast::toString(*s);
}

// ---- B2: advancePos ----

static_assert([] {
    SourcePos p{1, 1};
    advancePos(p, 'a');
    return p == SourcePos{1, 2};
}());
static_assert([] {
    SourcePos p{1, 1};
    advancePos(p, '\n');
    return p == SourcePos{2, 1};
}());
static_assert([] {
    SourcePos p{3, 5};
    advancePos(p, '\r');
    return p == SourcePos{3, 5};
}());
static_assert([] {
    SourcePos p{1, 1};
    advancePos(p, '\t');
    return p == SourcePos{1, 2};
}());
static_assert([] {
    SourcePos p{1, 1};
    advancePos(p, static_cast<char>(0xC4));
    return p == SourcePos{1, 2};
}());

TEST(AdvancePos, Rules) {
    SourcePos p{1, 1};
    advancePos(p, 'a');
    EXPECT_EQ(p, (SourcePos{1, 2}));
    advancePos(p, '\n');
    EXPECT_EQ(p, (SourcePos{2, 1}));
    advancePos(p, '\r');
    EXPECT_EQ(p, (SourcePos{2, 1}));
    advancePos(p, '\t');
    EXPECT_EQ(p, (SourcePos{2, 2}));
    advancePos(p, static_cast<char>(0xC4));
    EXPECT_EQ(p, (SourcePos{2, 3}));
}

// ---- B3: origin ----

struct Tk {
    std::string text;
    SourcePos pos;
};

void expectToks(const std::string& sql, SourcePos origin, const std::vector<Tk>& want) {
    const auto toks = tokenize(sql, origin);
    ASSERT_EQ(toks.size(), want.size() + 1) << sql;
    for (std::size_t i = 0; i < want.size(); ++i) {
        EXPECT_EQ(toks[i].text, want[i].text) << sql << " #" << i;
        EXPECT_EQ(toks[i].pos, want[i].pos) << sql << " #" << i;
    }
    EXPECT_EQ(toks.back().kind, TokenKind::Eof);
}

TEST(TokenizerOrigin, MultiLine) {
    const auto t = tokenize("a\nb", SourcePos{5, 7});
    ASSERT_EQ(t.size(), 3u);
    EXPECT_EQ(t[0].pos, (SourcePos{5, 7}));
    EXPECT_EQ(t[1].pos, (SourcePos{6, 1}));
    EXPECT_EQ(t[2].kind, TokenKind::Eof);
    EXPECT_EQ(t[2].pos, (SourcePos{6, 2}));
}

TEST(TokenizerOrigin, SingleLineColumnOffset) {
    const auto t = tokenize("x", SourcePos{3, 4});
    ASSERT_EQ(t.size(), 2u);
    EXPECT_EQ(t[0].pos, (SourcePos{3, 4}));
    EXPECT_EQ(t[1].pos, (SourcePos{3, 5}));
}

TEST(TokenizerOrigin, CrLfIsOneBreak) {
    const auto t = tokenize("a\r\nb", SourcePos{2, 3});
    ASSERT_EQ(t.size(), 3u);
    EXPECT_EQ(t[0].pos, (SourcePos{2, 3}));
    EXPECT_EQ(t[1].pos, (SourcePos{3, 1}));
}

TEST(TokenizerOrigin, MixedLineEndings) {
    expectToks("a\nb\r\nc", SourcePos{5, 7}, {{"a", {5, 7}}, {"b", {6, 1}}, {"c", {7, 1}}});
    const auto t = tokenize("a\nb\r\nc", SourcePos{5, 7});
    EXPECT_EQ(t.back().pos, (SourcePos{7, 2}));
}

TEST(TokenizerOrigin, ErrorUsesOrigin) {
    try {
        tokenize("  @", SourcePos{4, 10});
        FAIL() << "očekivan ParseError";
    } catch (const ParseError& e) {
        EXPECT_STREQ(e.what(), "parse error at line 4, column 12: unexpected character '@'");
        ASSERT_TRUE(e.pos().has_value());
        EXPECT_EQ(*e.pos(), (SourcePos{4, 12}));
    }
}

TEST(TokenizerOrigin, DefaultOriginSameAsExplicitOneOne) {
    const std::string sql = "SELECT a,\n  b FROM t";
    const auto a = tokenize(sql);
    const auto b = tokenize(sql, SourcePos{1, 1});
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].pos, b[i].pos);
        EXPECT_EQ(a[i].text, b[i].text);
        EXPECT_EQ(a[i].kind, b[i].kind);
    }
    EXPECT_EQ(a[0].pos, (SourcePos{1, 1}));
}

// ---- B5: AST API ----

TEST(AstApi, ExprPosAndKind) {
    const SourcePos p{7, 3};
    EXPECT_EQ(Literal(makeInt(1), p).pos(), p);
    const ExprPtr l = lit(makeInt(1), p);
    EXPECT_EQ(l->pos(), p);
    EXPECT_EQ(l->kind(), ExprKind::Literal);
    EXPECT_EQ(l->as<Literal>().value, Value{std::int64_t{1}});
}

TEST(AstApi, ExprKindsAndAs) {
    const ExprPtr c = col("u", "n");
    EXPECT_EQ(c->kind(), ExprKind::ColumnRef);
    EXPECT_EQ(c->as<ColumnRef>().qualifier, std::optional<std::string>("u"));
    EXPECT_EQ(c->as<ColumnRef>().name, "n");

    const ExprPtr cm = cmp(CompareOp::Lt, num(1), num(2));
    EXPECT_EQ(cm->kind(), ExprKind::Compare);
    EXPECT_EQ(cm->as<Compare>().op, CompareOp::Lt);

    const ExprPtr a = land(num(1), num(2));
    EXPECT_EQ(a->kind(), ExprKind::And);
    EXPECT_EQ(ast::toString(*a->as<And>().left), "1");

    const ExprPtr o = lor(num(1), num(2));
    EXPECT_EQ(o->kind(), ExprKind::Or);
    EXPECT_EQ(ast::toString(*o->as<Or>().right), "2");

    const ExprPtr n = lnot(num(1));
    EXPECT_EQ(n->kind(), ExprKind::Not);
    EXPECT_EQ(ast::toString(*n->as<Not>().operand), "1");

    const ExprPtr i = isNull(col("a"), true);
    EXPECT_EQ(i->kind(), ExprKind::IsNull);
    EXPECT_TRUE(i->as<IsNull>().negated);

    const ExprPtr b = between(col("a"), num(1), num(2), true);
    EXPECT_EQ(b->kind(), ExprKind::Between);
    EXPECT_TRUE(b->as<Between>().negated);
    EXPECT_EQ(ast::toString(*b->as<Between>().low), "1");
    EXPECT_EQ(ast::toString(*b->as<Between>().high), "2");
}

TEST(AstApi, StatementPosKindAndAs) {
    const SourcePos p{2, 5};
    std::vector<StmtPtr> all;
    all.push_back(std::make_unique<CreateTable>("t", std::vector<ColumnDef>{}, p));
    all.push_back(std::make_unique<DropTable>("t", false, p));
    all.push_back(std::make_unique<AlterAddColumn>("t", ColumnDef{"a", "INTEGER"}, p));
    all.push_back(std::make_unique<CreateIndex>("i", "t", "a", IndexMethod::Hash, p));
    all.push_back(
        std::make_unique<Insert>("t", std::nullopt, std::vector<std::vector<ExprPtr>>{}, p));
    all.push_back(std::make_unique<Update>("t", std::vector<Assignment>{}, nullptr, p));
    all.push_back(std::make_unique<Delete>("t", nullptr, p));
    all.push_back(std::make_unique<Select>(true, std::vector<std::unique_ptr<const ColumnRef>>{},
                                           TableRef{"t", std::nullopt}, std::vector<Join>{},
                                           nullptr, p));
    const std::vector<StmtKind> kinds{
        StmtKind::CreateTable, StmtKind::DropTable, StmtKind::AlterAddColumn, StmtKind::CreateIndex,
        StmtKind::Insert,      StmtKind::Update,    StmtKind::Delete,         StmtKind::Select};
    ASSERT_EQ(all.size(), kinds.size());
    for (std::size_t i = 0; i < all.size(); ++i) {
        EXPECT_EQ(all[i]->kind(), kinds[i]) << i;
        EXPECT_EQ(all[i]->pos(), p) << i;
    }
    EXPECT_EQ(all[0]->as<CreateTable>().table, "t");
    EXPECT_FALSE(all[1]->as<DropTable>().ifExists);
    EXPECT_EQ(all[2]->as<AlterAddColumn>().column.typeName, "INTEGER");
    EXPECT_EQ(all[3]->as<CreateIndex>().method, IndexMethod::Hash);
    EXPECT_FALSE(all[4]->as<Insert>().columns.has_value());
    EXPECT_EQ(all[5]->as<Update>().where, nullptr);
    EXPECT_EQ(all[6]->as<Delete>().where, nullptr);
    EXPECT_TRUE(all[7]->as<Select>().star);
}

TEST(AstApi, CompareOpSymbol) {
    EXPECT_EQ(compareOpSymbol(CompareOp::Eq), "=");
    EXPECT_EQ(compareOpSymbol(CompareOp::NotEq), "<>");
    EXPECT_EQ(compareOpSymbol(CompareOp::Lt), "<");
    EXPECT_EQ(compareOpSymbol(CompareOp::LtEq), "<=");
    EXPECT_EQ(compareOpSymbol(CompareOp::Gt), ">");
    EXPECT_EQ(compareOpSymbol(CompareOp::GtEq), ">=");
}

// ---- B6: nepromjenjivost ----

static_assert(!std::is_copy_constructible_v<ast::Expr>);
static_assert(!std::is_copy_constructible_v<ast::Statement>);
static_assert(!std::is_copy_assignable_v<ast::Expr>);
static_assert(!std::is_copy_assignable_v<ast::Statement>);
static_assert(!std::is_copy_constructible_v<ast::Literal>);
static_assert(!std::is_copy_constructible_v<ast::Select>);
static_assert(std::is_const_v<decltype(ast::Literal::value)>);
static_assert(std::is_const_v<decltype(ast::Compare::left)>);
static_assert(std::is_const_v<decltype(ast::Compare::right)>);
static_assert(std::is_same_v<decltype(ast::Compare::left), const std::unique_ptr<const ast::Expr>>);
static_assert(std::is_same_v<ast::ExprPtr, std::unique_ptr<const ast::Expr>>);
static_assert(std::is_const_v<decltype(ast::Select::from)>);
static_assert(std::is_const_v<decltype(ast::Insert::rows)>);
static_assert(std::is_const_v<decltype(ast::Between::negated)>);

// ---- B4: printer, izrazi (ugovor doslovno) ----

TEST(AstPrinterExpr, Contract) {
    EXPECT_EQ(show(isNull(col("a"))), "(IS NULL a)");
    EXPECT_EQ(show(isNull(col("a"), true)), "(IS NOT NULL a)");
    EXPECT_EQ(show(between(col("a"), num(1), num(10))), "(BETWEEN a 1 10)");
    EXPECT_EQ(show(between(col("a"), num(1), num(10), true)), "(NOT BETWEEN a 1 10)");
    EXPECT_EQ(show(lnot(between(col("a"), num(1), num(10)))), "(NOT (BETWEEN a 1 10))");
    EXPECT_EQ(show(lnot(isNull(col("a")))), "(NOT (IS NULL a))");
    EXPECT_EQ(show(lnot(eq(col("a"), num(1)))), "(NOT (= a 1))");
    EXPECT_EQ(show(lnot(cmp(CompareOp::NotEq, col("a"), num(1)))), "(NOT (<> a 1))");
    EXPECT_EQ(show(lor(col("a"), land(col("b"), col("c")))), "(OR a (AND b c))");
    EXPECT_EQ(show(lor(col("a"), land(col("b"), isNull(col("c"), true)))),
              "(OR a (AND b (IS NOT NULL c)))");
    EXPECT_EQ(show(land(lor(col("a"), col("b")), col("c"))), "(AND (OR a b) c)");
    EXPECT_EQ(show(land(land(col("a"), col("b")), col("c"))), "(AND (AND a b) c)");
    EXPECT_EQ(show(cmp(CompareOp::Gt, col("a"), num(-1))), "(> a -1)");
    EXPECT_EQ(show(eq(col("a"), num(5))), "(= a 5)");
    EXPECT_EQ(show(eq(str("it's"), col("n"))), "(= 'it''s' n)");
    EXPECT_EQ(show(eq(col("a"), nul())), "(= a NULL)");
}

TEST(AstPrinterExpr, AllCompareOperators) {
    EXPECT_EQ(show(cmp(CompareOp::Eq, col("a"), num(1))), "(= a 1)");
    EXPECT_EQ(show(cmp(CompareOp::NotEq, col("a"), num(1))), "(<> a 1)");
    EXPECT_EQ(show(cmp(CompareOp::Lt, col("a"), num(1))), "(< a 1)");
    EXPECT_EQ(show(cmp(CompareOp::LtEq, col("a"), num(1))), "(<= a 1)");
    EXPECT_EQ(show(cmp(CompareOp::Gt, col("a"), num(1))), "(> a 1)");
    EXPECT_EQ(show(cmp(CompareOp::GtEq, col("a"), num(1))), "(>= a 1)");
}

TEST(AstPrinterExpr, Literals) {
    EXPECT_EQ(show(boolean(true)), "TRUE");
    EXPECT_EQ(show(boolean(false)), "FALSE");
    EXPECT_EQ(show(nul()), "NULL");
    EXPECT_EQ(show(str("a'b''c")), "'a''b''''c'");
    EXPECT_EQ(show(str("x\ny")), "'x\ny'");
    EXPECT_EQ(show(str("")), "''");
}

TEST(AstPrinterExpr, NamesVerbatimNoCaseFolding) {
    EXPECT_EQ(show(col("MyCol")), "MyCol");
    EXPECT_EQ(show(col("U", "Name")), "U.Name");
}

// ---- B4: printer, naredbe ----

StmtPtr createTable(std::string t, std::vector<ColumnDef> cols) {
    return std::make_unique<CreateTable>(std::move(t), std::move(cols), kP);
}
StmtPtr insertInto(std::string t, std::optional<std::vector<std::string>> cols,
                   std::vector<std::vector<ExprPtr>> rows) {
    return std::make_unique<Insert>(std::move(t), std::move(cols), std::move(rows), kP);
}
StmtPtr select(std::vector<std::unique_ptr<const ColumnRef>> projs, TableRef from,
               std::vector<Join> joins, ExprPtr where) {
    const bool star = projs.empty();
    return std::make_unique<Select>(star, std::move(projs), std::move(from), std::move(joins),
                                    std::move(where), kP);
}

TEST(AstPrinterStmt, DdlContract) {
    EXPECT_EQ(show(createTable("t", {{"a", "INTEGER"}, {"b", "TEXT"}, {"c", "BOOLEAN"}})),
              "(CREATE TABLE t (a INTEGER) (b TEXT) (c BOOLEAN))");
    EXPECT_EQ(show(std::make_unique<DropTable>("t", false, kP)), "(DROP TABLE t)");
    EXPECT_EQ(show(std::make_unique<DropTable>("t", true, kP)), "(DROP TABLE IF EXISTS t)");
    EXPECT_EQ(show(std::make_unique<AlterAddColumn>("t", ColumnDef{"d", "INTEGER"}, kP)),
              "(ALTER TABLE t ADD COLUMN (d INTEGER))");
    EXPECT_EQ(show(std::make_unique<CreateIndex>("idx_t_a", "t", "a", IndexMethod::Hash, kP)),
              "(CREATE INDEX idx_t_a ON t (a) USING HASH)");
    EXPECT_EQ(show(std::make_unique<CreateIndex>("idx_t_b", "t", "b", IndexMethod::BTree, kP)),
              "(CREATE INDEX idx_t_b ON t (b) USING BTREE)");
}

TEST(AstPrinterStmt, InsertContract) {
    {
        std::vector<std::vector<ExprPtr>> rows;
        rows.push_back(exprs(num(1), str("a"), boolean(true)));
        rows.push_back(exprs(num(2), str("b"), nul()));
        EXPECT_EQ(show(insertInto("t", std::nullopt, std::move(rows))),
                  "(INSERT t (VALUES (1 'a' TRUE) (2 'b' NULL)))");
    }
    {
        std::vector<std::vector<ExprPtr>> rows;
        rows.push_back(exprs(num(3), str("c")));
        EXPECT_EQ(show(insertInto("t", std::vector<std::string>{"a", "b"}, std::move(rows))),
                  "(INSERT t (COLUMNS a b) (VALUES (3 'c')))");
    }
    {
        std::vector<std::vector<ExprPtr>> rows;
        rows.push_back(exprs(num(3), str("it's")));
        EXPECT_EQ(show(insertInto("t", std::vector<std::string>{"a", "b"}, std::move(rows))),
                  "(INSERT t (COLUMNS a b) (VALUES (3 'it''s')))");
    }
}

TEST(AstPrinterStmt, InsertEdgeShapes) {
    {
        std::vector<std::vector<ExprPtr>> rows;
        rows.push_back(exprs(num(1)));
        EXPECT_EQ(show(insertInto("t", std::vector<std::string>{}, std::move(rows))),
                  "(INSERT t (COLUMNS) (VALUES (1)))");
    }
    {
        std::vector<std::vector<ExprPtr>> rows;
        rows.emplace_back();
        EXPECT_EQ(show(insertInto("t", std::nullopt, std::move(rows))), "(INSERT t (VALUES ()))");
    }
}

TEST(AstPrinterStmt, CreateTableWithoutColumns) {
    EXPECT_EQ(show(createTable("t", {})), "(CREATE TABLE t)");
}

TEST(AstPrinterStmt, UpdateContract) {
    {
        std::vector<Assignment> asg;
        asg.push_back({"a", num(5)});
        asg.push_back({"b", str("x")});
        EXPECT_EQ(
            show(std::make_unique<Update>("t", std::move(asg), eq(col("c"), boolean(true)), kP)),
            "(UPDATE t (SET (a 5) (b 'x')) (WHERE (= c TRUE)))");
    }
    {
        std::vector<Assignment> asg;
        asg.push_back({"a", num(5)});
        EXPECT_EQ(
            show(std::make_unique<Update>("t", std::move(asg), eq(col("c"), boolean(true)), kP)),
            "(UPDATE t (SET (a 5)) (WHERE (= c TRUE)))");
    }
    {
        std::vector<Assignment> asg;
        asg.push_back({"a", num(5)});
        EXPECT_EQ(show(std::make_unique<Update>("t", std::move(asg), nullptr, kP)),
                  "(UPDATE t (SET (a 5)))");
    }
}

TEST(AstPrinterStmt, DeleteContract) {
    EXPECT_EQ(show(std::make_unique<Delete>("t", eq(col("a"), num(1)), kP)),
              "(DELETE t (WHERE (= a 1)))");
    EXPECT_EQ(show(std::make_unique<Delete>("t", nullptr, kP)), "(DELETE t)");
}

TEST(AstPrinterStmt, SelectContract) {
    EXPECT_EQ(show(select({}, {"t", std::nullopt}, {}, nullptr)), "(SELECT (*) (FROM t))");

    std::vector<std::unique_ptr<const ColumnRef>> ba;
    ba.push_back(proj("b"));
    ba.push_back(proj("a"));
    EXPECT_EQ(show(select(std::move(ba), {"t", std::nullopt}, {}, nullptr)),
              "(SELECT (b a) (FROM t))");

    std::vector<std::unique_ptr<const ColumnRef>> a;
    a.push_back(proj("a"));
    EXPECT_EQ(show(select(std::move(a), {"t", std::nullopt}, {},
                          land(cmp(CompareOp::Gt, col("a"), num(1)),
                               lor(eq(col("b"), str("x")), eq(col("c"), boolean(true)))))),
              "(SELECT (a) (FROM t) (WHERE (AND (> a 1) (OR (= b 'x') (= c TRUE)))))");
}

TEST(AstPrinterStmt, SelectJoinsContract) {
    {
        std::vector<std::unique_ptr<const ColumnRef>> p;
        p.push_back(proj("u", "name"));
        p.push_back(proj("c", "name"));
        std::vector<Join> js;
        js.push_back({TableRef{"cities", "c"}, eq(col("u", "city_id"), col("c", "id"))});
        EXPECT_EQ(show(select(std::move(p), {"users", "u"}, std::move(js),
                              cmp(CompareOp::Gt, col("u", "age"), num(20)))),
                  "(SELECT (u.name c.name) (FROM users u) (JOIN cities c (= u.city_id c.id)) "
                  "(WHERE (> u.age 20)))");
    }
    {
        std::vector<std::unique_ptr<const ColumnRef>> p;
        p.push_back(proj("u", "name"));
        p.push_back(proj("c", "name"));
        p.push_back(proj("o", "total"));
        std::vector<Join> js;
        js.push_back({TableRef{"cities", "c"}, eq(col("u", "city_id"), col("c", "id"))});
        js.push_back({TableRef{"orders", "o"}, eq(col("o", "user_id"), col("u", "id"))});
        EXPECT_EQ(show(select(std::move(p), {"users", "u"}, std::move(js), nullptr)),
                  "(SELECT (u.name c.name o.total) (FROM users u) "
                  "(JOIN cities c (= u.city_id c.id)) (JOIN orders o (= o.user_id u.id)))");
    }
}

TEST(AstPrinterStmt, AliasHasNoAsAndJoinNoInner) {
    // AS i INNER se ne bilježe u AST-u: isti čvorovi, isti ispis.
    std::vector<Join> js;
    js.push_back({TableRef{"cities", "c"}, eq(col("c", "id"), num(1))});
    EXPECT_EQ(show(select({}, {"users", "u"}, std::move(js), nullptr)),
              "(SELECT (*) (FROM users u) (JOIN cities c (= c.id 1)))");
}

TEST(AstPrinterStmt, NamesAndTypesVerbatim) {
    EXPECT_EQ(show(createTable("Users", {{"Id", "integer"}, {"nAme", "Text"}})),
              "(CREATE TABLE Users (Id integer) (nAme Text))");
    EXPECT_EQ(show(std::make_unique<AlterAddColumn>("T", ColumnDef{"D", "boolean"}, kP)),
              "(ALTER TABLE T ADD COLUMN (D boolean))");
}

TEST(AstPrinterStmt, SpacingNeverInsideParens) {
    const std::string s =
        show(select({}, {"t", std::nullopt}, {}, land(eq(col("a"), num(1)), isNull(col("b")))));
    EXPECT_EQ(s.find("( "), std::string::npos) << s;
    EXPECT_EQ(s.find(" )"), std::string::npos) << s;
    EXPECT_EQ(s.find("  "), std::string::npos) << s;
}

// ---- Expr::height() ----

TEST(AstHeight, LeavesAreOne) {
    EXPECT_EQ(num(1)->height(), 1u);
    EXPECT_EQ(nul()->height(), 1u);
    EXPECT_EQ(col("a")->height(), 1u);
    EXPECT_EQ(col("t", "a")->height(), 1u);
}

TEST(AstHeight, CompareIsTwo) {
    EXPECT_EQ(eq(col("a"), num(1))->height(), 2u);
}

TEST(AstHeight, BinaryTakesMaximumOfChildren) {
    // lijevo dijete visine 2, desno 1
    EXPECT_EQ(land(eq(col("a"), num(1)), col("b"))->height(), 3u);
    // lijevo dijete visine 1, desno 2
    EXPECT_EQ(land(col("b"), eq(col("a"), num(1)))->height(), 3u);
    // lijevo 2, desno 3
    EXPECT_EQ(lor(eq(col("a"), num(1)), land(col("b"), eq(col("c"), num(2))))->height(), 4u);
    EXPECT_EQ(lor(land(col("b"), eq(col("c"), num(2))), eq(col("a"), num(1)))->height(), 4u);
}

TEST(AstHeight, NotAndIsNullAddOne) {
    EXPECT_EQ(lnot(col("x"))->height(), 2u);
    EXPECT_EQ(isNull(col("x"))->height(), 2u);
    EXPECT_EQ(isNull(col("x"), true)->height(), 2u);
    EXPECT_EQ(lnot(eq(col("a"), num(1)))->height(), 3u);
    EXPECT_EQ(isNull(lnot(eq(col("a"), num(1))))->height(), 4u);
}

TEST(AstHeight, BetweenTakesMaximumOfThreeChildren) {
    EXPECT_EQ(between(col("a"), num(1), num(2))->height(), 2u);
    // najviše dijete je operand
    EXPECT_EQ(between(lnot(col("a")), num(1), num(2))->height(), 3u);
    // najviše dijete je low
    EXPECT_EQ(between(col("a"), lnot(num(1)), num(2))->height(), 3u);
    // najviše dijete je high, i to dvostruko dublje od ostalih
    EXPECT_EQ(between(col("a"), num(1), lnot(lnot(num(2))), true)->height(), 4u);
}

} // namespace
} // namespace lusql

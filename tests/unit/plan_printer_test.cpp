// Ispis plana (faza 9, korak 9b.5): usporedba TOČNOG stringa. Format je iz §6 i §14:
// Filter je gol (bez predikata), alias se ne ispisuje, retci završavaju s '\n'.

#include <gtest/gtest.h>

#include "planner_test_util.h"

using namespace lusql;
using namespace lusql::testutil;
using namespace lusql::planner;

namespace {

class PrinterTest : public ::testing::Test {
  protected:
    Catalog cat = makeFixtureCatalog();

    std::string plan(std::string_view sql) { return planSql(cat, sql).print(); }

    // users u (slot 0), cities c (slot 1) kao tablice bound naredbe.
    std::vector<bound::BoundTableRef> tables() const {
        return {bound::BoundTableRef{cat.getTable("users"), "u"},
                bound::BoundTableRef{cat.getTable("cities"), "c"}};
    }

    static std::unique_ptr<const ScanPlan> seqScan(const TableSchema& t, std::size_t slot,
                                                   std::size_t n) {
        return std::make_unique<const ScanPlan>(slot, t.id, t.name, ScanAccess{}, Conjuncts{},
                                                SlotLayout::single(n, slot));
    }

    // Join(users, cities) s danim `on`; vraća ispis.
    std::string joinPrint(const Conjuncts& on) {
        const auto t = tables();
        SlotLayout l;
        l.offset = {0, 4};
        JoinPlan j(seqScan(t[0].schema, 0, 2), seqScan(t[1].schema, 1, 2), on, l);
        return toString(j, t);
    }

    // Samo dio nakon "on: " do kraja prvog retka (bez ")").
    std::string onText(const Conjuncts& on) {
        const std::string s = joinPrint(on);
        const std::string head = "NestedLoopJoin(on: ";
        const std::size_t nl = s.find('\n');
        EXPECT_EQ(s.rfind(head, 0), 0U) << s;
        return s.substr(head.size(), nl - head.size() - 1);
    }
};

} // namespace

// --- scan ----------------------------------------------------------------------

TEST_F(PrinterTest, SeqScanIsBareNameWithNewline) {
    EXPECT_EQ(plan("SELECT * FROM users"), "SeqScan(users)\n");
}

TEST_F(PrinterTest, SeqScanWithResidualPrintsBareFilterWithoutPredicate) {
    EXPECT_EQ(plan("SELECT * FROM users WHERE name = 'Ada'"), "SeqScan(users) + Filter\n");
    EXPECT_EQ(plan("SELECT * FROM users WHERE age > 30 AND name = 'x'"),
              "SeqScan(users) + Filter\n");
    EXPECT_EQ(plan("SELECT * FROM users WHERE 1 = 2"), "SeqScan(users) + Filter\n");
}

TEST_F(PrinterTest, FilterNeverShowsPredicateText) {
    const std::string s = plan("SELECT * FROM users WHERE name = 'Ada' AND age > 30");
    EXPECT_EQ(s.find("Filter("), std::string::npos) << s;
    EXPECT_EQ(s.find("Ada"), std::string::npos) << s;
}

TEST_F(PrinterTest, ProjectOverSeqScan) {
    EXPECT_EQ(plan("SELECT name FROM users"), "Project([name])\n└─ SeqScan(users)\n");
    EXPECT_EQ(plan("SELECT age, id FROM users WHERE id = 1"),
              "Project([age, id])\n└─ SeqScan(users) + Filter\n");
}

// --- join i stablo ---------------------------------------------------------------

TEST_F(PrinterTest, CrossJoinWhenOnIsEmpty) {
    EXPECT_EQ(plan("SELECT * FROM users u JOIN cities c ON TRUE"), "NestedLoopJoin(cross)\n"
                                                                   "├─ SeqScan(users) + Filter\n"
                                                                   "└─ SeqScan(cities)\n");
}

TEST_F(PrinterTest, CrossJoinDirect) {
    EXPECT_EQ(joinPrint({}), "NestedLoopJoin(cross)\n├─ SeqScan(users)\n└─ SeqScan(cities)\n");
}

TEST_F(PrinterTest, TwoTableJoin) {
    EXPECT_EQ(plan("SELECT * FROM users u JOIN cities c ON u.city_id = c.id"),
              "NestedLoopJoin(on: u.city_id = c.id)\n"
              "├─ SeqScan(users)\n"
              "└─ SeqScan(cities)\n");
}

TEST_F(PrinterTest, ThreeTableTreeHasExactPrefixes) {
    EXPECT_EQ(plan("SELECT u.name, c.name, o.total FROM users u JOIN cities c ON u.city_id = c.id "
                   "JOIN orders o ON o.user_id = u.id"),
              "Project([u.name, c.name, o.total])\n"
              "└─ NestedLoopJoin(on: o.user_id = u.id)\n"
              "   ├─ NestedLoopJoin(on: u.city_id = c.id)\n"
              "   │  ├─ SeqScan(users)\n"
              "   │  └─ SeqScan(cities)\n"
              "   └─ SeqScan(orders)\n");
}

TEST_F(PrinterTest, ThreeTableTreeWithoutProjectAndWithFilters) {
    EXPECT_EQ(plan("SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                   "JOIN orders o ON o.user_id = u.id WHERE c.name = 'Split'"),
              "NestedLoopJoin(on: o.user_id = u.id)\n"
              "├─ NestedLoopJoin(on: u.city_id = c.id)\n"
              "│  ├─ SeqScan(users)\n"
              "│  └─ SeqScan(cities) + Filter\n"
              "└─ SeqScan(orders)\n");
}

TEST_F(PrinterTest, EveryLineEndsWithNewlineAndNoTrailingBlankLine) {
    const std::string s = plan("SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    ASSERT_FALSE(s.empty());
    EXPECT_EQ(s.back(), '\n');
    EXPECT_EQ(s.find("\n\n"), std::string::npos);
}

TEST_F(PrinterTest, SelfJoinPrintsTwoIdenticalLinesWithoutAlias) {
    const std::string s = plan("SELECT * FROM users a JOIN users b ON a.id = b.id");
    EXPECT_EQ(s, "NestedLoopJoin(on: a.id = b.id)\n"
                 "├─ SeqScan(users)\n"
                 "└─ SeqScan(users)\n");
}

// --- ručno izgrađeni IndexScanovi ---------------------------------------------------

TEST_F(PrinterTest, IndexEqScanFromConsumedConjunct) {
    auto p = planSql(cat, "SELECT * FROM users WHERE id = 1000");
    ScanAccess a;
    a.kind = Access::IndexEq;
    a.index = "idx_users_id";
    a.column = 0;
    a.key = makeInt(1000);
    a.consumed = {p.select().where.get()};
    ScanPlan s(0, p.select().tables[0].schema.id, "users", a, {}, SlotLayout::single(1, 0));
    EXPECT_EQ(toString(s, p.select().tables), "IndexScan(users, idx_users_id, id = 1000)\n");
}

TEST_F(PrinterTest, IndexEqScanReconstructedFromKeyWhenConsumedEmpty) {
    const TableSchema& users = cat.getTable("users");
    ScanAccess a;
    a.kind = Access::IndexEq;
    a.index = "idx_users_id";
    a.column = 0;
    a.key = makeInt(1000);
    ScanPlan s(0, users.id, "users", a, {}, SlotLayout::single(1, 0));
    EXPECT_EQ(toString(s, users), "IndexScan(users, idx_users_id, id = 1000)\n");
}

TEST_F(PrinterTest, IndexEqScanWithResidualAppendsBareFilter) {
    const TableSchema& users = cat.getTable("users");
    auto resid = cmp(CmpOp::Eq, col(0, 1, Type::Text), lit(makeText("Ada")));
    ScanAccess a;
    a.kind = Access::IndexEq;
    a.index = "idx_users_id";
    a.column = 0;
    a.key = makeInt(1000);
    ScanPlan s(0, users.id, "users", a, {resid.get()}, SlotLayout::single(1, 0));
    EXPECT_EQ(toString(s, users), "IndexScan(users, idx_users_id, id = 1000) + Filter\n");
}

TEST_F(PrinterTest, IndexParamScanInsideJoin) {
    auto p = planSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& sel = p.select();
    ScanAccess a;
    a.kind = Access::IndexParam;
    a.index = "idx_cities_id";
    a.column = 0;
    a.outerPos = 3;
    a.outerColumn = bound::BoundColumn{0, 3, Type::Integer};
    SlotLayout l;
    l.offset = {0, 4};
    PlanPtr left = std::make_unique<const ScanPlan>(
        0, sel.tables[0].schema.id, "users", ScanAccess{}, Conjuncts{}, SlotLayout::single(2, 0));
    PlanPtr right = std::make_unique<const ScanPlan>(1, sel.tables[1].schema.id, "cities", a,
                                                     Conjuncts{}, SlotLayout::single(2, 1));
    JoinPlan j(std::move(left), std::move(right), splitConjuncts(sel.joinConditions[0].get()), l);
    EXPECT_EQ(toString(j, sel.tables), "NestedLoopJoin(on: u.city_id = c.id)\n"
                                       "├─ SeqScan(users)\n"
                                       "└─ IndexScan(cities, idx_cities_id, id = u.city_id)\n");
}

TEST_F(PrinterTest, RangeScanLinesFromKeyRangeWhenConsumedEmpty) {
    const TableSchema& users = cat.getTable("users");
    auto build = [&](KeyRange r) {
        ScanAccess a;
        a.kind = Access::IndexRange;
        a.index = "idx_users_age";
        a.column = 2;
        a.range = std::move(r);
        return toString(ScanPlan(0, users.id, "users", a, {}, SlotLayout::single(1, 0)), users);
    };
    EXPECT_EQ(build({makeInt(30), std::nullopt, false, false}),
              "IndexScan(users, idx_users_age, age > 30)\n");
    EXPECT_EQ(build({makeInt(30), std::nullopt, true, false}),
              "IndexScan(users, idx_users_age, age >= 30)\n");
    EXPECT_EQ(build({std::nullopt, makeInt(40), false, false}),
              "IndexScan(users, idx_users_age, age < 40)\n");
    EXPECT_EQ(build({makeInt(30), makeInt(40), true, true}),
              "IndexScan(users, idx_users_age, age >= 30 AND age <= 40)\n");
}

// §6 (docs/lusql-zahtjevi.md, retci 172-176): ručno izgrađen plan mora dati točno taj primjer.
TEST_F(PrinterTest, Section6ExampleMatchesRequirementsDocument) {
    auto p =
        planSql(cat, "SELECT name FROM users u JOIN orders o ON u.id = o.user_id WHERE age > 30");
    const auto& sel = p.select();
    ScanAccess a;
    a.kind = Access::IndexRange;
    a.index = "idx_users_age";
    a.column = 2;
    a.range.lo = makeInt(30);
    a.consumed = {sel.where.get()}; // age > 30
    SlotLayout jl;
    jl.offset = {0, 4};
    PlanPtr left = std::make_unique<const ScanPlan>(0, sel.tables[0].schema.id, "users", a,
                                                    Conjuncts{}, SlotLayout::single(2, 0));
    PlanPtr right = std::make_unique<const ScanPlan>(
        1, sel.tables[1].schema.id, "orders", ScanAccess{}, Conjuncts{}, SlotLayout::single(2, 1));
    PlanPtr join = std::make_unique<const JoinPlan>(
        std::move(left), std::move(right), splitConjuncts(sel.joinConditions[0].get()), jl);
    ProjectPlan root(std::move(join), {1}, {"name"});
    EXPECT_EQ(toString(root, sel.tables), "Project([name])\n"
                                          "└─ NestedLoopJoin(on: u.id = o.user_id)\n"
                                          "   ├─ IndexScan(users, idx_users_age, age > 30)\n"
                                          "   └─ SeqScan(orders)\n");
}

// §6 end-to-end: SQL -> binder -> planer (9b.2 + 9b.3) -> printer, bez ručno građenog plana.
// Jedini ulaz je BTREE indeks idx_users_age na age; ispis mora biti znak-po-znak primjer iz §6.
TEST_F(PrinterTest, Section6ExampleEndToEndFromSqlMatchesRequirementsDocument) {
    cat.createIndex("idx_users_age", "users", "age", IndexKind::BTree);
    auto p =
        planSql(cat, "SELECT name FROM users u JOIN orders o ON u.id = o.user_id WHERE age > 30");
    EXPECT_EQ(p.print(), "Project([name])\n"
                         "└─ NestedLoopJoin(on: u.id = o.user_id)\n"
                         "   ├─ IndexScan(users, idx_users_age, age > 30)\n"
                         "   └─ SeqScan(orders)\n");
}

// Isti upit bez indeksa ili s HASH indeksom na age: raspon ne smije na indeks (SeqScan + Filter).
TEST_F(PrinterTest, Section6QueryWithoutBTreeIndexFallsBackToSeqScanAndFilter) {
    const std::string expected = "Project([name])\n"
                                 "└─ NestedLoopJoin(on: u.id = o.user_id)\n"
                                 "   ├─ SeqScan(users) + Filter\n"
                                 "   └─ SeqScan(orders)\n";
    const std::string sql =
        "SELECT name FROM users u JOIN orders o ON u.id = o.user_id WHERE age > 30";
    EXPECT_EQ(plan(sql), expected);
    cat.createIndex("idx_users_age", "users", "age", IndexKind::Hash);
    EXPECT_EQ(plan(sql), expected);
}

// --- izrazi ------------------------------------------------------------------------

TEST_F(PrinterTest, MultipleConjunctsAreJoinedWithAnd) {
    auto a = cmp(CmpOp::Eq, col(0, 3), col(1, 0));
    auto b = cmp(CmpOp::Gt, col(0, 2), col(1, 0));
    EXPECT_EQ(onText({a.get(), b.get()}), "u.city_id = c.id AND u.age > c.id");
}

TEST_F(PrinterTest, OrConjunctGetsParensOnlyWhenMoreThanOneConjunct) {
    auto o = orE(cmp(CmpOp::Eq, col(0, 0), col(1, 0)), cmp(CmpOp::Eq, col(0, 3), col(1, 0)));
    auto b = cmp(CmpOp::Gt, col(0, 2), litInt(1));
    EXPECT_EQ(onText({o.get()}), "u.id = c.id OR u.city_id = c.id");
    EXPECT_EQ(onText({o.get(), b.get()}), "(u.id = c.id OR u.city_id = c.id) AND u.age > 1");
}

TEST_F(PrinterTest, PrecedenceAndOrNot) {
    // (a AND b) OR c  ->  bez zagrada
    auto e1 = orE(andE(cmp(CmpOp::Eq, col(0, 0), litInt(1)), cmp(CmpOp::Eq, col(1, 0), litInt(2))),
                  cmp(CmpOp::Eq, col(0, 0), col(1, 0)));
    EXPECT_EQ(onText({e1.get()}), "u.id = 1 AND c.id = 2 OR u.id = c.id");
    // a AND (b OR c) kao operand NOT-a: NOT (...)
    auto e2 = notE(orE(cmp(CmpOp::Eq, col(0, 0), litInt(1)), cmp(CmpOp::Eq, col(1, 0), litInt(2))));
    EXPECT_EQ(onText({e2.get()}), "NOT (u.id = 1 OR c.id = 2)");
    // NOT nad predikatom: bez zagrada
    auto e3 = notE(cmp(CmpOp::Eq, col(0, 0), col(1, 0)));
    EXPECT_EQ(onText({e3.get()}), "NOT u.id = c.id");
    // desno dijete OR istog prioriteta čuva stablo: a OR (b OR c)
    auto e4 = orE(cmp(CmpOp::Eq, col(0, 0), litInt(1)),
                  orE(cmp(CmpOp::Eq, col(0, 0), litInt(2)), cmp(CmpOp::Eq, col(0, 0), litInt(3))));
    EXPECT_EQ(onText({e4.get()}), "u.id = 1 OR (u.id = 2 OR u.id = 3)");
    // lijevo dijete istog prioriteta: bez zagrada
    auto e5 = orE(orE(cmp(CmpOp::Eq, col(0, 0), litInt(1)), cmp(CmpOp::Eq, col(0, 0), litInt(2))),
                  cmp(CmpOp::Eq, col(0, 0), litInt(3)));
    EXPECT_EQ(onText({e5.get()}), "u.id = 1 OR u.id = 2 OR u.id = 3");
    // OR unutar AND-a (kao jedan konjunkt nije moguć): AND desno dijete istog prioriteta
    auto e6 =
        orE(cmp(CmpOp::Eq, col(0, 0), litInt(1)),
            andE(cmp(CmpOp::Eq, col(0, 0), litInt(2)),
                 andE(cmp(CmpOp::Eq, col(0, 0), litInt(3)), cmp(CmpOp::Eq, col(0, 0), litInt(4)))));
    EXPECT_EQ(onText({e6.get()}), "u.id = 1 OR u.id = 2 AND (u.id = 3 AND u.id = 4)");
}

TEST_F(PrinterTest, IsNullAndIsNotNull) {
    auto n = isNullE(col(0, 2));
    auto nn = isNullE(col(0, 2), true);
    EXPECT_EQ(onText({n.get()}), "u.age IS NULL");
    EXPECT_EQ(onText({nn.get()}), "u.age IS NOT NULL");
}

TEST_F(PrinterTest, BetweenAndNotBetween) {
    auto b = betweenE(col(0, 2), litInt(18), litInt(65));
    auto nb = betweenE(col(0, 2), litInt(18), litInt(65), true);
    EXPECT_EQ(onText({b.get()}), "u.age BETWEEN 18 AND 65");
    EXPECT_EQ(onText({nb.get()}), "u.age NOT BETWEEN 18 AND 65");
}

TEST_F(PrinterTest, BetweenInsideAndKeepsReadableText) {
    auto nb = betweenE(col(0, 2), litInt(1), litInt(2), true);
    auto b = cmp(CmpOp::Eq, col(0, 0), col(1, 0));
    EXPECT_EQ(onText({nb.get(), b.get()}), "u.age NOT BETWEEN 1 AND 2 AND u.id = c.id");
}

TEST_F(PrinterTest, LiteralWithApostropheIsDoubled) {
    auto e = cmp(CmpOp::Eq, col(0, 1, Type::Text), lit(makeText("it's")));
    EXPECT_EQ(onText({e.get()}), "u.name = 'it''s'");
}

TEST_F(PrinterTest, LiteralKindsAndOperators) {
    auto a = cmp(CmpOp::Ne, col(0, 2), litNull());
    auto b = cmp(CmpOp::Le, col(0, 2), lit(makeDouble(2.5)));
    auto c = cmp(CmpOp::Ge, col(0, 2), litInt(-3));
    auto d = cmp(CmpOp::Lt, col(0, 2), litInt(0));
    EXPECT_EQ(onText({a.get()}), "u.age <> NULL");
    EXPECT_EQ(onText({b.get()}), "u.age <= 2.5");
    EXPECT_EQ(onText({c.get()}), "u.age >= -3");
    EXPECT_EQ(onText({d.get()}), "u.age < 0");
}

TEST_F(PrinterTest, QualifierIsAliasAsWrittenInQuery) {
    EXPECT_EQ(plan("SELECT * FROM users x JOIN cities y ON x.city_id = y.id"),
              "NestedLoopJoin(on: x.city_id = y.id)\n"
              "├─ SeqScan(users)\n"
              "└─ SeqScan(cities)\n");
    EXPECT_EQ(plan("SELECT * FROM users JOIN cities ON users.city_id = cities.id"),
              "NestedLoopJoin(on: users.city_id = cities.id)\n"
              "├─ SeqScan(users)\n"
              "└─ SeqScan(cities)\n");
}

TEST_F(PrinterTest, SlotOrColumnOutOfRangeThrowsInternal) {
    auto badSlot = cmp(CmpOp::Eq, col(5, 0), litInt(1));
    EXPECT_INTERNAL_WITH(joinPrint({badSlot.get()}), "planner:");
    auto badCol = cmp(CmpOp::Eq, col(1, 9), litInt(1));
    EXPECT_INTERNAL_WITH(joinPrint({badCol.get()}), "planner:");
}

// --- DML preopterećenje ----------------------------------------------------------------

TEST_F(PrinterTest, DmlOverloadWithoutAndWithWhere) {
    const TableSchema& users = cat.getTable("users");
    auto del = bindSql(cat, "DELETE FROM users WHERE name = 'Ada'");
    const auto& d = del->as<bound::BoundDelete>();
    auto withWhere = planTableAccess(users, d.where.get());
    EXPECT_EQ(toString(*withWhere, users), "SeqScan(users) + Filter\n");
    auto all = planTableAccess(users, nullptr);
    EXPECT_EQ(toString(*all, users), "SeqScan(users)\n");
}

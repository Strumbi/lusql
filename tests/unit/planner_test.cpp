// Planer (faza 9, korak 9b.1): splitConjuncts, referencedSlots, dodjela konjunkata, rowCounts,
// Project i invarijante konstruktora plan.h. Bez storagea: planer prima brojeve redaka kao ulaz.
// 9b.2 (odabir indeksa) i 9b.3 (redoslijed joina) nisu implementirani: svi scanovi su Seq,
// redoslijed je FROM redoslijed.

#include <gtest/gtest.h>

#include <limits>

#include "planner_test_util.h"

using namespace lusql;
using namespace lusql::testutil;
using namespace lusql::planner;

namespace {

const double kNaN = std::numeric_limits<double>::quiet_NaN();

class PlannerTest : public ::testing::Test {
  protected:
    Catalog cat = makeFixtureCatalog(); // users(4), cities(2), orders(3)
};

// a, b, c: tri različita predikata nad slotom 0.
bound::BoundExprPtr pa() {
    return cmp(CmpOp::Eq, col(0, 0), litInt(1));
}
bound::BoundExprPtr pb() {
    return cmp(CmpOp::Eq, col(0, 1), litInt(2));
}
bound::BoundExprPtr pc() {
    return cmp(CmpOp::Eq, col(0, 2), litInt(3));
}

} // namespace

// --- B1: splitConjuncts / referencedSlots -------------------------------------

TEST(SplitConjuncts, NullptrGivesEmpty) {
    EXPECT_TRUE(splitConjuncts(nullptr).empty());
}

TEST(SplitConjuncts, SinglePredicateIsItself) {
    auto a = pa();
    EXPECT_EQ(splitConjuncts(a.get()), (Conjuncts{a.get()}));
}

TEST(SplitConjuncts, RightNestedAnd) {
    auto a = pa();
    auto b = pb();
    auto c = pc();
    const auto *pa_ = a.get(), *pb_ = b.get(), *pc_ = c.get();
    auto e = andE(std::move(a), andE(std::move(b), std::move(c)));
    EXPECT_EQ(splitConjuncts(e.get()), (Conjuncts{pa_, pb_, pc_}));
}

TEST(SplitConjuncts, LeftNestedAnd) {
    auto a = pa();
    auto b = pb();
    auto c = pc();
    const auto *pa_ = a.get(), *pb_ = b.get(), *pc_ = c.get();
    auto e = andE(andE(std::move(a), std::move(b)), std::move(c));
    EXPECT_EQ(splitConjuncts(e.get()), (Conjuncts{pa_, pb_, pc_}));
}

TEST(SplitConjuncts, BalancedAndKeepsLeftToRightOrder) {
    auto a = pa();
    auto b = pb();
    auto c = pc();
    auto d = cmp(CmpOp::Lt, col(0, 3), litInt(4));
    const auto *pa_ = a.get(), *pb_ = b.get(), *pc_ = c.get(), *pd_ = d.get();
    auto e = andE(andE(std::move(a), std::move(b)), andE(std::move(c), std::move(d)));
    EXPECT_EQ(splitConjuncts(e.get()), (Conjuncts{pa_, pb_, pc_, pd_}));
}

TEST(SplitConjuncts, OrIsNotSplit) {
    auto a = pa();
    auto b = pb();
    auto e = orE(std::move(a), std::move(b));
    EXPECT_EQ(splitConjuncts(e.get()), (Conjuncts{e.get()}));
}

TEST(SplitConjuncts, AndInsideOrAndNotIsNotSplit) {
    auto a = pa();
    auto b = pb();
    auto c = pc();
    const auto* pc_ = c.get();
    auto orPart = orE(andE(std::move(a), std::move(b)), std::move(c));
    const auto* orPtr = orPart.get();
    auto e = andE(std::move(orPart), notE(cmp(CmpOp::Eq, col(0, 0), litInt(9))));
    const Conjuncts got = splitConjuncts(e.get());
    ASSERT_EQ(got.size(), 2U);
    EXPECT_EQ(got[0], orPtr);
    EXPECT_EQ(got[1]->kind(), bound::BoundExprKind::Not);
    (void)pc_;
}

TEST(ReferencedSlots, ExactSetAcrossAllExpressionKinds) {
    // slotovi 1 i 3 od 4
    auto e = andE(isNullE(col(1, 0)), orE(notE(cmp(CmpOp::Lt, col(3, 1), litInt(5))),
                                          betweenE(litInt(1), litInt(2), col(1, 1))));
    const std::vector<bool> got = referencedSlots(*e, 4);
    EXPECT_EQ(got, (std::vector<bool>{false, true, false, true}));
}

TEST(ReferencedSlots, ConstantReferencesNothing) {
    auto e = cmp(CmpOp::Eq, litInt(1), litInt(2));
    EXPECT_EQ(referencedSlots(*e, 3), (std::vector<bool>{false, false, false}));
    auto t = litBool(true);
    EXPECT_EQ(referencedSlots(*t, 2), (std::vector<bool>{false, false}));
}

TEST(ReferencedSlots, SlotAtOrAboveCountThrowsInternal) {
    auto e = cmp(CmpOp::Eq, col(2, 0), litInt(1));
    EXPECT_INTERNAL_WITH(referencedSlots(*e, 2), "planner:");
    EXPECT_INTERNAL_WITH(referencedSlots(*e, 0), "planner:");
    EXPECT_NO_THROW(referencedSlots(*e, 3));
    // Slot ispod nekog podizraza dubljeg u stablu također se hvata.
    auto deep = andE(cmp(CmpOp::Eq, col(0, 0), litInt(1)), notE(isNullE(col(5, 0))));
    EXPECT_INTERNAL_WITH(referencedSlots(*deep, 3), "planner:");
}

// --- B2: dodjela konjunkata ----------------------------------------------------

TEST_F(PlannerTest, SingleTableWhereConjunctsLandInScanFilterInOrder) {
    auto p = planSql(cat, "SELECT * FROM users WHERE age > 30 AND name = 'x' AND id <> 7");
    ASSERT_EQ(p.plan->kind(), PlanKind::Scan);
    const auto& s = p.plan->as<ScanPlan>();
    EXPECT_EQ(s.access.kind, Access::Seq);
    EXPECT_EQ(s.filter, splitConjuncts(p.select().where.get()));
    EXPECT_EQ(s.filter.size(), 3U);
}

TEST_F(PlannerTest, NoWhereMeansNoFilter) {
    auto p = planSql(cat, "SELECT * FROM users");
    EXPECT_TRUE(p.plan->as<ScanPlan>().filter.empty());
    EXPECT_EQ(p.plan->as<ScanPlan>().tableName, "users");
}

TEST_F(PlannerTest, SingleTableConjunctFromOnAndWhereGoToTheirScanFilters) {
    auto p = planSql(
        cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id AND c.name = 'Zagreb' "
             "WHERE u.age > 30");
    const PlanWalk w = walk(*p.plan);
    ASSERT_EQ(w.joins.size(), 1U);
    ASSERT_EQ(w.scans.size(), 2U);
    const ScanPlan& users = *w.scans[0];
    const ScanPlan& cities = *w.scans[1];
    EXPECT_EQ(users.slot, 0U);
    EXPECT_EQ(cities.slot, 1U);
    // c.name = 'Zagreb' (iz ON) -> cities; u.age > 30 (iz WHERE) -> users; spoj ostaje u join.on.
    const Conjuncts onParts = splitConjuncts(p.select().joinConditions[0].get());
    ASSERT_EQ(onParts.size(), 2U);
    EXPECT_EQ(cities.filter, (Conjuncts{onParts[1]}));
    EXPECT_EQ(users.filter, (Conjuncts{p.select().where.get()}));
    EXPECT_EQ(w.joins[0]->on, (Conjuncts{onParts[0]}));
}

TEST_F(PlannerTest, ThreeTablesConjunctOverSlots01GoesToLowerJoinAnd02ToUpper) {
    auto p = planSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                          "JOIN orders o ON o.user_id = u.id");
    const PlanWalk w = walk(*p.plan);
    ASSERT_EQ(w.joins.size(), 2U);
    // joins[0] je gornji (korijen), joins[1] donji.
    const JoinPlan& upper = *w.joins[0];
    const JoinPlan& lower = *w.joins[1];
    EXPECT_EQ(upper.left.get(), &lower);
    EXPECT_EQ(lower.on, (Conjuncts{p.select().joinConditions[0].get()})); // {0,1}
    EXPECT_EQ(upper.on, (Conjuncts{p.select().joinConditions[1].get()})); // {0,2}
    for (const ScanPlan* s : w.scans) {
        EXPECT_TRUE(s->filter.empty());
    }
}

TEST_F(PlannerTest, WhereConjunctsAreAssignedToTheLowestJoinWithAllSlotsPlaced) {
    auto p = planSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                          "JOIN orders o ON o.user_id = u.id "
                          "WHERE u.age = o.total AND c.id = o.id AND u.id = c.id");
    const PlanWalk w = walk(*p.plan);
    const JoinPlan& upper = *w.joins[0];
    const JoinPlan& lower = *w.joins[1];
    const Conjuncts wh = splitConjuncts(p.select().where.get());
    ASSERT_EQ(wh.size(), 3U);
    const bound::BoundExpr* on1 = p.select().joinConditions[0].get();
    const bound::BoundExpr* on2 = p.select().joinConditions[1].get();
    EXPECT_EQ(lower.on, (Conjuncts{on1, wh[2]}));        // {0,1}: ON pa WHERE
    EXPECT_EQ(upper.on, (Conjuncts{on2, wh[0], wh[1]})); // {0,2},{0,2},{1,2}
}

TEST_F(PlannerTest, ConstantWhereGoesToFilterOfLeftmostScan) {
    auto p = planSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id WHERE 1 = 2");
    const PlanWalk w = walk(*p.plan);
    EXPECT_EQ(w.scans[0]->slot, 0U);
    EXPECT_EQ(w.scans[0]->filter, (Conjuncts{p.select().where.get()}));
    EXPECT_TRUE(w.scans[1]->filter.empty());
    EXPECT_EQ(w.joins[0]->on, (Conjuncts{p.select().joinConditions[0].get()}));
}

TEST_F(PlannerTest, ConstantOnTrueGoesToLeftmostScanAndJoinIsCross) {
    auto p = planSql(cat, "SELECT * FROM users u JOIN cities c ON TRUE");
    const PlanWalk w = walk(*p.plan);
    ASSERT_EQ(w.joins.size(), 1U);
    EXPECT_TRUE(w.joins[0]->on.empty());
    EXPECT_EQ(w.scans[0]->filter, (Conjuncts{p.select().joinConditions[0].get()}));
    EXPECT_TRUE(w.scans[1]->filter.empty());
}

TEST_F(PlannerTest, ConstantInThreeTablesStillLeftmost) {
    auto p = planSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                          "JOIN orders o ON 1 = 1 AND o.user_id = u.id");
    const PlanWalk w = walk(*p.plan);
    const Conjuncts on2 = splitConjuncts(p.select().joinConditions[1].get());
    ASSERT_EQ(on2.size(), 2U);
    EXPECT_EQ(w.scans[0]->filter, (Conjuncts{on2[0]}));
    EXPECT_EQ(w.joins[0]->on, (Conjuncts{on2[1]}));
}

TEST_F(PlannerTest, OrderInsideFilterIsOnThenWhere) {
    auto p = planSql(cat, "SELECT * FROM users u JOIN cities c ON c.id = 10 AND c.name <> 'x' "
                          "WHERE c.name = 'Zagreb' AND c.id < 99");
    const PlanWalk w = walk(*p.plan);
    const Conjuncts on = splitConjuncts(p.select().joinConditions[0].get());
    const Conjuncts wh = splitConjuncts(p.select().where.get());
    ASSERT_EQ(on.size(), 2U);
    ASSERT_EQ(wh.size(), 2U);
    EXPECT_EQ(w.scans[1]->filter, (Conjuncts{on[0], on[1], wh[0], wh[1]}));
}

TEST_F(PlannerTest, OrConjunctIsKeptWholeAndAssignedByItsSlots) {
    auto p = planSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                          "WHERE u.age = 1 OR c.id = 2");
    const PlanWalk w = walk(*p.plan);
    EXPECT_EQ(w.joins[0]->on.size(), 2U); // spoj + OR nad {0,1}
    EXPECT_TRUE(w.scans[0]->filter.empty());
    EXPECT_TRUE(w.scans[1]->filter.empty());
}

// Invarijanta: svaki konjunkt na točno jednom mjestu (filter U consumed U on, preko cijelog
// stabla).
TEST_F(PlannerTest, EveryConjunctAppearsExactlyOnceInTheTree) {
    const std::vector<std::string> queries = {
        "SELECT * FROM users",
        "SELECT * FROM users WHERE age > 1 AND (name = 'a' OR id = 2) AND 1 = 1",
        "SELECT * FROM users u JOIN cities c ON u.city_id = c.id",
        "SELECT * FROM users u JOIN cities c ON TRUE WHERE u.age > 1 AND c.id = 2 AND u.id = c.id",
        "SELECT * FROM users u JOIN cities c ON u.city_id = c.id AND c.name = 'z' AND 1 = 2 "
        "JOIN orders o ON o.user_id = u.id AND o.total > 5 AND o.id = c.id "
        "WHERE u.age > 30 AND NOT (o.total = 1) AND u.id <> o.id AND c.id IS NOT NULL",
        "SELECT * FROM users a JOIN users b ON a.id = b.id JOIN users c ON c.id = b.id "
        "WHERE a.age BETWEEN 1 AND 9 AND (b.age = c.age OR a.age = c.age)",
        "SELECT * FROM users u JOIN orders o ON u.id = o.user_id WHERE 1 = 1 AND TRUE",
    };
    for (const std::string& q : queries) {
        auto p = planSql(cat, q);
        const auto placed = placedConjuncts(*p.plan);
        const auto expected = allConjuncts(p.select());
        EXPECT_EQ(placed, expected) << q;
        // Eksplicitno: nema duplikata (sortirani vektor, susjedni jednaki).
        EXPECT_TRUE(std::adjacent_find(placed.begin(), placed.end()) == placed.end()) << q;
    }
}

// --- B3: rowCounts -------------------------------------------------------------

TEST_F(PlannerTest, RowCountsForSingleTableAcceptsZeroOrOneElement) {
    auto stmt = bindSql(cat, "SELECT * FROM users");
    const auto& s = stmt->as<bound::BoundSelect>();
    EXPECT_NO_THROW(planSelect(s, std::vector<std::size_t>{}));
    EXPECT_NO_THROW(planSelect(s, std::vector<std::size_t>{42}));
    EXPECT_INTERNAL_WITH(planSelect(s, (std::vector<std::size_t>{1, 2})), "planner:");
    EXPECT_INTERNAL_WITH(planSelect(s, (std::vector<std::size_t>{1, 2, 3})), "planner:");
}

TEST_F(PlannerTest, RowCountsForJoinMustHaveExactlyTableCountElements) {
    auto two = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& s2 = two->as<bound::BoundSelect>();
    EXPECT_INTERNAL_WITH(planSelect(s2, std::vector<std::size_t>{}), "planner:");
    EXPECT_INTERNAL_WITH(planSelect(s2, std::vector<std::size_t>{1}), "planner:");
    EXPECT_INTERNAL_WITH(planSelect(s2, (std::vector<std::size_t>{1, 2, 3})), "planner:");
    EXPECT_NO_THROW(planSelect(s2, (std::vector<std::size_t>{1, 2})));

    auto three = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                              "JOIN orders o ON o.user_id = u.id");
    const auto& s3 = three->as<bound::BoundSelect>();
    EXPECT_INTERNAL_WITH(planSelect(s3, std::vector<std::size_t>{}), "planner:");
    EXPECT_INTERNAL_WITH(planSelect(s3, (std::vector<std::size_t>{1, 2})), "planner:");
    EXPECT_INTERNAL_WITH(planSelect(s3, (std::vector<std::size_t>{1, 2, 3, 4})), "planner:");
    EXPECT_NO_THROW(planSelect(s3, (std::vector<std::size_t>{1, 2, 3})));
}

TEST_F(PlannerTest, PlanIsIndependentOfRowCountsInThisRound) {
    // 9b.3 nije implementiran: redoslijed je FROM redoslijed bez obzira na brojeve redaka.
    auto stmt = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& s = stmt->as<bound::BoundSelect>();
    auto a = planSelect(s, std::vector<std::size_t>{1000000, 1});
    auto b = planSelect(s, std::vector<std::size_t>{1, 1000000});
    const PlanWalk wa = walk(*a);
    const PlanWalk wb = walk(*b);
    EXPECT_EQ(wa.scans[0]->slot, 0U);
    EXPECT_EQ(wb.scans[0]->slot, 0U);
    EXPECT_EQ(wa.scans[1]->slot, 1U);
    EXPECT_EQ(wb.scans[1]->slot, 1U);
}

// --- B4: Project ----------------------------------------------------------------

TEST_F(PlannerTest, SelectStarSingleTableHasNoProject) {
    auto p = planSql(cat, "SELECT * FROM users");
    EXPECT_EQ(p.plan->kind(), PlanKind::Scan);
}

TEST_F(PlannerTest, SelectStarOverJoinHasNoProjectAndKeepsFromOrder) {
    auto p = planSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                          "JOIN orders o ON o.user_id = u.id");
    EXPECT_EQ(p.plan->kind(), PlanKind::Join);
    const PlanWalk w = walk(*p.plan);
    EXPECT_EQ(w.project, nullptr);
    EXPECT_EQ(w.scans[0]->slot, 0U);
    EXPECT_EQ(w.scans[1]->slot, 1U);
    EXPECT_EQ(w.scans[2]->slot, 2U);
    EXPECT_EQ(w.joins[0]->layout.offset, (std::vector<std::size_t>{0, 4, 6}));
}

TEST_F(PlannerTest, ProjectExistsForNameAndHasOffsetPlusColumnIndex) {
    auto p = planSql(cat, "SELECT name FROM users");
    ASSERT_EQ(p.plan->kind(), PlanKind::Project);
    const auto& pr = p.plan->as<ProjectPlan>();
    EXPECT_EQ(pr.positions, (std::vector<std::size_t>{1}));
    EXPECT_EQ(pr.names, (std::vector<std::string>{"name"}));
    EXPECT_EQ(pr.child->kind(), PlanKind::Scan);
}

TEST_F(PlannerTest, ProjectReordersColumns) {
    auto p = planSql(cat, "SELECT age, id FROM users");
    const auto& pr = p.plan->as<ProjectPlan>();
    EXPECT_EQ(pr.positions, (std::vector<std::size_t>{2, 0}));
    EXPECT_EQ(pr.names, (std::vector<std::string>{"age", "id"}));
}

TEST_F(PlannerTest, ProjectPositionsAcrossJoinUseSlotOffsets) {
    auto p = planSql(
        cat, "SELECT c.name, u.name, o.total FROM users u JOIN cities c ON u.city_id = c.id "
             "JOIN orders o ON o.user_id = u.id");
    ASSERT_EQ(p.plan->kind(), PlanKind::Project);
    const auto& pr = p.plan->as<ProjectPlan>();
    // users 0..3, cities 4..5, orders 6..8
    EXPECT_EQ(pr.positions, (std::vector<std::size_t>{5, 1, 8}));
    EXPECT_EQ(pr.names, (std::vector<std::string>{"c.name", "u.name", "o.total"}));
}

TEST_F(PlannerTest, RepeatedColumnGivesRepeatedPosition) {
    auto p = planSql(cat, "SELECT id, id FROM users");
    const auto& pr = p.plan->as<ProjectPlan>();
    EXPECT_EQ(pr.positions, (std::vector<std::size_t>{0, 0}));
    EXPECT_EQ(pr.names.size(), 2U);
}

TEST_F(PlannerTest, ProjectOmittedWhenMappingIsIdentity) {
    // Dokumentirano ponašanje (planner.h): identitet -> bez Projecta, i za eksplicitni popis.
    auto p = planSql(cat, "SELECT id, name, age, city_id FROM users");
    EXPECT_EQ(p.plan->kind(), PlanKind::Scan);
    // Identitet po poziciji, ali manje stupaca od širine -> Project.
    auto q = planSql(cat, "SELECT id, name FROM users");
    EXPECT_EQ(q.plan->kind(), PlanKind::Project);
}

TEST_F(PlannerTest, PlanTableAccessForDml) {
    auto stmt = bindSql(cat, "DELETE FROM users WHERE age > 1 AND id = 2");
    const auto& d = stmt->as<bound::BoundDelete>();
    auto scan = planTableAccess(d.table, d.where.get());
    EXPECT_EQ(scan->slot, 0U);
    EXPECT_EQ(scan->tableName, "users");
    EXPECT_EQ(scan->table, d.table.id);
    EXPECT_EQ(scan->access.kind, Access::Seq);
    EXPECT_EQ(scan->filter, splitConjuncts(d.where.get()));
    auto all = planTableAccess(d.table, nullptr);
    EXPECT_TRUE(all->filter.empty());
}

TEST_F(PlannerTest, PlanTableAccessWithForeignSlotThrowsInternal) {
    auto e = cmp(CmpOp::Eq, col(1, 0), litInt(1));
    EXPECT_INTERNAL_WITH(planTableAccess(cat.getTable("users"), e.get()), "planner:");
}

// --- B5: konstruktori plan.h ---------------------------------------------------

namespace {

ScanAccess accessOf(Access k, std::string idx) {
    ScanAccess a;
    a.kind = k;
    a.index = std::move(idx);
    return a;
}

std::unique_ptr<const ScanPlan> mkScan(ScanAccess a, Conjuncts f = {},
                                       SlotLayout l = SlotLayout::single(1, 0)) {
    return std::make_unique<const ScanPlan>(0, 1, "t", std::move(a), std::move(f), std::move(l));
}

std::unique_ptr<const ScanPlan> seq(std::size_t slot, std::size_t n) {
    return std::make_unique<const ScanPlan>(slot, slot + 1, "t", ScanAccess{}, Conjuncts{},
                                            SlotLayout::single(n, slot));
}

SlotLayout twoSlots() {
    SlotLayout l;
    l.offset = {0, 1};
    return l;
}

} // namespace

TEST(PlanCtor, ValidAccessesConstruct) {
    EXPECT_NO_THROW(mkScan(ScanAccess{}));
    ScanAccess eq = accessOf(Access::IndexEq, "ix");
    eq.key = makeInt(0); // 0 je valjan ključ
    EXPECT_NO_THROW(mkScan(eq));
    ScanAccess eqEmptyText = accessOf(Access::IndexEq, "ix");
    eqEmptyText.key = makeText("");
    EXPECT_NO_THROW(mkScan(eqEmptyText));
    ScanAccess rg = accessOf(Access::IndexRange, "ix");
    rg.range.lo = makeInt(1);
    EXPECT_NO_THROW(mkScan(rg));
    ScanAccess unbounded = accessOf(Access::IndexRange, "ix");
    EXPECT_NO_THROW(mkScan(unbounded)); // bez granica je valjano
    EXPECT_NO_THROW(mkScan(accessOf(Access::IndexParam, "ix")));
}

TEST(PlanCtor, IndexEqNullKeyThrows) {
    ScanAccess a = accessOf(Access::IndexEq, "ix");
    a.key = Value{kNull};
    EXPECT_INTERNAL_WITH(mkScan(a), "IndexEq key");
}

TEST(PlanCtor, IndexEqNaNKeyThrows) {
    ScanAccess a = accessOf(Access::IndexEq, "ix");
    a.key = makeDouble(kNaN);
    EXPECT_INTERNAL_WITH(mkScan(a), "IndexEq key");
}

TEST(PlanCtor, IndexRangeNullOrNaNBoundThrows) {
    for (const Value& bad : {Value{kNull}, makeDouble(kNaN)}) {
        ScanAccess lo = accessOf(Access::IndexRange, "ix");
        lo.range.lo = bad;
        EXPECT_INTERNAL_WITH(mkScan(lo), "IndexRange bound");
        ScanAccess hi = accessOf(Access::IndexRange, "ix");
        hi.range.hi = bad;
        EXPECT_INTERNAL_WITH(mkScan(hi), "IndexRange bound");
        ScanAccess both = accessOf(Access::IndexRange, "ix");
        both.range.lo = makeInt(1);
        both.range.hi = bad;
        EXPECT_INTERNAL_WITH(mkScan(both), "IndexRange bound");
    }
}

TEST(PlanCtor, SeqWithIndexNameThrows) {
    EXPECT_INTERNAL_WITH(mkScan(accessOf(Access::Seq, "ix")), "SeqScan with an index name");
}

TEST(PlanCtor, IndexAccessWithEmptyNameThrows) {
    ScanAccess eq = accessOf(Access::IndexEq, "");
    eq.key = makeInt(1);
    EXPECT_INTERNAL_WITH(mkScan(eq), "without an index name");
    EXPECT_INTERNAL_WITH(mkScan(accessOf(Access::IndexRange, "")), "without an index name");
    EXPECT_INTERNAL_WITH(mkScan(accessOf(Access::IndexParam, "")), "without an index name");
}

TEST(PlanCtor, ConsumedWithSeqOrParamThrows) {
    auto e = pa();
    ScanAccess s = accessOf(Access::Seq, "");
    s.consumed = {e.get()};
    EXPECT_INTERNAL_WITH(mkScan(s), "consumed conjuncts");
    ScanAccess p = accessOf(Access::IndexParam, "ix");
    p.consumed = {e.get()};
    EXPECT_INTERNAL_WITH(mkScan(p), "consumed conjuncts");
}

TEST(PlanCtor, ConsumedWithEqAndRangeIsAllowed) {
    auto e = pa();
    ScanAccess eq = accessOf(Access::IndexEq, "ix");
    eq.key = makeInt(1);
    eq.consumed = {e.get()};
    EXPECT_NO_THROW(mkScan(eq));
    ScanAccess rg = accessOf(Access::IndexRange, "ix");
    rg.consumed = {e.get()};
    EXPECT_NO_THROW(mkScan(rg));
}

TEST(PlanCtor, NullConjunctInConsumedFilterOrOnThrows) {
    ScanAccess eq = accessOf(Access::IndexEq, "ix");
    eq.key = makeInt(1);
    eq.consumed = {nullptr};
    EXPECT_INTERNAL_WITH(mkScan(eq), "null conjunct");
    EXPECT_INTERNAL_WITH(mkScan(ScanAccess{}, Conjuncts{nullptr}), "null conjunct");
    SlotLayout l;
    l.offset = {0, 1};
    EXPECT_INTERNAL_WITH(JoinPlan(seq(0, 2), seq(1, 2), Conjuncts{nullptr}, l), "null conjunct");
}

TEST(PlanCtor, LayoutNotPlacingSlotAtZeroThrows) {
    SlotLayout shifted;
    shifted.offset = {2};
    EXPECT_INTERNAL_WITH(mkScan(ScanAccess{}, {}, shifted), "offset 0");
    SlotLayout absent;
    absent.offset = {SlotLayout::kAbsent};
    EXPECT_INTERNAL_WITH(mkScan(ScanAccess{}, {}, absent), "offset 0");
    // slot izvan layouta
    EXPECT_INTERNAL_WITH(ScanPlan(3, 1, "t", ScanAccess{}, Conjuncts{}, SlotLayout::single(2, 0)),
                         "offset 0");
    // slot 1 od 2 s pomakom 0 je valjan
    EXPECT_NO_THROW(seq(1, 2));
}

TEST(PlanCtor, JoinWithNullChildThrows) {
    EXPECT_INTERNAL_WITH(JoinPlan(nullptr, seq(1, 2), {}, twoSlots()), "null child");
    EXPECT_INTERNAL_WITH(JoinPlan(seq(0, 2), nullptr, {}, twoSlots()), "null child");
    EXPECT_INTERNAL_WITH(JoinPlan(nullptr, nullptr, {}, twoSlots()), "null child");
}

TEST(PlanCtor, JoinRightMustBeScan) {
    PlanPtr rightJoin =
        std::make_unique<const JoinPlan>(seq(0, 2), seq(1, 2), Conjuncts{}, twoSlots());
    EXPECT_INTERNAL_WITH(JoinPlan(seq(0, 2), std::move(rightJoin), {}, twoSlots()), "not a scan");
    PlanPtr proj = std::make_unique<const ProjectPlan>(seq(1, 2), std::vector<std::size_t>{0},
                                                       std::vector<std::string>{"x"});
    EXPECT_INTERNAL_WITH(JoinPlan(seq(0, 2), std::move(proj), {}, twoSlots()), "not a scan");
}

TEST(PlanCtor, JoinWithJoinOnTheLeftIsValid) {
    PlanPtr lj = std::make_unique<const JoinPlan>(seq(0, 3), seq(1, 3), Conjuncts{}, twoSlots());
    SlotLayout l;
    l.offset = {0, 1, 2};
    EXPECT_NO_THROW(JoinPlan(std::move(lj), seq(2, 3), {}, l));
}

TEST(PlanCtor, ProjectWithNullChildThrows) {
    EXPECT_INTERNAL_WITH(ProjectPlan(nullptr, {}, {}), "null child");
}

TEST(PlanCtor, ProjectPositionsAndNamesMustMatchInSize) {
    EXPECT_INTERNAL_WITH(
        ProjectPlan(seq(0, 1), std::vector<std::size_t>{0, 1}, std::vector<std::string>{"a"}),
        "differ in size");
    EXPECT_INTERNAL_WITH(
        ProjectPlan(seq(0, 1), std::vector<std::size_t>{}, std::vector<std::string>{"a"}),
        "differ in size");
    EXPECT_NO_THROW(
        ProjectPlan(seq(0, 1), std::vector<std::size_t>{0}, std::vector<std::string>{"a"}));
}

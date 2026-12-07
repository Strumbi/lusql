// Planer (faza 9, korak 9b.1): splitConjuncts, referencedSlots, dodjela konjunkata, rowCounts,
// Project i invarijante konstruktora plan.h, te odabir pristupa (9b.2) i redoslijed joina (9b.3).
// Bez storagea: planer prima brojeve redaka kao ulaz, a indekse čita iz snimke sheme u bound
// naredbi. Fixture iz §14 (users, cities, orders) nema indekse, pa su njegovi planovi Seq i
// redoslijed ovisi samo o rowCounts; sheme s indeksima grade se u odjeljcima 9b.2 i 9b.3.

#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>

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

TEST_F(PlannerTest, WithoutIndexesTheSmallerTableGoesInside) {
    // 9b.3: bez indeksa unutra ide manja tablica (scans[0] je vanjska, scans[1] unutarnja).
    auto stmt = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& s = stmt->as<bound::BoundSelect>();
    auto a = planSelect(s, std::vector<std::size_t>{1000000, 1});
    auto b = planSelect(s, std::vector<std::size_t>{1, 1000000});
    const PlanWalk wa = walk(*a);
    const PlanWalk wb = walk(*b);
    EXPECT_EQ(wa.scans[0]->slot, 0U); // users velik -> vani
    EXPECT_EQ(wa.scans[1]->slot, 1U);
    EXPECT_EQ(wb.scans[0]->slot, 1U); // cities velik -> vani
    EXPECT_EQ(wb.scans[1]->slot, 0U);
    // Redoslijed u rezultatu ide po FROM-u, ne po redoslijedu joina: Project preslaže stupce.
    EXPECT_EQ(wa.project, nullptr);
    ASSERT_NE(wb.project, nullptr);
    EXPECT_EQ(wb.project->positions, (std::vector<std::size_t>{2, 3, 4, 5, 0, 1}));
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

// --- 9b.2: odabir pristupa ------------------------------------------------------------

namespace {

// t(id, d, name, age, other, code, plain) s indeksima:
//   id HASH; age BTREE; name HASH; d BTREE;
//   other: HASH pa BTREE (prvi po kreiranju je HASH); code: BTREE pa HASH; plain: bez indeksa.
Catalog makeIndexedCatalog() {
    Catalog c;
    c.createTable("t", {{"id", Type::Integer},
                        {"d", Type::Double},
                        {"name", Type::Text},
                        {"age", Type::Integer},
                        {"other", Type::Integer},
                        {"code", Type::Integer},
                        {"plain", Type::Integer}});
    c.createIndex("ix_id", "t", "id", IndexKind::Hash);
    c.createIndex("ix_age", "t", "age", IndexKind::BTree);
    c.createIndex("ix_name", "t", "name", IndexKind::Hash);
    c.createIndex("ix_d", "t", "d", IndexKind::BTree);
    c.createIndex("ix_o_h", "t", "other", IndexKind::Hash);
    c.createIndex("ix_o_b", "t", "other", IndexKind::BTree);
    c.createIndex("ix_c_b", "t", "code", IndexKind::BTree);
    c.createIndex("ix_c_h", "t", "code", IndexKind::Hash);
    return c;
}

class AccessTest : public ::testing::Test {
  protected:
    Catalog cat = makeIndexedCatalog();

    static const ScanPlan& scanOf(const Planned& p) { return p.plan->as<ScanPlan>(); }

    // Cijeli WHERE je jedan konjunkt (ili više) koji ostaje u filteru; pristup je Seq.
    void expectSeqWithWholeFilter(const std::string& sql) {
        SCOPED_TRACE(sql);
        auto p = planSql(cat, sql);
        ASSERT_EQ(p.plan->kind(), PlanKind::Scan);
        const ScanPlan& s = scanOf(p);
        EXPECT_EQ(s.access.kind, Access::Seq);
        EXPECT_TRUE(s.access.index.empty());
        EXPECT_TRUE(s.access.consumed.empty());
        EXPECT_FALSE(s.filter.empty());
        EXPECT_EQ(s.filter, splitConjuncts(p.select().where.get()));
    }
};

} // namespace

TEST_F(AccessTest, EqOnHashAndOnBTreeUsesIndexEq) {
    auto h = planSql(cat, "SELECT * FROM t WHERE id = 5");
    const ScanPlan& sh = scanOf(h);
    EXPECT_EQ(sh.access.kind, Access::IndexEq);
    EXPECT_EQ(sh.access.index, "ix_id");
    EXPECT_EQ(sh.access.column, 0U);
    EXPECT_EQ(sh.access.key, makeInt(5));
    EXPECT_EQ(sh.access.consumed, (Conjuncts{h.select().where.get()}));
    EXPECT_TRUE(sh.filter.empty());

    auto b = planSql(cat, "SELECT * FROM t WHERE age = 7");
    const ScanPlan& sb = scanOf(b);
    EXPECT_EQ(sb.access.kind, Access::IndexEq);
    EXPECT_EQ(sb.access.index, "ix_age");
    EXPECT_EQ(sb.access.column, 3U);
    EXPECT_EQ(sb.access.key, makeInt(7));
    EXPECT_TRUE(sb.filter.empty());

    auto t = planSql(cat, "SELECT * FROM t WHERE name = 'x'");
    EXPECT_EQ(scanOf(t).access.kind, Access::IndexEq);
    EXPECT_EQ(scanOf(t).access.key, makeText("x"));
}

TEST_F(AccessTest, ColumnWithTwoIndexesTakesTheFirstCreatedForEq) {
    // other: ix_o_h (HASH) je prvi; code: ix_c_b (BTREE) je prvi.
    EXPECT_EQ(scanOf(planSql(cat, "SELECT * FROM t WHERE other = 1")).access.index, "ix_o_h");
    EXPECT_EQ(scanOf(planSql(cat, "SELECT * FROM t WHERE code = 1")).access.index, "ix_c_b");
}

TEST_F(AccessTest, RangeOnColumnWithHashFirstStillPicksTheBTree) {
    // other ima HASH pa BTREE, code BTREE pa HASH: raspon uvijek na (prvom) BTREE.
    auto o = planSql(cat, "SELECT * FROM t WHERE other > 1");
    EXPECT_EQ(scanOf(o).access.kind, Access::IndexRange);
    EXPECT_EQ(scanOf(o).access.index, "ix_o_b");
    auto c = planSql(cat, "SELECT * FROM t WHERE code > 1");
    EXPECT_EQ(scanOf(c).access.kind, Access::IndexRange);
    EXPECT_EQ(scanOf(c).access.index, "ix_c_b");
}

TEST_F(AccessTest, LiteralOnTheLeftIsFlipped) {
    auto eq = planSql(cat, "SELECT * FROM t WHERE 5 = id");
    EXPECT_EQ(scanOf(eq).access.kind, Access::IndexEq);
    EXPECT_EQ(scanOf(eq).access.key, makeInt(5));
    EXPECT_TRUE(scanOf(eq).filter.empty());

    // 3 > age  <=>  age < 3: samo gornja granica, isključiva.
    auto gt = planSql(cat, "SELECT * FROM t WHERE 3 > age");
    const ScanPlan& s = scanOf(gt);
    ASSERT_EQ(s.access.kind, Access::IndexRange);
    EXPECT_FALSE(s.access.range.lo.has_value());
    ASSERT_TRUE(s.access.range.hi.has_value());
    EXPECT_EQ(*s.access.range.hi, makeInt(3));
    EXPECT_FALSE(s.access.range.hiIncl);
    EXPECT_FALSE(s.access.range.loIncl);
    EXPECT_TRUE(s.filter.empty());

    // 3 <= age  <=>  age >= 3
    auto le = planSql(cat, "SELECT * FROM t WHERE 3 <= age");
    const ScanPlan& l = scanOf(le);
    ASSERT_EQ(l.access.kind, Access::IndexRange);
    ASSERT_TRUE(l.access.range.lo.has_value());
    EXPECT_EQ(*l.access.range.lo, makeInt(3));
    EXPECT_TRUE(l.access.range.loIncl);
    EXPECT_FALSE(l.access.range.hi.has_value());
}

TEST_F(AccessTest, RangeOperatorsSetBoundsAndInclusiveFlags) {
    struct Case {
        const char* where;
        std::optional<std::int64_t> lo, hi;
        bool loIncl, hiIncl;
    };
    const Case cases[] = {
        {"age < 5", std::nullopt, 5, false, false}, {"age <= 5", std::nullopt, 5, false, true},
        {"age > 5", 5, std::nullopt, false, false}, {"age >= 5", 5, std::nullopt, true, false},
        {"age BETWEEN 2 AND 9", 2, 9, true, true},
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.where);
        auto p = planSql(cat, std::string("SELECT * FROM t WHERE ") + c.where);
        const ScanPlan& s = scanOf(p);
        ASSERT_EQ(s.access.kind, Access::IndexRange);
        EXPECT_EQ(s.access.index, "ix_age");
        EXPECT_EQ(s.access.column, 3U);
        EXPECT_EQ(s.access.range.lo.has_value(), c.lo.has_value());
        EXPECT_EQ(s.access.range.hi.has_value(), c.hi.has_value());
        if (c.lo) {
            EXPECT_EQ(*s.access.range.lo, makeInt(*c.lo));
        }
        if (c.hi) {
            EXPECT_EQ(*s.access.range.hi, makeInt(*c.hi));
        }
        EXPECT_EQ(s.access.range.loIncl, c.loIncl);
        EXPECT_EQ(s.access.range.hiIncl, c.hiIncl);
        EXPECT_EQ(s.access.consumed, (Conjuncts{p.select().where.get()}));
        EXPECT_TRUE(s.filter.empty());
    }
}

TEST_F(AccessTest, RangeOnDoubleColumnWorks) {
    // Tokenizer ne podržava decimalne literale ("unsupported ... decimal literals"), pa ručno.
    auto e = cmp(CmpOp::Ge, col(0, 1, Type::Double), lit(makeDouble(1.5)));
    auto scan = planTableAccess(cat.getTable("t"), e.get());
    const ScanPlan& s = *scan;
    ASSERT_EQ(s.access.kind, Access::IndexRange);
    EXPECT_EQ(s.access.index, "ix_d");
    EXPECT_EQ(s.access.column, 1U);
    ASSERT_TRUE(s.access.range.lo.has_value());
    EXPECT_EQ(*s.access.range.lo, makeDouble(1.5));
    EXPECT_TRUE(s.access.range.loIncl);
}

TEST_F(AccessTest, RangeConjunctsOnSameColumnMergeIntoTheTightestBound) {
    // id > 1 AND id >= 1 -> lo = 1 ISKLJUČIVO (id je HASH, pa age).
    {
        auto p = planSql(cat, "SELECT * FROM t WHERE age > 1 AND age >= 1");
        const ScanPlan& s = scanOf(p);
        ASSERT_EQ(s.access.kind, Access::IndexRange);
        EXPECT_EQ(*s.access.range.lo, makeInt(1));
        EXPECT_FALSE(s.access.range.loIncl);
        EXPECT_EQ(s.access.consumed.size(), 2U);
        EXPECT_TRUE(s.filter.empty());
    }
    // Obrnut redoslijed daje isto.
    {
        auto p = planSql(cat, "SELECT * FROM t WHERE age >= 1 AND age > 1");
        const ScanPlan& s = scanOf(p);
        EXPECT_EQ(*s.access.range.lo, makeInt(1));
        EXPECT_FALSE(s.access.range.loIncl);
    }
    // Veća donja granica pobjeđuje; manja gornja pobjeđuje.
    {
        auto p =
            planSql(cat, "SELECT * FROM t WHERE age > 1 AND age >= 5 AND age < 20 AND age <= 9");
        const ScanPlan& s = scanOf(p);
        EXPECT_EQ(*s.access.range.lo, makeInt(5));
        EXPECT_TRUE(s.access.range.loIncl);
        EXPECT_EQ(*s.access.range.hi, makeInt(9));
        EXPECT_TRUE(s.access.range.hiIncl);
        EXPECT_EQ(s.access.consumed.size(), 4U);
        EXPECT_TRUE(s.filter.empty());
    }
    // Gornja: age < 5 AND age <= 5 -> hi = 5 isključivo.
    {
        auto p = planSql(cat, "SELECT * FROM t WHERE age <= 5 AND age < 5");
        const ScanPlan& s = scanOf(p);
        EXPECT_EQ(*s.access.range.hi, makeInt(5));
        EXPECT_FALSE(s.access.range.hiIncl);
    }
    // BETWEEN se stapa s običnim granicama.
    {
        auto p = planSql(cat, "SELECT * FROM t WHERE age BETWEEN 2 AND 9 AND age > 2 AND age < 20");
        const ScanPlan& s = scanOf(p);
        EXPECT_EQ(*s.access.range.lo, makeInt(2));
        EXPECT_FALSE(s.access.range.loIncl);
        EXPECT_EQ(*s.access.range.hi, makeInt(9));
        EXPECT_TRUE(s.access.range.hiIncl);
        EXPECT_EQ(s.access.consumed.size(), 3U);
    }
}

TEST_F(AccessTest, LoAboveHiStillYieldsIndexRangeWithBothBounds) {
    // Planer ne prosuđuje prazan raspon; indeks vraća prazan rezultat (provjereno u select_test).
    auto p = planSql(cat, "SELECT * FROM t WHERE age > 9 AND age < 3");
    const ScanPlan& s = scanOf(p);
    ASSERT_EQ(s.access.kind, Access::IndexRange);
    EXPECT_EQ(*s.access.range.lo, makeInt(9));
    EXPECT_EQ(*s.access.range.hi, makeInt(3));
}

TEST_F(AccessTest, RangeConjunctsOnOtherColumnsStayInFilter) {
    auto p = planSql(cat, "SELECT * FROM t WHERE plain > 1 AND age > 3 AND code < 9 AND age < 7");
    const ScanPlan& s = scanOf(p);
    ASSERT_EQ(s.access.kind, Access::IndexRange);
    EXPECT_EQ(s.access.index, "ix_age"); // prvi range-sargable konjunkt čiji stupac ima BTREE
    const Conjuncts w = splitConjuncts(p.select().where.get());
    ASSERT_EQ(w.size(), 4U);
    EXPECT_EQ(s.access.consumed, (Conjuncts{w[1], w[3]}));
    EXPECT_EQ(s.filter, (Conjuncts{w[0], w[2]}));
}

TEST_F(AccessTest, RangeOnHashOnlyColumnIsSeq) {
    // id ima samo HASH, name samo HASH.
    for (const char* w : {"id > 1", "id < 1", "id >= 1", "id <= 1", "id BETWEEN 1 AND 3", "1 < id",
                          "name > 'a'", "name BETWEEN 'a' AND 'b'"}) {
        expectSeqWithWholeFilter(std::string("SELECT * FROM t WHERE ") + w);
    }
}

TEST_F(AccessTest, EqWinsOverRangeAndRangeStaysInFilter) {
    // Eq na drugom stupcu, a raspon dolazi prvi.
    {
        auto p = planSql(cat, "SELECT * FROM t WHERE age > 3 AND id = 7");
        const ScanPlan& s = scanOf(p);
        const Conjuncts w = splitConjuncts(p.select().where.get());
        EXPECT_EQ(s.access.kind, Access::IndexEq);
        EXPECT_EQ(s.access.index, "ix_id");
        EXPECT_EQ(s.access.consumed, (Conjuncts{w[1]}));
        EXPECT_EQ(s.filter, (Conjuncts{w[0]}));
    }
    // Isti stupac.
    {
        auto p = planSql(cat, "SELECT * FROM t WHERE age > 3 AND age = 7");
        const ScanPlan& s = scanOf(p);
        const Conjuncts w = splitConjuncts(p.select().where.get());
        EXPECT_EQ(s.access.kind, Access::IndexEq);
        EXPECT_EQ(s.access.index, "ix_age");
        EXPECT_EQ(s.access.key, makeInt(7));
        EXPECT_EQ(s.access.consumed, (Conjuncts{w[1]}));
        EXPECT_EQ(s.filter, (Conjuncts{w[0]}));
    }
}

TEST_F(AccessTest, EqOnUnindexedColumnFallsThroughToRange) {
    auto p = planSql(cat, "SELECT * FROM t WHERE plain = 3 AND age >= 2");
    const ScanPlan& s = scanOf(p);
    const Conjuncts w = splitConjuncts(p.select().where.get());
    ASSERT_EQ(s.access.kind, Access::IndexRange);
    EXPECT_EQ(s.access.consumed, (Conjuncts{w[1]}));
    EXPECT_EQ(s.filter, (Conjuncts{w[0]}));
}

TEST_F(AccessTest, FirstEqSargableConjunctWinsAndOthersStayInFilter) {
    auto p = planSql(cat, "SELECT * FROM t WHERE age = 1 AND id = 2");
    const ScanPlan& s = scanOf(p);
    const Conjuncts w = splitConjuncts(p.select().where.get());
    EXPECT_EQ(s.access.index, "ix_age");
    EXPECT_EQ(s.filter, (Conjuncts{w[1]}));
}

// Najvažnija skupina: NULL nikad nije u indeksu, pa bi indeksni plan za ove oblike vratio
// POGREŠNE retke. Svi moraju ostati Seq s cijelim konjunktom u filteru.
TEST_F(AccessTest, NonSargableShapesStaySeqWithWholeConjunctInFilter) {
    const char* wheres[] = {
        // NULL literal
        "age = NULL",
        "id = NULL",
        "NULL = age",
        "age > NULL",
        "age BETWEEN NULL AND 3",
        "age BETWEEN 1 AND NULL",
        "age BETWEEN NULL AND NULL",
        // IS [NOT] NULL
        "age IS NULL",
        "id IS NULL",
        "age IS NOT NULL",
        "id IS NOT NULL",
        // negacije i disjunkcije
        "age <> 5",
        "id <> 5",
        "NOT (id = 1)",
        "NOT (age > 1)",
        "age NOT BETWEEN 1 AND 3",
        "age = 1 OR age = 2",
        "id = 1 OR plain = 2",
        // stupac-stupac i neindeksiran stupac
        "id = other",
        "age = plain",
        "age > code",
        "plain = 5",
        "plain > 5",
        // bez stupca
        "1 = 1",
    };
    for (const char* w : wheres) {
        expectSeqWithWholeFilter(std::string("SELECT * FROM t WHERE ") + w);
    }
}

TEST_F(AccessTest, NonSargableConjunctsDoNotPoisonASargableNeighbour) {
    auto p = planSql(cat, "SELECT * FROM t WHERE age IS NOT NULL AND id = 4 AND age <> 2");
    const ScanPlan& s = scanOf(p);
    const Conjuncts w = splitConjuncts(p.select().where.get());
    ASSERT_EQ(s.access.kind, Access::IndexEq);
    EXPECT_EQ(s.access.consumed, (Conjuncts{w[1]}));
    EXPECT_EQ(s.filter, (Conjuncts{w[0], w[2]}));
}

TEST_F(AccessTest, NaNLiteralOnDoubleColumnIsNotSargable) {
    // SQL nema NaN literal, pa se bound izraz gradi ručno (kao u executor_index_key_guard_test).
    const TableSchema& t = cat.getTable("t");
    const Type D = Type::Double;
    for (CmpOp op : {CmpOp::Eq, CmpOp::Lt, CmpOp::Le, CmpOp::Gt, CmpOp::Ge}) {
        auto e = cmp(op, col(0, 1, D), lit(makeDouble(kNaN)));
        auto scan = planTableAccess(t, e.get());
        EXPECT_EQ(scan->access.kind, Access::Seq) << cmpOpSymbol(op);
        EXPECT_EQ(scan->filter, (Conjuncts{e.get()})) << cmpOpSymbol(op);
        // i obrnuta strana
        auto r = cmp(op, lit(makeDouble(kNaN)), col(0, 1, D));
        auto scan2 = planTableAccess(t, r.get());
        EXPECT_EQ(scan2->access.kind, Access::Seq) << cmpOpSymbol(op);
    }
    auto b1 = betweenE(col(0, 1, D), lit(makeDouble(kNaN)), lit(makeDouble(3.0)));
    auto b2 = betweenE(col(0, 1, D), lit(makeDouble(1.0)), lit(makeDouble(kNaN)));
    EXPECT_EQ(planTableAccess(t, b1.get())->access.kind, Access::Seq);
    EXPECT_EQ(planTableAccess(t, b2.get())->access.kind, Access::Seq);
    // kontrola: valjan double literal daje indeks
    auto ok = cmp(CmpOp::Ge, col(0, 1, D), lit(makeDouble(1.0)));
    EXPECT_EQ(planTableAccess(t, ok.get())->access.kind, Access::IndexRange);
}

TEST_F(AccessTest, LiteralOfADifferentTypeIsNotUsedAsAnIndexKey) {
    // INTEGER literal uz DOUBLE stupac: planer ne smije proslijediti ključ krivog tipa indeksu.
    const TableSchema& t = cat.getTable("t");
    auto e = cmp(CmpOp::Ge, col(0, 1, Type::Double), litInt(1));
    EXPECT_EQ(planTableAccess(t, e.get())->access.kind, Access::Seq);
    auto q = cmp(CmpOp::Eq, col(0, 3, Type::Integer), lit(makeDouble(1.0)));
    EXPECT_EQ(planTableAccess(t, q.get())->access.kind, Access::Seq);
}

TEST_F(AccessTest, PlanTableAccessChoosesIndexForDmlToo) {
    {
        auto stmt = bindSql(cat, "DELETE FROM t WHERE id = 5 AND plain > 1");
        const auto& d = stmt->as<bound::BoundDelete>();
        auto scan = planTableAccess(d.table, d.where.get());
        const Conjuncts w = splitConjuncts(d.where.get());
        EXPECT_EQ(scan->access.kind, Access::IndexEq);
        EXPECT_EQ(scan->access.index, "ix_id");
        EXPECT_EQ(scan->access.key, makeInt(5));
        EXPECT_EQ(scan->access.consumed, (Conjuncts{w[0]}));
        EXPECT_EQ(scan->filter, (Conjuncts{w[1]}));
    }
    {
        auto stmt = bindSql(cat, "UPDATE t SET plain = 1 WHERE age >= 3 AND age < 9");
        const auto& u = stmt->as<bound::BoundUpdate>();
        auto scan = planTableAccess(u.table, u.where.get());
        ASSERT_EQ(scan->access.kind, Access::IndexRange);
        EXPECT_EQ(scan->access.index, "ix_age");
        EXPECT_EQ(*scan->access.range.lo, makeInt(3));
        EXPECT_TRUE(scan->access.range.loIncl);
        EXPECT_EQ(*scan->access.range.hi, makeInt(9));
        EXPECT_FALSE(scan->access.range.hiIncl);
        EXPECT_TRUE(scan->filter.empty());
    }
    {
        auto stmt = bindSql(cat, "DELETE FROM t WHERE age IS NULL");
        const auto& d = stmt->as<bound::BoundDelete>();
        auto scan = planTableAccess(d.table, d.where.get());
        EXPECT_EQ(scan->access.kind, Access::Seq);
        EXPECT_EQ(scan->filter.size(), 1U);
    }
}

TEST_F(AccessTest, AccessIsChosenPerTableInAJoin) {
    // age > 3 ide na users-like tablicu t (slot 0), a stupac druge tablice ne dobiva indeks.
    cat.createTable("u2", {{"x", Type::Integer}});
    auto p = planSql(cat, "SELECT * FROM t a JOIN u2 b ON a.id = b.x WHERE a.age > 3 AND b.x = 1");
    const PlanWalk w = walk(*p.plan);
    const ScanPlan* ta = nullptr;
    const ScanPlan* tb = nullptr;
    for (const ScanPlan* s : w.scans) {
        (s->slot == 0 ? ta : tb) = s;
    }
    ASSERT_NE(ta, nullptr);
    ASSERT_NE(tb, nullptr);
    // a ima IndexRange na age, ili IndexParam ako je unutarnja (ovisi o redoslijedu); u oba slučaja
    // konjunkt age > 3 je negdje pokriven.
    EXPECT_EQ(tb->access.kind, Access::Seq); // u2 nema indeksa
    EXPECT_EQ(placedConjuncts(*p.plan), allConjuncts(p.select()));
}

// --- 9b.3: redoslijed joina ------------------------------------------------------------

namespace {

Planned planCounts(const Catalog& cat, std::string_view sql, std::vector<std::size_t> counts) {
    Planned p;
    p.stmt = bindSql(cat, sql);
    p.plan = planSelect(p.select(), counts);
    return p;
}

std::vector<std::size_t> slotOrder(const Planned& p) {
    std::vector<std::size_t> o;
    for (const ScanPlan* s : walk(*p.plan).scans) {
        o.push_back(s->slot);
    }
    return o;
}

class JoinOrderTest : public ::testing::Test {
  protected:
    Catalog cat = makeFixtureCatalog(); // users(4), cities(2), orders(3)
};

} // namespace

TEST_F(JoinOrderTest, NoIndexesEqualCountsKeepFromOrder) {
    const std::string two = "SELECT * FROM users u JOIN cities c ON u.city_id = c.id";
    EXPECT_EQ(slotOrder(planCounts(cat, two, {5, 5})), (std::vector<std::size_t>{0, 1}));
    EXPECT_EQ(slotOrder(planCounts(cat, two, {0, 0})), (std::vector<std::size_t>{0, 1}));
    const std::string three = "SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                              "JOIN orders o ON o.user_id = u.id";
    EXPECT_EQ(slotOrder(planCounts(cat, three, {7, 7, 7})), (std::vector<std::size_t>{0, 1, 2}));
}

TEST_F(JoinOrderTest, NoIndexesSmallerTableGoesInsideForEveryFromOrder) {
    const std::string q1 = "SELECT * FROM users u JOIN cities c ON u.city_id = c.id";
    const std::string q2 = "SELECT * FROM cities c JOIN users u ON u.city_id = c.id";
    // users velik (1000), cities mali (3): vani users, unutra cities - bez obzira na FROM.
    EXPECT_EQ(slotOrder(planCounts(cat, q1, {1000, 3})), (std::vector<std::size_t>{0, 1}));
    EXPECT_EQ(slotOrder(planCounts(cat, q2, {3, 1000})), (std::vector<std::size_t>{1, 0}));
    // i obratno
    EXPECT_EQ(slotOrder(planCounts(cat, q1, {3, 1000})), (std::vector<std::size_t>{1, 0}));
    EXPECT_EQ(slotOrder(planCounts(cat, q2, {1000, 3})), (std::vector<std::size_t>{0, 1}));
    // bez indeksa nikad IndexParam
    const Planned keep = planCounts(cat, q1, {1000, 3});
    for (const ScanPlan* s : walk(*keep.plan).scans) {
        EXPECT_EQ(s->access.kind, Access::Seq);
    }
}

TEST_F(JoinOrderTest, IndexOnJoinColumnPutsThatTableInsideWithIndexParam) {
    cat.createIndex("idx_cities_id", "cities", "id", IndexKind::Hash);
    const std::string q = "SELECT * FROM users u JOIN cities c ON u.city_id = c.id";
    // cities je VELIK, a ipak ide unutra jer ima indeks.
    auto p = planCounts(cat, q, {1, 1000000});
    EXPECT_EQ(slotOrder(p), (std::vector<std::size_t>{0, 1}));
    const PlanWalk w = walk(*p.plan);
    ASSERT_EQ(w.joins.size(), 1U);
    const ScanPlan& in = w.joins[0]->rightScan();
    EXPECT_EQ(in.slot, 1U);
    EXPECT_EQ(in.access.kind, Access::IndexParam);
    EXPECT_EQ(in.access.index, "idx_cities_id");
    EXPECT_EQ(in.access.column, 0U);
    EXPECT_EQ(in.access.outerPos, 3U); // users.city_id u lijevom retku
    EXPECT_EQ(in.access.outerColumn, (bound::BoundColumn{0, 3, Type::Integer}));
    EXPECT_TRUE(in.access.consumed.empty());
    // Konjunkt ostaje u on (ne troši se).
    EXPECT_EQ(w.joins[0]->on, (Conjuncts{p.select().joinConditions[0].get()}));
    EXPECT_TRUE(in.filter.empty());
    // Indeks na stupcu mora pobijediti i kad je tablica manja: obrnuti rowCounts.
    EXPECT_EQ(slotOrder(planCounts(cat, q, {1000000, 1})), (std::vector<std::size_t>{0, 1}));
}

TEST_F(JoinOrderTest, IndexedTableInsideRegardlessOfFromOrderAndOrientationOfEquality) {
    cat.createIndex("idx_cities_id", "cities", "id", IndexKind::BTree);
    // cities prvi u FROM-u, jednakost obrnuta (c.id = u.city_id): users vani, cities unutra.
    auto p =
        planCounts(cat, "SELECT * FROM cities c JOIN users u ON c.id = u.city_id", {1, 1000000});
    EXPECT_EQ(slotOrder(p), (std::vector<std::size_t>{1, 0}));
    const ScanPlan& in = walk(*p.plan).joins[0]->rightScan();
    EXPECT_EQ(in.slot, 0U);
    EXPECT_EQ(in.access.kind, Access::IndexParam);
    EXPECT_EQ(in.access.column, 0U);
    // vanjska je users (offset 0 u lijevom layoutu), city_id je stupac 3.
    EXPECT_EQ(in.access.outerPos, 3U);
    EXPECT_EQ(in.access.outerColumn, (bound::BoundColumn{1, 3, Type::Integer}));
    // Rezultat ide po FROM redoslijedu: cities (2) pa users (4) -> Project.
    const PlanWalk w = walk(*p.plan);
    ASSERT_NE(w.project, nullptr);
    EXPECT_EQ(w.project->positions, (std::vector<std::size_t>{4, 5, 0, 1, 2, 3}));
}

TEST_F(JoinOrderTest, IndexOnNonJoinColumnDoesNotMakeAProbe) {
    cat.createIndex("idx_cities_name", "cities", "name", IndexKind::Hash);
    auto p = planCounts(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id", {1000, 3});
    for (const ScanPlan* s : walk(*p.plan).scans) {
        EXPECT_EQ(s->access.kind, Access::Seq);
    }
}

TEST_F(JoinOrderTest, IndexOnColumnOfADifferentTypeGivesNoProbe) {
    Catalog c;
    c.createTable("m", {{"i", Type::Integer}});
    c.createTable("n", {{"d", Type::Double}});
    c.createIndex("ix_n_d", "n", "d", IndexKind::Hash);
    c.createIndex("ix_m_i", "m", "i", IndexKind::Hash);
    // Binder odbija INTEGER = DOUBLE ("type mismatch"), pa se bound naredba gradi ručno: planer
    // ne smije dati probe ni kad ga netko zaobiđe (obrana u dubini).
    const Type I = Type::Integer;
    const Type D = Type::Double;
    for (const bool mFirst : {true, false}) {
        SCOPED_TRACE(mFirst);
        const std::size_t sm = mFirst ? 0 : 1;
        const std::size_t sn = mFirst ? 1 : 0;
        std::vector<bound::BoundTableRef> ts;
        ts.push_back({c.getTable(mFirst ? "m" : "n"), mFirst ? "m" : "n"});
        ts.push_back({c.getTable(mFirst ? "n" : "m"), mFirst ? "n" : "m"});
        std::vector<bound::BoundExprPtr> ons;
        ons.push_back(cmp(CmpOp::Eq, col(sm, 0, I), col(sn, 0, D)));
        std::vector<bound::OutputColumn> out = {{"a", I, {sm, 0, I}}, {"b", D, {sn, 0, D}}};
        bound::BoundSelect sel(std::move(ts), std::move(ons), nullptr, out);
        const PlanPtr p = planSelect(sel, std::vector<std::size_t>{10, 10});
        const PlanWalk w = walk(*p);
        for (const ScanPlan* s : w.scans) {
            EXPECT_EQ(s->access.kind, Access::Seq);
        }
        ASSERT_EQ(w.joins.size(), 1U);
        EXPECT_EQ(w.joins[0]->on.size(), 1U); // konjunkt ostaje u on
    }
}

TEST_F(JoinOrderTest, EqualityWithALiteralIsNotAProbe) {
    cat.createIndex("idx_cities_id", "cities", "id", IndexKind::Hash);
    // c.id = 10 je jednotablični konjunkt (IndexEq na scanu), ne parametrizirani lookup.
    auto p = planCounts(cat, "SELECT * FROM users u JOIN cities c ON u.age > 1 WHERE c.id = 10",
                        {1000, 3});
    for (const ScanPlan* s : walk(*p.plan).scans) {
        EXPECT_NE(s->access.kind, Access::IndexParam);
    }
}

TEST_F(JoinOrderTest, UnconnectedTableGoesAfterConnectedOnes) {
    // users(100) vani. cities nije povezan (ON TRUE), orders je povezan s users; cities je
    // najmanji (1), ali orders (10) ide prije jer je povezan.
    const std::string q = "SELECT * FROM users u JOIN cities c ON TRUE "
                          "JOIN orders o ON o.user_id = u.id";
    EXPECT_EQ(slotOrder(planCounts(cat, q, {100, 1, 10})), (std::vector<std::size_t>{0, 2, 1}));
    // Kontrola: kad je i cities povezan, najmanji ide prvi.
    const std::string q2 = "SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                           "JOIN orders o ON o.user_id = u.id";
    EXPECT_EQ(slotOrder(planCounts(cat, q2, {100, 1, 10})), (std::vector<std::size_t>{0, 1, 2}));
}

TEST_F(JoinOrderTest, ThreeTablesOuterPosIsTakenFromTheLeftLayoutNotFromTheSingleLayout) {
    // orders.user_id HASH. Vanjska je cities (najveći), pa users, pa orders, koji sonda ključem
    // iz users; u lijevom retku users počinje na pomaku 2 (cities ima 2 stupca).
    cat.createIndex("idx_o_uid", "orders", "user_id", IndexKind::Hash);
    // o.user_id = u.age: u.age je stupac 2 u users -> pozicija 2 + 2 = 4 (a u single layoutu 2).
    auto p = planCounts(cat,
                        "SELECT * FROM cities c JOIN users u ON u.city_id = c.id "
                        "JOIN orders o ON o.user_id = u.age",
                        {1000, 100, 50});
    EXPECT_EQ(slotOrder(p), (std::vector<std::size_t>{0, 1, 2}));
    const PlanWalk w = walk(*p.plan);
    ASSERT_EQ(w.joins.size(), 2U);
    const ScanPlan& o = w.joins[0]->rightScan(); // gornji join
    ASSERT_EQ(o.slot, 2U);
    ASSERT_EQ(o.access.kind, Access::IndexParam);
    EXPECT_EQ(o.access.outerColumn, (bound::BoundColumn{1, 2, Type::Integer}));
    EXPECT_EQ(o.access.outerPos, 4U);
    EXPECT_EQ(w.joins[0]->layout.offset, (std::vector<std::size_t>{0, 2, 6}));
    EXPECT_EQ(w.joins[0]->on, (Conjuncts{p.select().joinConditions[1].get()}));
}

TEST_F(JoinOrderTest, ThreeTablesOuterColumnInSecondTableAtOffsetFour) {
    // users(4) vani, orders (3 stupca) druga, cities sondira o.total: lijevo = users ++ orders,
    // orders počinje na 4, total je stupac 2 -> pozicija 6.
    cat.createIndex("idx_cities_id", "cities", "id", IndexKind::BTree);
    auto p = planCounts(cat,
                        "SELECT * FROM users u JOIN orders o ON o.user_id = u.id "
                        "JOIN cities c ON c.id = o.total",
                        {1000, 100, 10});
    EXPECT_EQ(slotOrder(p), (std::vector<std::size_t>{0, 1, 2}));
    const PlanWalk w = walk(*p.plan);
    const ScanPlan& c = w.joins[0]->rightScan();
    ASSERT_EQ(c.slot, 2U);
    ASSERT_EQ(c.access.kind, Access::IndexParam);
    EXPECT_EQ(c.access.outerColumn, (bound::BoundColumn{1, 2, Type::Integer}));
    EXPECT_EQ(c.access.outerPos, 6U);
    EXPECT_EQ(c.access.column, 0U);
    // Donji join (users, orders) nema indeks na orders.user_id: Seq.
    EXPECT_EQ(w.joins[1]->rightScan().access.kind, Access::Seq);
}

TEST_F(JoinOrderTest, SingleTableConjunctOfAnIndexParamTableStaysAsResidualFilter) {
    cat.createIndex("idx_cities_id", "cities", "id", IndexKind::Hash);
    auto p = planCounts(cat,
                        "SELECT * FROM users u JOIN cities c ON u.city_id = c.id "
                        "WHERE c.name = 'Zagreb' AND c.id > 5",
                        {1000, 3});
    const PlanWalk w = walk(*p.plan);
    const ScanPlan& in = w.joins[0]->rightScan();
    ASSERT_EQ(in.access.kind, Access::IndexParam);
    EXPECT_EQ(in.filter.size(), 2U);
    EXPECT_TRUE(in.access.consumed.empty());
    EXPECT_EQ(placedConjuncts(*p.plan), allConjuncts(p.select()));
}

TEST_F(JoinOrderTest, PlanIsAPermutationAndEveryConjunctIsPlacedOnceForAllRowCounts) {
    cat.createIndex("idx_cities_id", "cities", "id", IndexKind::Hash);
    cat.createIndex("idx_users_age", "users", "age", IndexKind::BTree);
    cat.createIndex("idx_orders_uid", "orders", "user_id", IndexKind::BTree);
    const std::string q = "SELECT u.name, c.name, o.total FROM users u JOIN cities c "
                          "ON u.city_id = c.id JOIN orders o ON o.user_id = u.id "
                          "WHERE u.age > 20 AND o.total <> 3 AND c.id = u.city_id";
    for (std::size_t a : {0U, 1U, 50U}) {
        for (std::size_t b : {0U, 1U, 50U}) {
            for (std::size_t c : {0U, 1U, 50U}) {
                auto p = planCounts(cat, q, {a, b, c});
                auto order = slotOrder(p);
                std::sort(order.begin(), order.end());
                EXPECT_EQ(order, (std::vector<std::size_t>{0, 1, 2}));
                EXPECT_EQ(placedConjuncts(*p.plan), allConjuncts(p.select()))
                    << a << "," << b << "," << c;
            }
        }
    }
}

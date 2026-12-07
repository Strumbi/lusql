// build / buildSource / runSelect / rowCountsOf (faza 9, korak 9b): SQL -> bound -> plan ->
// operatori -> rezultat, nad fixtureom iz §14. Parametrizirani put (IndexParam) provjerava se
// ručno izgrađenim planom, jer planer u ovom krugu ne bira indekse (9b.2).

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

#include "executor/build.h"
#include "executor/select.h"
#include "planner_test_util.h"

using namespace lusql;
using namespace lusql::testutil;
using namespace lusql::planner;
using executor::SelectResult;

namespace {

Value I(std::int64_t v) {
    return makeInt(v);
}
Value T(const char* s) {
    return makeText(s);
}
Value N() {
    return Value{kNull};
}

// §14: users(id,name,age,city_id), cities(id,name), orders(id,user_id,total).
class SelectFixture : public ::testing::Test {
  protected:
    void SetUp() override {
        cat = makeFixtureCatalog();
        for (const char* name : {"users", "cities", "orders"}) {
            const TableSchema& t = cat.getTable(name);
            std::vector<Type> types;
            for (const ColumnDef& c : t.columns) {
                types.push_back(c.type);
            }
            st.createTable(t.id, types);
        }
        users = cat.getTable("users").id;
        cities = cat.getTable("cities").id;
        orders = cat.getTable("orders").id;
        st.insert(users, {I(1), T("Ada"), I(30), I(10)});
        st.insert(users, {I(2), T("Ben"), N(), I(10)});
        st.insert(users, {I(3), T("Cy"), I(40), I(20)});
        st.insert(users, {I(1000), T("Zoe"), I(30), N()});
        st.insert(cities, {I(10), T("Zagreb")});
        st.insert(cities, {I(20), T("Split")});
        st.insert(cities, {I(30), T("Rijeka")});
        st.insert(orders, {I(1), I(1), I(50)});
        st.insert(orders, {I(2), I(1), I(20)});
        st.insert(orders, {I(3), I(3), I(99)});
        st.insert(orders, {I(4), I(1000), I(5)});
    }

    // Puni put kakav će ga zvati engine: bind -> rowCountsOf -> planSelect -> runSelect.
    SelectResult run(std::string_view sql) {
        auto stmt = bindSql(cat, sql);
        const auto& s = stmt->as<bound::BoundSelect>();
        const std::vector<std::size_t> counts = executor::rowCountsOf(s, st);
        PlanPtr plan = planSelect(s, counts);
        return executor::runSelect(s, *plan, st);
    }

    static std::vector<std::string> flat(const std::vector<Row>& rows) {
        std::vector<std::string> out;
        for (const Row& r : rows) {
            std::string line;
            for (std::size_t i = 0; i < r.size(); ++i) {
                line += (i ? "|" : "") + toSqlLiteral(r[i]);
            }
            out.push_back(line);
        }
        return out;
    }

    Catalog cat;
    InMemoryStorage st;
    TableId users = 0, cities = 0, orders = 0;
};

} // namespace

// --- upiti iz §14 --------------------------------------------------------------

TEST_F(SelectFixture, AgeGreaterThan30) {
    const auto r = run("SELECT name, age FROM users WHERE age > 30");
    EXPECT_EQ(r.columns, (std::vector<std::string>{"name", "age"}));
    EXPECT_EQ(r.rows, (std::vector<Row>{{T("Cy"), I(40)}}));
}

TEST_F(SelectFixture, AgeEquals30) {
    EXPECT_EQ(run("SELECT name FROM users WHERE age = 30").rows,
              (std::vector<Row>{{T("Ada")}, {T("Zoe")}}));
}

TEST_F(SelectFixture, AgeNotEquals30DoesNotReturnNullAge) {
    EXPECT_EQ(run("SELECT name FROM users WHERE age <> 30").rows, (std::vector<Row>{{T("Cy")}}));
}

TEST_F(SelectFixture, AgeIsNull) {
    EXPECT_EQ(run("SELECT name FROM users WHERE age IS NULL").rows, (std::vector<Row>{{T("Ben")}}));
}

TEST_F(SelectFixture, IdNotPresentGivesNoRows) {
    const auto r = run("SELECT * FROM users WHERE id = 999");
    EXPECT_TRUE(r.rows.empty());
    EXPECT_EQ(r.columns, (std::vector<std::string>{"id", "name", "age", "city_id"}));
}

TEST_F(SelectFixture, IdAbove127IsFound) {
    EXPECT_EQ(run("SELECT name FROM users WHERE id = 1000").rows, (std::vector<Row>{{T("Zoe")}}));
}

TEST_F(SelectFixture, TwoTableJoin) {
    const auto r = run("SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id");
    EXPECT_EQ(r.columns, (std::vector<std::string>{"u.name", "c.name"}));
    EXPECT_EQ(r.rows,
              (std::vector<Row>{
                  {T("Ada"), T("Zagreb")}, {T("Ben"), T("Zagreb")}, {T("Cy"), T("Split")}}));
}

TEST_F(SelectFixture, ThreeTableJoin) {
    const auto r = run("SELECT u.name, c.name, o.total FROM users u JOIN cities c "
                       "ON u.city_id = c.id JOIN orders o ON o.user_id = u.id");
    EXPECT_EQ(r.rows, (std::vector<Row>{{T("Ada"), T("Zagreb"), I(50)},
                                        {T("Ada"), T("Zagreb"), I(20)},
                                        {T("Cy"), T("Split"), I(99)}}));
}

TEST_F(SelectFixture, AmbiguousColumnIsRejectedByBinderBeforeAnyRowIsRead) {
    try {
        run("SELECT name FROM users JOIN cities ON users.city_id = cities.id");
        FAIL() << "očekivana greška";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::AmbiguousColumn);
    }
}

TEST_F(SelectFixture, GreaterOrEqual30WithBTreeIndexPresentNamesAreAdaCyZoe) {
    st.createIndex(users, "idx_users_age", 2, IndexKind::BTree);
    const auto r = run("SELECT name FROM users WHERE age >= 30");
    EXPECT_EQ(r.rows, (std::vector<Row>{{T("Ada")}, {T("Cy")}, {T("Zoe")}}));
}

TEST_F(SelectFixture, SelectStarOverJoinReturnsConcatenatedRowsInFromOrder) {
    const auto r = run("SELECT * FROM users u JOIN cities c ON u.city_id = c.id WHERE c.id = 20");
    EXPECT_EQ(r.columns, (std::vector<std::string>{"id", "name", "age", "city_id", "id", "name"}));
    EXPECT_EQ(r.rows, (std::vector<Row>{{I(3), T("Cy"), I(40), I(20), I(20), T("Split")}}));
}

TEST_F(SelectFixture, ProjectReordersAndRepeats) {
    const auto r = run("SELECT age, id, id FROM users WHERE id = 3");
    EXPECT_EQ(r.rows, (std::vector<Row>{{I(40), I(3), I(3)}}));
}

TEST_F(SelectFixture, EmptyTableAndConstantFalse) {
    EXPECT_TRUE(run("SELECT * FROM users WHERE 1 = 2").rows.empty());
    EXPECT_TRUE(run("SELECT u.id FROM users u JOIN cities c ON 1 = 2").rows.empty());
    // Kartezijev produkt: 4 x 3
    EXPECT_EQ(run("SELECT u.id FROM users u JOIN cities c ON TRUE").rows.size(), 12U);
}

TEST_F(SelectFixture, NullJoinKeysNeverMatch) {
    // Zoe ima city_id NULL; cities nema NULL id; NULL = NULL je UNKNOWN.
    st.insert(cities, {N(), T("NoId")});
    const auto r = run("SELECT u.name FROM users u JOIN cities c ON u.city_id = c.id "
                       "WHERE u.name = 'Zoe'");
    EXPECT_TRUE(r.rows.empty());
}

TEST_F(SelectFixture, SelfJoin) {
    const auto r = run("SELECT a.name, b.name FROM users a JOIN users b ON a.city_id = b.city_id "
                       "WHERE a.id < b.id");
    EXPECT_EQ(r.rows, (std::vector<Row>{{T("Ada"), T("Ben")}}));
}

// --- rowCountsOf ------------------------------------------------------------------

TEST_F(SelectFixture, RowCountsOfIsEmptyForSingleTable) {
    auto stmt = bindSql(cat, "SELECT * FROM users");
    EXPECT_TRUE(executor::rowCountsOf(stmt->as<bound::BoundSelect>(), st).empty());
}

TEST_F(SelectFixture, RowCountsOfIsPerSlotForJoin) {
    auto two = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    EXPECT_EQ(executor::rowCountsOf(two->as<bound::BoundSelect>(), st),
              (std::vector<std::size_t>{4, 3}));
    auto three = bindSql(cat, "SELECT * FROM orders o JOIN cities c ON o.id = c.id "
                              "JOIN users u ON u.id = o.user_id");
    EXPECT_EQ(executor::rowCountsOf(three->as<bound::BoundSelect>(), st),
              (std::vector<std::size_t>{4, 3, 4}));
}

TEST_F(SelectFixture, RowCountsOfDoesNotCountDeletedRows) {
    const RID extra = st.insert(cities, {I(40), T("Pula")});
    auto stmt = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& s = stmt->as<bound::BoundSelect>();
    EXPECT_EQ(executor::rowCountsOf(s, st), (std::vector<std::size_t>{4, 4}));
    st.remove(cities, extra);
    EXPECT_EQ(executor::rowCountsOf(s, st), (std::vector<std::size_t>{4, 3}));
}

// --- buildSource ----------------------------------------------------------------------

TEST_F(SelectFixture, BuildSourceIndexParamWithoutOuterThrowsInternal) {
    ScanAccess a;
    a.kind = Access::IndexParam;
    a.index = "idx_cities_id";
    a.column = 0;
    a.outerPos = 3;
    ScanPlan scan(1, cities, "cities", a, {}, SlotLayout::single(2, 1));
    EXPECT_INTERNAL_WITH(executor::buildSource(scan, st, nullptr), "outer row");
}

TEST_F(SelectFixture, BuildSourceSeqAndIndexEqReturnRidsAndRows) {
    st.createIndex(users, "idx_users_id", 0, IndexKind::Hash);
    ScanAccess eq;
    eq.kind = Access::IndexEq;
    eq.index = "idx_users_id";
    eq.column = 0;
    eq.key = I(1000);
    ScanPlan idx(0, users, "users", eq, {}, SlotLayout::single(1, 0));
    auto src = executor::buildSource(idx, st, nullptr);
    const auto items = drainItems(*src);
    ASSERT_EQ(items.size(), 1U);
    EXPECT_EQ(items[0].second[1], T("Zoe"));

    ScanPlan seq(0, users, "users", ScanAccess{}, {}, SlotLayout::single(1, 0));
    auto all = executor::buildSource(seq, st, nullptr);
    EXPECT_EQ(drainItems(*all).size(), 4U);
}

TEST_F(SelectFixture, BuildSourceIndexRangeMatchesSeqFilter) {
    st.createIndex(users, "idx_users_age", 2, IndexKind::BTree);
    ScanAccess rg;
    rg.kind = Access::IndexRange;
    rg.index = "idx_users_age";
    rg.column = 2;
    rg.range.lo = I(30);
    rg.range.loIncl = true;
    ScanPlan idx(0, users, "users", rg, {}, SlotLayout::single(1, 0));
    auto src = executor::buildSource(idx, st, nullptr);
    const auto items = drainItems(*src);
    ASSERT_EQ(items.size(), 3U);
    EXPECT_EQ(items[0].second[1], T("Ada"));
    EXPECT_EQ(items[1].second[1], T("Cy"));
    EXPECT_EQ(items[2].second[1], T("Zoe"));
}

// --- parametrizirani join kroz build ------------------------------------------------------

namespace {

std::vector<std::string> sortedFlat(const std::vector<Row>& rows) {
    std::vector<std::string> out;
    for (const Row& r : rows) {
        std::string line;
        for (std::size_t i = 0; i < r.size(); ++i) {
            line += (i ? "|" : "") + toSqlLiteral(r[i]);
        }
        out.push_back(line);
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

TEST_F(SelectFixture, IndexParamJoinGivesSameMultisetAsSeqJoin) {
    // Duplikati i NULL ključevi s obje strane, da multiskup nešto dokazuje.
    st.insert(cities, {I(10), T("Zagreb2")});
    st.insert(cities, {N(), T("NullCity")});
    st.insert(users, {I(5), T("Eve"), I(22), I(99)}); // nema grada
    st.insert(users, {I(6), T("Fay"), I(23), I(10)});
    st.createIndex(cities, "idx_cities_id", 0, IndexKind::Hash);

    auto stmt = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& sel = stmt->as<bound::BoundSelect>();
    const Conjuncts on = splitConjuncts(sel.joinConditions[0].get());
    SlotLayout jl;
    jl.offset = {0, 4};

    auto leftScan = [&] {
        return std::make_unique<const ScanPlan>(0, users, "users", ScanAccess{}, Conjuncts{},
                                                SlotLayout::single(2, 0));
    };
    auto seqRight = std::make_unique<const ScanPlan>(1, cities, "cities", ScanAccess{}, Conjuncts{},
                                                     SlotLayout::single(2, 1));
    JoinPlan seqJoin(leftScan(), std::move(seqRight), on, jl);

    for (const bool keepOn : {true, false}) {
        ScanAccess pa;
        pa.kind = Access::IndexParam;
        pa.index = "idx_cities_id";
        pa.column = 0;
        pa.outerPos = 3; // users.city_id u LIJEVOM retku
        pa.outerColumn = bound::BoundColumn{0, 3, Type::Integer};
        auto paramRight = std::make_unique<const ScanPlan>(1, cities, "cities", pa, Conjuncts{},
                                                           SlotLayout::single(2, 1));
        JoinPlan paramJoin(leftScan(), std::move(paramRight), keepOn ? on : Conjuncts{}, jl);

        const SelectResult a = executor::runSelect(sel, seqJoin, st);
        const SelectResult b = executor::runSelect(sel, paramJoin, st);
        EXPECT_FALSE(a.rows.empty());
        EXPECT_EQ(sortedFlat(a.rows), sortedFlat(b.rows)) << "keepOn=" << keepOn;
        // Isti redoslijed: vanjska petlja po RID-u, unutarnja po RID-u.
        EXPECT_EQ(flat(a.rows), flat(b.rows)) << "keepOn=" << keepOn;
    }
}

TEST_F(SelectFixture, IndexParamJoinWithNullOuterKeyYieldsNoRowsForThatOuterRow) {
    st.createIndex(cities, "idx_cities_id", 0, IndexKind::Hash);
    auto stmt = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& sel = stmt->as<bound::BoundSelect>();
    ScanAccess pa;
    pa.kind = Access::IndexParam;
    pa.index = "idx_cities_id";
    pa.column = 0;
    pa.outerPos = 3;
    pa.outerColumn = bound::BoundColumn{0, 3, Type::Integer};
    SlotLayout jl;
    jl.offset = {0, 4};
    JoinPlan j(std::make_unique<const ScanPlan>(0, users, "users", ScanAccess{}, Conjuncts{},
                                                SlotLayout::single(2, 0)),
               std::make_unique<const ScanPlan>(1, cities, "cities", pa, Conjuncts{},
                                                SlotLayout::single(2, 1)),
               Conjuncts{}, jl);
    const SelectResult r = executor::runSelect(sel, j, st);
    // Zoe (city_id NULL) otpada; ostala tri se spajaju.
    EXPECT_EQ(r.rows.size(), 3U);
    for (const Row& row : r.rows) {
        EXPECT_NE(row[1], T("Zoe"));
    }
}

// --- ponovno otvaranje ------------------------------------------------------------------

TEST_F(SelectFixture, BuiltTreeCanBeOpenedDrainedAndClosedTwiceWithSameResult) {
    const std::vector<std::string> queries = {
        "SELECT * FROM users",
        "SELECT name FROM users WHERE age > 30",
        "SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id",
        "SELECT u.name, c.name, o.total FROM users u JOIN cities c ON u.city_id = c.id "
        "JOIN orders o ON o.user_id = u.id",
        "SELECT * FROM users a JOIN users b ON a.id = b.id",
    };
    for (const std::string& q : queries) {
        auto stmt = bindSql(cat, q);
        const auto& s = stmt->as<bound::BoundSelect>();
        const PlanPtr plan = planSelect(s, executor::rowCountsOf(s, st));
        executor::OperatorPtr root = executor::build(*plan, st);
        const std::vector<Row> first = drain(*root);
        const std::vector<Row> second = drain(*root);
        EXPECT_FALSE(first.empty()) << q;
        EXPECT_EQ(first, second) << q;
        EXPECT_EQ(first, executor::runSelect(s, *plan, st).rows) << q;
    }
}

TEST_F(SelectFixture, ReopenAfterPartialDrainRestartsFromTheBeginning) {
    auto stmt =
        bindSql(cat, "SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& s = stmt->as<bound::BoundSelect>();
    const PlanPtr plan = planSelect(s, executor::rowCountsOf(s, st));
    executor::OperatorPtr root = executor::build(*plan, st);
    root->open();
    ASSERT_TRUE(root->next().has_value()); // jedan red pa close
    root->close();
    const std::vector<Row> all = drain(*root);
    EXPECT_EQ(all.size(), 3U);
}

TEST_F(SelectFixture, RunSelectDetectsWidthMismatchBetweenPlanAndOutput) {
    // Plan iz jednog upita, bound iz drugog s drugačijim brojem izlaznih stupaca -> internal.
    auto narrow = bindSql(cat, "SELECT * FROM users");
    auto wide = bindSql(cat, "SELECT id FROM users");
    PlanPtr plan = planSelect(narrow->as<bound::BoundSelect>(), {});
    EXPECT_INTERNAL_WITH(executor::runSelect(wide->as<bound::BoundSelect>(), *plan, st),
                         "result row");
}

// build / buildSource / runSelect / rowCountsOf (faza 9, korak 9b): SQL -> bound -> plan ->
// operatori -> rezultat, nad fixtureom iz §14. Parametrizirani put (IndexParam) provjerava se i
// ručno izgrađenim planom (rani testovi) i planom koji sam bira planer (IndexEquivalence, 9b.4):
// isti upit s indeksima i bez njih, u svakom stanju nakon mutacija, mora dati iste retke.

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>

#include "executor/build.h"
#include "executor/select.h"
#include "planner_test_util.h"
#include "storage_factory.h"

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
// Korak 11c.6: SelectFixture i IndexEquivalence idu nad InMemoryStorage i PersistentStorage
// (pool 16). TempDir je prvi član (uništava se zadnji, nakon storagea).
class SelectFixture : public ::testing::TestWithParam<StorageKind> {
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

    TempDir dir_;
    Catalog cat;
    std::unique_ptr<StorageEngine> owned_ = makeStorage(GetParam(), dir_);
    StorageEngine& st = *owned_;
    TableId users = 0, cities = 0, orders = 0;
};
INSTANTIATE_TEST_SUITE_P(Storages, SelectFixture,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

} // namespace

// --- upiti iz §14 --------------------------------------------------------------

TEST_P(SelectFixture, AgeGreaterThan30) {
    const auto r = run("SELECT name, age FROM users WHERE age > 30");
    EXPECT_EQ(r.columns, (std::vector<std::string>{"name", "age"}));
    EXPECT_EQ(r.rows, (std::vector<Row>{{T("Cy"), I(40)}}));
}

TEST_P(SelectFixture, AgeEquals30) {
    EXPECT_EQ(run("SELECT name FROM users WHERE age = 30").rows,
              (std::vector<Row>{{T("Ada")}, {T("Zoe")}}));
}

TEST_P(SelectFixture, AgeNotEquals30DoesNotReturnNullAge) {
    EXPECT_EQ(run("SELECT name FROM users WHERE age <> 30").rows, (std::vector<Row>{{T("Cy")}}));
}

TEST_P(SelectFixture, AgeIsNull) {
    EXPECT_EQ(run("SELECT name FROM users WHERE age IS NULL").rows, (std::vector<Row>{{T("Ben")}}));
}

TEST_P(SelectFixture, IdNotPresentGivesNoRows) {
    const auto r = run("SELECT * FROM users WHERE id = 999");
    EXPECT_TRUE(r.rows.empty());
    EXPECT_EQ(r.columns, (std::vector<std::string>{"id", "name", "age", "city_id"}));
}

TEST_P(SelectFixture, IdAbove127IsFound) {
    EXPECT_EQ(run("SELECT name FROM users WHERE id = 1000").rows, (std::vector<Row>{{T("Zoe")}}));
}

TEST_P(SelectFixture, TwoTableJoin) {
    const auto r = run("SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id");
    EXPECT_EQ(r.columns, (std::vector<std::string>{"u.name", "c.name"}));
    EXPECT_EQ(r.rows,
              (std::vector<Row>{
                  {T("Ada"), T("Zagreb")}, {T("Ben"), T("Zagreb")}, {T("Cy"), T("Split")}}));
}

TEST_P(SelectFixture, ThreeTableJoin) {
    const auto r = run("SELECT u.name, c.name, o.total FROM users u JOIN cities c "
                       "ON u.city_id = c.id JOIN orders o ON o.user_id = u.id");
    EXPECT_EQ(r.rows, (std::vector<Row>{{T("Ada"), T("Zagreb"), I(50)},
                                        {T("Ada"), T("Zagreb"), I(20)},
                                        {T("Cy"), T("Split"), I(99)}}));
}

TEST_P(SelectFixture, AmbiguousColumnIsRejectedByBinderBeforeAnyRowIsRead) {
    try {
        run("SELECT name FROM users JOIN cities ON users.city_id = cities.id");
        FAIL() << "očekivana greška";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::AmbiguousColumn);
    }
}

TEST_P(SelectFixture, GreaterOrEqual30WithBTreeIndexPresentNamesAreAdaCyZoe) {
    st.createIndex(users, "idx_users_age", 2, IndexKind::BTree);
    const auto r = run("SELECT name FROM users WHERE age >= 30");
    EXPECT_EQ(r.rows, (std::vector<Row>{{T("Ada")}, {T("Cy")}, {T("Zoe")}}));
}

TEST_P(SelectFixture, SelectStarOverJoinReturnsConcatenatedRowsInFromOrder) {
    const auto r = run("SELECT * FROM users u JOIN cities c ON u.city_id = c.id WHERE c.id = 20");
    EXPECT_EQ(r.columns, (std::vector<std::string>{"id", "name", "age", "city_id", "id", "name"}));
    EXPECT_EQ(r.rows, (std::vector<Row>{{I(3), T("Cy"), I(40), I(20), I(20), T("Split")}}));
}

TEST_P(SelectFixture, ProjectReordersAndRepeats) {
    const auto r = run("SELECT age, id, id FROM users WHERE id = 3");
    EXPECT_EQ(r.rows, (std::vector<Row>{{I(40), I(3), I(3)}}));
}

TEST_P(SelectFixture, EmptyTableAndConstantFalse) {
    EXPECT_TRUE(run("SELECT * FROM users WHERE 1 = 2").rows.empty());
    EXPECT_TRUE(run("SELECT u.id FROM users u JOIN cities c ON 1 = 2").rows.empty());
    // Kartezijev produkt: 4 x 3
    EXPECT_EQ(run("SELECT u.id FROM users u JOIN cities c ON TRUE").rows.size(), 12U);
}

TEST_P(SelectFixture, NullJoinKeysNeverMatch) {
    // Zoe ima city_id NULL; cities nema NULL id; NULL = NULL je UNKNOWN.
    st.insert(cities, {N(), T("NoId")});
    const auto r = run("SELECT u.name FROM users u JOIN cities c ON u.city_id = c.id "
                       "WHERE u.name = 'Zoe'");
    EXPECT_TRUE(r.rows.empty());
}

TEST_P(SelectFixture, SelfJoin) {
    const auto r = run("SELECT a.name, b.name FROM users a JOIN users b ON a.city_id = b.city_id "
                       "WHERE a.id < b.id");
    EXPECT_EQ(r.rows, (std::vector<Row>{{T("Ada"), T("Ben")}}));
}

// --- rowCountsOf ------------------------------------------------------------------

TEST_P(SelectFixture, RowCountsOfIsEmptyForSingleTable) {
    auto stmt = bindSql(cat, "SELECT * FROM users");
    EXPECT_TRUE(executor::rowCountsOf(stmt->as<bound::BoundSelect>(), st).empty());
}

TEST_P(SelectFixture, RowCountsOfIsPerSlotForJoin) {
    auto two = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    EXPECT_EQ(executor::rowCountsOf(two->as<bound::BoundSelect>(), st),
              (std::vector<std::size_t>{4, 3}));
    auto three = bindSql(cat, "SELECT * FROM orders o JOIN cities c ON o.id = c.id "
                              "JOIN users u ON u.id = o.user_id");
    EXPECT_EQ(executor::rowCountsOf(three->as<bound::BoundSelect>(), st),
              (std::vector<std::size_t>{4, 3, 4}));
}

TEST_P(SelectFixture, RowCountsOfDoesNotCountDeletedRows) {
    const RID extra = st.insert(cities, {I(40), T("Pula")});
    auto stmt = bindSql(cat, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& s = stmt->as<bound::BoundSelect>();
    EXPECT_EQ(executor::rowCountsOf(s, st), (std::vector<std::size_t>{4, 4}));
    st.remove(cities, extra);
    EXPECT_EQ(executor::rowCountsOf(s, st), (std::vector<std::size_t>{4, 3}));
}

// --- buildSource ----------------------------------------------------------------------

TEST_P(SelectFixture, BuildSourceIndexParamWithoutOuterThrowsInternal) {
    ScanAccess a;
    a.kind = Access::IndexParam;
    a.index = "idx_cities_id";
    a.column = 0;
    a.outerPos = 3;
    ScanPlan scan(1, cities, "cities", a, {}, SlotLayout::single(2, 1));
    EXPECT_INTERNAL_WITH(executor::buildSource(scan, st, nullptr), "outer row");
}

TEST_P(SelectFixture, BuildSourceSeqAndIndexEqReturnRidsAndRows) {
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

TEST_P(SelectFixture, BuildSourceIndexRangeMatchesSeqFilter) {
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

TEST_P(SelectFixture, IndexParamJoinGivesSameMultisetAsSeqJoin) {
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

TEST_P(SelectFixture, IndexParamJoinWithNullOuterKeyYieldsNoRowsForThatOuterRow) {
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

TEST_P(SelectFixture, BuiltTreeCanBeOpenedDrainedAndClosedTwiceWithSameResult) {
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

TEST_P(SelectFixture, ReopenAfterPartialDrainRestartsFromTheBeginning) {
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

TEST_P(SelectFixture, RunSelectDetectsWidthMismatchBetweenPlanAndOutput) {
    // Plan iz jednog upita, bound iz drugog s drugačijim brojem izlaznih stupaca -> internal.
    auto narrow = bindSql(cat, "SELECT * FROM users");
    auto wide = bindSql(cat, "SELECT id FROM users");
    PlanPtr plan = planSelect(narrow->as<bound::BoundSelect>(), {});
    EXPECT_INTERNAL_WITH(executor::runSelect(wide->as<bound::BoundSelect>(), *plan, st),
                         "result row");
}

// --- 9b.4 / §8: indeks i scan daju iste retke ------------------------------------------------
//
// Dva okruženja s istim podacima: `plain` bez indeksa (sve je SeqScan) i `indexed` s indeksima.
// Isti upit mora dati isti niz (jedna tablica) odnosno isti sortirani multiskup (join) u oba, u
// početnom stanju i nakon svake mutacije. Treći izvor istine je model u C++-u (users) koji ne
// prolazi kroz planer ni executor.

namespace {

struct U {
    std::int64_t id;
    std::string name;
    std::optional<std::int64_t> age;
    std::optional<std::int64_t> city;

    Row row() const { return {I(id), T(name.c_str()), age ? I(*age) : N(), city ? I(*city) : N()}; }
};

// Okruženje: fixture catalog + storage, opcionalno s indeksima, i model tablice users.
struct Env {
    TempDir dir; // prvi član: uništava se zadnji
    Catalog cat;
    std::unique_ptr<StorageEngine> owned;
    StorageEngine& st;
    bool indexed;
    TableId users = 0, cities = 0, orders = 0;
    std::vector<std::optional<U>> model; // po RID-u (insert-redoslijed), nullopt = obrisan
    std::vector<RID> userRids;

    Env(bool withIndexes, StorageKind kind)
        : owned(makeStorage(kind, dir)), st(*owned), indexed(withIndexes) {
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
        if (indexed) {
            addIndex("ix_u_id", "users", "id", IndexKind::Hash);
            addIndex("ix_u_age", "users", "age", IndexKind::BTree);
            addIndex("ix_u_name", "users", "name", IndexKind::Hash);
            addIndex("ix_u_city", "users", "city_id", IndexKind::Hash);
            addIndex("ix_c_id", "cities", "id", IndexKind::BTree);
            addIndex("ix_o_id", "orders", "id", IndexKind::BTree);
            addIndex("ix_o_uid", "orders", "user_id", IndexKind::Hash);
            addIndex("ix_o_total", "orders", "total", IndexKind::BTree);
        }
        // Deterministički podaci s duplikatima, NULL-ovima i ključevima bez para.
        for (std::int64_t i = 1; i <= 40; ++i) {
            addUser(U{i, "n" + std::to_string(i % 7),
                      i % 5 == 0 ? std::nullopt : std::optional<std::int64_t>(20 + (i * 7) % 9),
                      i % 11 == 0 ? std::nullopt : std::optional<std::int64_t>(10 * (1 + i % 5))});
        }
        addUser(U{7, "dup", 22, 20}); // duplikat ključa id = 7
        const std::pair<std::optional<std::int64_t>, const char*> cs[] = {
            {10, "c10"}, {20, "c20"}, {20, "c20b"},
            {30, "c30"}, {40, "c40"}, {std::nullopt, "cnull"},
            {60, "c60"}};
        for (const auto& [id, nm] : cs) {
            st.insert(cities, {id ? I(*id) : N(), T(nm)});
        }
        for (std::int64_t i = 1; i <= 60; ++i) {
            st.insert(orders, {I(i), i % 13 == 0 ? N() : I((i * 3) % 47), I((i * 11) % 100)});
        }
    }

    void addIndex(const char* name, const char* table, const char* column, IndexKind k) {
        cat.createIndex(name, table, column, k);
        const TableSchema& t = cat.getTable(table);
        st.createIndex(t.id, name, *t.columnIndex(column), k);
    }

    void addUser(const U& u) {
        userRids.push_back(st.insert(users, u.row()));
        model.push_back(u);
    }

    void deleteUsers(const std::function<bool(const U&)>& pred) {
        for (std::size_t i = 0; i < model.size(); ++i) {
            if (model[i] && pred(*model[i])) {
                st.remove(users, userRids[i]);
                model[i] = std::nullopt;
            }
        }
    }

    void updateUsers(const std::function<bool(const U&)>& pred,
                     const std::function<void(U&)>& change) {
        for (std::size_t i = 0; i < model.size(); ++i) {
            if (model[i] && pred(*model[i])) {
                change(*model[i]);
                st.update(users, userRids[i], model[i]->row());
            }
        }
    }

    // Brisanje/izmjena u tablici bez modela: RID-ovi se najprije prikupe pa se tek onda mijenja.
    std::vector<ScanItem> items(TableId t) {
        std::vector<ScanItem> out;
        auto it = st.scan(t);
        while (auto x = it->next()) {
            out.push_back(std::move(*x));
        }
        return out;
    }
    void deleteWhere(TableId t, std::size_t col, const std::function<bool(const Value&)>& pred) {
        for (const ScanItem& x : items(t)) {
            if (pred(x.second[col])) {
                st.remove(t, x.first);
            }
        }
    }
    void updateWhere(TableId t, std::size_t col, const std::function<bool(const Value&)>& pred,
                     std::size_t setCol, const Value& v) {
        for (ScanItem& x : items(t)) {
            if (pred(x.second[col])) {
                x.second[setCol] = v;
                st.update(t, x.first, x.second);
            }
        }
    }

    Planned plan(std::string_view sql) {
        Planned p;
        p.stmt = bindSql(cat, sql);
        p.plan = planSelect(p.select(), executor::rowCountsOf(p.select(), st));
        return p;
    }

    SelectResult run(std::string_view sql) {
        Planned p = plan(sql);
        return executor::runSelect(p.select(), *p.plan, st);
    }

    std::vector<Row> modelRows(const std::function<bool(const U&)>& pred) const {
        std::vector<Row> out;
        for (const auto& u : model) {
            if (u && pred(*u)) {
                out.push_back(u->row());
            }
        }
        return out;
    }
};

std::vector<std::string> msFlat(const std::vector<Row>& rows) {
    return sortedFlat(rows);
}

bool usesAccess(const Planned& p, Access k) {
    for (const ScanPlan* s : walk(*p.plan).scans) {
        if (s->access.kind == k) {
            return true;
        }
    }
    return false;
}

struct SingleQ {
    const char* where;
    Access expected; // pristup LISTA u okruženju s indeksima
    std::function<bool(const U&)> oracle;
};

std::vector<SingleQ> singleTableQueries() {
    auto age = [](const U& u) { return u.age; };
    return {
        {"id = 7", Access::IndexEq, [](const U& u) { return u.id == 7; }},
        {"id = 999", Access::IndexEq, [](const U& u) { return u.id == 999; }},
        {"id > 30", Access::Seq, [](const U& u) { return u.id > 30; }}, // id je samo HASH
        {"age = 22", Access::IndexEq, [=](const U& u) { return age(u) == 22; }},
        {"age > 24", Access::IndexRange, [=](const U& u) { return age(u) && *age(u) > 24; }},
        {"age >= 24", Access::IndexRange, [=](const U& u) { return age(u) && *age(u) >= 24; }},
        {"age < 22", Access::IndexRange, [=](const U& u) { return age(u) && *age(u) < 22; }},
        {"age <= 22", Access::IndexRange, [=](const U& u) { return age(u) && *age(u) <= 22; }},
        {"28 > age", Access::IndexRange, [=](const U& u) { return age(u) && *age(u) < 28; }},
        {"age BETWEEN 21 AND 25", Access::IndexRange,
         [=](const U& u) { return age(u) && *age(u) >= 21 && *age(u) <= 25; }},
        {"age > 1 AND age >= 1", Access::IndexRange,
         [=](const U& u) { return age(u).has_value(); }},
        {"age > 30 AND age < 20", Access::IndexRange, [](const U&) { return false; }},
        {"age >= 22 AND age <= 22", Access::IndexRange, [=](const U& u) { return age(u) == 22; }},
        {"name = 'n3'", Access::IndexEq, [](const U& u) { return u.name == "n3"; }},
        {"age = 22 AND name = 'n1'", Access::IndexEq,
         [=](const U& u) { return age(u) == 22 && u.name == "n1"; }},
        {"city_id = 20 AND age > 22", Access::IndexEq,
         [=](const U& u) { return u.city == 20 && age(u) && *age(u) > 22; }},
        {"age > 22 AND id = 7", Access::IndexEq,
         [=](const U& u) { return u.id == 7 && age(u) && *age(u) > 22; }},
        // Oblici koji NE smiju ići na indeks; NULL se ne upisuje u indeks.
        {"age IS NULL", Access::Seq, [=](const U& u) { return !age(u); }},
        {"age IS NOT NULL", Access::Seq, [=](const U& u) { return age(u).has_value(); }},
        {"age <> 22", Access::Seq, [=](const U& u) { return age(u) && *age(u) != 22; }},
        {"age = NULL", Access::Seq, [](const U&) { return false; }},
        {"age BETWEEN NULL AND 30", Access::Seq, [](const U&) { return false; }},
        {"age BETWEEN 20 AND NULL", Access::Seq, [](const U&) { return false; }},
        {"age NOT BETWEEN 21 AND 25", Access::Seq,
         [=](const U& u) { return age(u) && (*age(u) < 21 || *age(u) > 25); }},
        {"NOT (age = 22)", Access::Seq, [=](const U& u) { return age(u) && *age(u) != 22; }},
        {"age = 22 OR age = 23", Access::Seq,
         [=](const U& u) { return age(u) == 22 || age(u) == 23; }},
        {"id = city_id", Access::Seq, [](const U& u) { return u.city && u.id == *u.city; }},
    };
}

class IndexEquivalence : public ::testing::TestWithParam<StorageKind> {};
INSTANTIATE_TEST_SUITE_P(Storages, IndexEquivalence,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

} // namespace

TEST_P(IndexEquivalence, SingleTableSameRowsInSameOrderAsScanInEveryState) {
    Env plain(false, GetParam());
    Env idx(true, GetParam());
    const std::vector<SingleQ> qs = singleTableQueries();

    auto check = [&](const char* stage) {
        for (const SingleQ& q : qs) {
            const std::string sql = std::string("SELECT * FROM users WHERE ") + q.where;
            SCOPED_TRACE(std::string(stage) + ": " + sql);
            const Planned pp = plain.plan(sql);
            EXPECT_TRUE(usesAccess(pp, Access::Seq));
            const Planned pi = idx.plan(sql);
            ASSERT_EQ(walk(*pi.plan).scans.size(), 1U);
            EXPECT_EQ(walk(*pi.plan).scans[0]->access.kind, q.expected); // upit nije trivijalan
            const SelectResult a = executor::runSelect(pp.select(), *pp.plan, plain.st);
            const SelectResult b = executor::runSelect(pi.select(), *pi.plan, idx.st);
            EXPECT_EQ(a.rows, b.rows);                    // isti niz, uključujući redoslijed
            EXPECT_EQ(a.rows, plain.modelRows(q.oracle)); // i jednak modelu
            EXPECT_EQ(b.columns, a.columns);
        }
    };

    check("initial");

    const auto del7 = [](const U& u) { return u.id == 7; };
    // 1. brisanje iz sredine (oba retka s id = 7, jedan je na kraju) pa svi s age = 22
    for (Env* e : {&plain, &idx}) {
        e->deleteUsers(del7);
        e->deleteUsers([](const U& u) { return u.age == 22; });
    }
    check("after delete from the middle");

    // 2. izmjene: age -> NULL, age -> 99, promjena name i city_id
    for (Env* e : {&plain, &idx}) {
        e->updateUsers([](const U& u) { return u.id == 3; }, [](U& u) { u.age = std::nullopt; });
        e->updateUsers([](const U& u) { return u.id == 4; }, [](U& u) { u.age = 99; });
        e->updateUsers([](const U& u) { return u.id == 6; }, [](U& u) { u.name = "n3"; });
        e->updateUsers([](const U& u) { return u.id == 8; }, [](U& u) { u.city = 20; });
        e->updateUsers([](const U& u) { return u.id == 9; }, [](U& u) { u.id = 7; });
    }
    check("after update");

    // 3. novi retci poslije brisanja (RID-ovi se ne ponovno koriste)
    for (Env* e : {&plain, &idx}) {
        e->addUser(U{7, "n3", 22, 20});
        e->addUser(U{500, "n1", std::nullopt, std::nullopt});
        e->addUser(U{501, "n1", 22, 20});
    }
    check("after insert");

    // 4. izmjena na obrisanom ključu: sve preostale s id = 7 obrisane
    for (Env* e : {&plain, &idx}) {
        e->deleteUsers(del7);
    }
    check("after deleting every id=7");
}

TEST_P(IndexEquivalence, DeletedRowIsNeverReturnedByScanNorByIndex) {
    Env idx(true, GetParam());
    idx.deleteUsers([](const U& u) { return u.id == 7; });
    for (const char* sql :
         {"SELECT * FROM users WHERE id = 7", "SELECT * FROM users",
          "SELECT * FROM users WHERE age >= 0", "SELECT * FROM users WHERE name = 'dup'",
          "SELECT * FROM users WHERE city_id = 20"}) {
        for (const Row& r : idx.run(sql).rows) {
            EXPECT_NE(r[0], I(7)) << sql;
        }
    }
}

namespace {

struct JoinQ {
    const char* sql;
    bool expectParam; // u okruženju s indeksima planer koristi IndexParam
};

const JoinQ kJoinQueries[] = {
    {"SELECT u.id, u.name, c.id, c.name FROM users u JOIN cities c ON u.city_id = c.id", true},
    {"SELECT u.id, u.name, c.id, c.name FROM cities c JOIN users u ON c.id = u.city_id", true},
    {"SELECT o.id, u.name FROM orders o JOIN users u ON o.user_id = u.id", true},
    {"SELECT o.id, u.name FROM users u JOIN orders o ON o.user_id = u.id", true},
    {"SELECT u.id, c.id, o.id FROM users u JOIN cities c ON u.city_id = c.id "
     "JOIN orders o ON o.user_id = u.id",
     true},
    {"SELECT u.id, c.id, o.id FROM users u JOIN cities c ON u.city_id = c.id "
     "JOIN orders o ON o.user_id = u.id WHERE u.age > 24 AND c.name <> 'c10' AND o.total < 50",
     true},
    {"SELECT a.id, b.id FROM users a JOIN users b ON a.city_id = b.city_id WHERE a.id < b.id",
     true},
    {"SELECT u.id, o.id FROM users u JOIN orders o ON o.user_id = u.id AND o.total > 30", true},
    {"SELECT u.id, c.id FROM users u JOIN cities c ON u.age > c.id", false}, // bez jednakosti
    {"SELECT u.id, c.id FROM users u JOIN cities c ON TRUE WHERE u.id < 3", false},
    {"SELECT u.id, c.id FROM users u JOIN cities c ON u.city_id = c.id OR u.id = c.id", false},
};

} // namespace

TEST_P(IndexEquivalence, JoinGivesTheSameMultisetWithAndWithoutIndexesInEveryState) {
    Env plain(false, GetParam());
    Env idx(true, GetParam());

    auto check = [&](const char* stage) {
        for (const JoinQ& q : kJoinQueries) {
            SCOPED_TRACE(std::string(stage) + ": " + q.sql);
            const Planned pi = idx.plan(q.sql);
            EXPECT_EQ(usesAccess(pi, Access::IndexParam), q.expectParam);
            const SelectResult a = plain.run(q.sql);
            const SelectResult b = idx.run(q.sql);
            EXPECT_EQ(a.columns, b.columns);
            EXPECT_EQ(msFlat(a.rows), msFlat(b.rows));
        }
    };
    check("initial");

    for (Env* e : {&plain, &idx}) { // brisanje iz sredine u sve tri tablice
        e->deleteUsers([](const U& u) { return u.id % 4 == 0; });
        e->deleteWhere(e->cities, 0, [](const Value& v) { return v == I(20); });
        e->deleteWhere(e->orders, 2,
                       [](const Value& v) { return compare(v, CmpOp::Lt, I(30)) == Tri::True; });
    }
    check("after delete");

    for (Env* e : {&plain, &idx}) { // izmjene ključeva koji sudjeluju u joinu
        e->updateUsers([](const U& u) { return u.id % 6 == 1; },
                       [](U& u) { u.city = std::nullopt; });
        e->updateUsers([](const U& u) { return u.id == 2; }, [](U& u) { u.city = 30; });
        e->updateWhere(e->cities, 0, [](const Value& v) { return v == I(30); }, 0, I(40));
        e->updateWhere(e->orders, 1, [](const Value& v) { return v == I(3); }, 1, N());
        e->updateWhere(e->orders, 0, [](const Value& v) { return v == I(5); }, 1, I(1));
        e->st.insert(e->cities, {I(10), T("c10again")});
        e->st.insert(e->orders, {I(900), I(2), I(7)});
    }
    check("after update and insert");
}

TEST_P(IndexEquivalence, JoinResultDoesNotDependOnFromOrderAndColumnsFollowTheQuery) {
    for (const bool indexed : {false, true}) {
        Env env(indexed, GetParam());
        SCOPED_TRACE(indexed ? "indexed" : "plain");
        // Sva tri tablice, svih 6 permutacija; uvjeti u WHERE da bi svaki redoslijed bio dopušten.
        const char* tabs[3] = {"users u", "cities c", "orders o"};
        int p[3] = {0, 1, 2};
        std::vector<std::string> reference;
        do {
            const std::string sql =
                std::string("SELECT u.id, u.name, c.id, c.name, o.id, o.total FROM ") + tabs[p[0]] +
                " JOIN " + tabs[p[1]] + " ON TRUE JOIN " + tabs[p[2]] +
                " ON TRUE WHERE u.city_id = c.id AND o.user_id = u.id";
            SCOPED_TRACE(sql);
            const SelectResult r = env.run(sql);
            EXPECT_EQ(r.columns, (std::vector<std::string>{"u.id", "u.name", "c.id", "c.name",
                                                           "o.id", "o.total"}));
            const auto got = msFlat(r.rows);
            if (reference.empty()) {
                reference = got;
                EXPECT_FALSE(reference.empty());
            }
            EXPECT_EQ(got, reference);
        } while (std::next_permutation(p, p + 3));
    }
    // Isti rezultat i između okruženja.
    Env a(false, GetParam());
    Env b(true, GetParam());
    const char* q = "SELECT u.id, c.id, o.id FROM orders o JOIN cities c ON TRUE JOIN users u ON "
                    "u.city_id = c.id AND o.user_id = u.id";
    EXPECT_EQ(msFlat(a.run(q).rows), msFlat(b.run(q).rows));
}

TEST_P(IndexEquivalence, TwoTableFromOrderSwapGivesSameMultisetAndSelectStarFollowsFromOrder) {
    for (const bool indexed : {false, true}) {
        Env env(indexed, GetParam());
        SCOPED_TRACE(indexed ? "indexed" : "plain");
        const SelectResult ab = env.run("SELECT u.id, u.name, u.age, u.city_id, c.id, c.name "
                                        "FROM users u JOIN cities c ON u.city_id = c.id");
        const SelectResult ba = env.run("SELECT u.id, u.name, u.age, u.city_id, c.id, c.name "
                                        "FROM cities c JOIN users u ON u.city_id = c.id");
        EXPECT_FALSE(ab.rows.empty());
        EXPECT_EQ(msFlat(ab.rows), msFlat(ba.rows));

        // SELECT *: stupci idu FROM redoslijedom, neovisno o redoslijedu joina.
        const SelectResult cu = env.run("SELECT * FROM cities c JOIN users u ON u.city_id = c.id");
        EXPECT_EQ(cu.columns,
                  (std::vector<std::string>{"id", "name", "id", "name", "age", "city_id"}));
        std::vector<Row> permuted; // (u..., c...) -> (c..., u...)
        for (const Row& r : ab.rows) {
            permuted.push_back({r[4], r[5], r[0], r[1], r[2], r[3]});
        }
        EXPECT_EQ(msFlat(cu.rows), msFlat(permuted));
        const SelectResult uc = env.run("SELECT * FROM users u JOIN cities c ON u.city_id = c.id");
        EXPECT_EQ(msFlat(uc.rows), msFlat(ab.rows));
    }
}

TEST_P(IndexEquivalence, NullKeysNeverJoinThroughIndexParam) {
    Env env(true, GetParam());
    const char* sql = "SELECT u.id, u.city_id, c.id FROM users u JOIN cities c ON u.city_id = c.id";
    const Planned p = env.plan(sql);
    ASSERT_TRUE(usesAccess(p, Access::IndexParam));
    const SelectResult r = executor::runSelect(p.select(), *p.plan, env.st);
    std::size_t expected = 0;
    for (const auto& u : env.model) {
        if (!u || !u->city) {
            continue;
        }
        for (const ScanItem& c : env.items(env.cities)) {
            expected += (c.second[0] == I(*u->city)) ? 1U : 0U;
        }
    }
    EXPECT_GT(expected, 0U);
    EXPECT_EQ(r.rows.size(), expected);
    for (const Row& row : r.rows) {
        EXPECT_FALSE(isNull(row[1]));
        EXPECT_FALSE(isNull(row[2]));
        EXPECT_EQ(row[1], row[2]);
    }
    // Korisnici s NULL city_id i grad s NULL id postoje, a ne pojavljuju se u rezultatu.
    bool anyNullUser = false;
    for (const auto& u : env.model) {
        anyNullUser = anyNullUser || (u && !u->city);
    }
    EXPECT_TRUE(anyNullUser);
    // Isti upit s obrnutom ulogom (NULL ključ na strani s indeksom).
    const Planned q = env.plan("SELECT c.id, u.id FROM cities c JOIN users u ON c.id = u.city_id");
    EXPECT_EQ(executor::runSelect(q.select(), *q.plan, env.st).rows.size(), expected);
}

TEST_P(IndexEquivalence, TreeWithIndexParamCanBeOpenedDrainedAndClosedTwice) {
    Env env(true, GetParam());
    const char* queries[] = {
        "SELECT u.id, c.id FROM users u JOIN cities c ON u.city_id = c.id",
        ("SELECT u.id, c.id, o.id FROM users u JOIN cities c ON u.city_id = c.id "
         "JOIN orders o ON o.user_id = u.id"),
        "SELECT a.id, b.id FROM users a JOIN users b ON a.city_id = b.city_id",
        "SELECT * FROM users WHERE age >= 24",
    };
    for (const char* sql : queries) {
        SCOPED_TRACE(sql);
        const Planned p = env.plan(sql);
        executor::OperatorPtr root = executor::build(*p.plan, env.st);
        const std::vector<Row> first = drain(*root);
        const std::vector<Row> second = drain(*root);
        EXPECT_FALSE(first.empty());
        EXPECT_EQ(first, second);
        // djelomično iscrpljivanje pa zatvaranje, pa ponovno
        root->open();
        ASSERT_TRUE(root->next().has_value());
        root->close();
        EXPECT_EQ(drain(*root), first);
        EXPECT_EQ(executor::runSelect(p.select(), *p.plan, env.st).rows, first);
    }
    // Za join barem jedan plan stvarno koristi IndexParam (inače test ništa ne dokazuje).
    EXPECT_TRUE(usesAccess(env.plan(queries[0]), Access::IndexParam));
    EXPECT_TRUE(usesAccess(env.plan(queries[1]), Access::IndexParam));
}

// --- A3: raspon nad stupcem koji ima samo HASH indeks ---------------------------------------

TEST_P(IndexEquivalence, RangeOnHashOnlyColumnIsSeqAndExecutesWithoutThrowing) {
    Env plain(false, GetParam());
    Env idx(true, GetParam()); // users.id i users.name imaju samo HASH
    for (const char* where :
         {"id > 30", "id < 5", "id >= 30", "id <= 5", "id BETWEEN 5 AND 12", "10 < id",
          "id > 3 AND id < 9", "name >= 'n3'", "name BETWEEN 'n1' AND 'n3'"}) {
        const std::string sql = std::string("SELECT * FROM users WHERE ") + where;
        SCOPED_TRACE(sql);
        const Planned p = idx.plan(sql);
        const auto scans = walk(*p.plan).scans;
        ASSERT_EQ(scans.size(), 1U);
        EXPECT_EQ(scans[0]->access.kind, Access::Seq);
        EXPECT_FALSE(scans[0]->filter.empty());
        SelectResult r;
        ASSERT_NO_THROW(r = executor::runSelect(p.select(), *p.plan, idx.st));
        EXPECT_FALSE(r.rows.empty());
        EXPECT_EQ(r.rows, plain.run(sql).rows);
    }
}

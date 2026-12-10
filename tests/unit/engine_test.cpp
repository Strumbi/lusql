// Engine::execute (faza 10, korak 10.1/10.2): oblik Resulta, fixture §14 i §13 kroz fasadu.

#include <gtest/gtest.h>

#include <string>
#include <variant>
#include <vector>

#include "engine_test_util.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

using Rows = std::vector<std::string>;

// Svi testovi ove datoteke idu nad oba storagea (korak 11c.6): Memory i Persistent (pool 16).
// TempDir je član PRIJE Enginea: Engine drži flock u tom direktoriju pa se uništava prvi.
class EngineBasic : public ::testing::TestWithParam<StorageKind> {
  protected:
    TempDir dir_;
    Engine e = makeFixtureEngine(GetParam(), dir_);
};
INSTANTIATE_TEST_SUITE_P(Storages, EngineBasic,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

class EngineResult : public ::testing::TestWithParam<StorageKind> {
  protected:
    TempDir dir_;
    Engine e = makeEngine(GetParam(), dir_); // prazna baza
};
INSTANTIATE_TEST_SUITE_P(Storages, EngineResult,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

// ---- Oblik rezultata ----

TEST_P(EngineResult, CreateReturnsOk) {
    EXPECT_EQ(e.execute("CREATE TABLE t (a INTEGER, b TEXT)"), Result{Ok{}});
    EXPECT_EQ(e.execute("CREATE INDEX i ON t(a) USING HASH;"), Result{Ok{}});
    EXPECT_EQ(e.execute("ALTER TABLE t ADD COLUMN c INTEGER"), Result{Ok{}});
    EXPECT_EQ(e.execute("DROP TABLE t"), Result{Ok{}});
}

TEST_P(EngineResult, InsertReturnsAffectedCount) {
    ASSERT_EQ(e.execute("CREATE TABLE t (a INTEGER)"), Result{Ok{}});
    EXPECT_EQ(e.execute("INSERT INTO t VALUES (1),(2),(3)"), Result{Affected{3}});
    EXPECT_EQ(e.execute("INSERT INTO t VALUES (4)"), Result{Affected{1}});
}

TEST_P(EngineBasic, UpdateAndDeleteReturnExactCounts) {
    EXPECT_EQ(e.execute("UPDATE users SET city_id = 99 WHERE age = 30"), Result{Affected{2}});
    EXPECT_EQ(e.execute("UPDATE users SET city_id = 99"), Result{Affected{4}});
    EXPECT_EQ(e.execute("DELETE FROM users WHERE age = 30"), Result{Affected{2}});
    EXPECT_EQ(e.execute("DELETE FROM users"), Result{Affected{2}});
}

TEST_P(EngineBasic, NoMatchGivesAffectedZero) {
    EXPECT_EQ(e.execute("UPDATE users SET age = 1 WHERE id = 999"), Result{Affected{0}});
    EXPECT_EQ(e.execute("DELETE FROM users WHERE id = 999"), Result{Affected{0}});
    EXPECT_EQ(select(e, "SELECT * FROM users").size(), 4u);
}

TEST_P(EngineBasic, SelectColumnsCarryNamesAndTypes) {
    const RowSet rs = rowsOk(e.execute("SELECT name, age FROM users WHERE age > 30"));
    EXPECT_EQ(rs.columns,
              (std::vector<ResultColumn>{{"name", Type::Text}, {"age", Type::Integer}}));
    EXPECT_EQ(rowTexts(rs), (Rows{"'Cy'|40"}));
    ASSERT_EQ(rs.rows.size(), 1u);
    EXPECT_EQ(rs.rows[0], (Row{makeText("Cy"), makeInt(40)}));
}

TEST_P(EngineBasic, SelectStarUsesSchemaNames) {
    const RowSet rs = rowsOk(e.execute("SELECT * FROM users WHERE id = 1"));
    EXPECT_EQ(rs.columns, (std::vector<ResultColumn>{{"id", Type::Integer},
                                                     {"name", Type::Text},
                                                     {"age", Type::Integer},
                                                     {"city_id", Type::Integer}}));
    EXPECT_EQ(rowTexts(rs), (Rows{"1|'Ada'|30|10"}));
}

TEST_P(EngineBasic, QualifiedNamesAreKeptAsWritten) {
    const RowSet rs =
        rowsOk(e.execute("SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id"));
    EXPECT_EQ(rs.columns,
              (std::vector<ResultColumn>{{"u.name", Type::Text}, {"c.name", Type::Text}}));
}

TEST_P(EngineBasic, ColumnOrderFollowsSelectListNotJoinOrder) {
    const RowSet a =
        rowsOk(e.execute("SELECT c.name, u.name FROM users u JOIN cities c ON u.city_id = c.id"));
    EXPECT_EQ(a.columns,
              (std::vector<ResultColumn>{{"c.name", Type::Text}, {"u.name", Type::Text}}));
    EXPECT_EQ(sorted(rowTexts(a)), (Rows{"'Split'|'Cy'", "'Zagreb'|'Ada'", "'Zagreb'|'Ben'"}));
    const RowSet b =
        rowsOk(e.execute("SELECT u.name, c.name FROM cities c JOIN users u ON u.city_id = c.id"));
    EXPECT_EQ(b.columns,
              (std::vector<ResultColumn>{{"u.name", Type::Text}, {"c.name", Type::Text}}));
    EXPECT_EQ(sorted(rowTexts(b)), (Rows{"'Ada'|'Zagreb'", "'Ben'|'Zagreb'", "'Cy'|'Split'"}));
}

TEST_P(EngineBasic, DuplicateOutputNamesAreAllowed) {
    const RowSet rs = rowsOk(e.execute("SELECT name, name FROM users WHERE id = 1"));
    EXPECT_EQ(rs.columns, (std::vector<ResultColumn>{{"name", Type::Text}, {"name", Type::Text}}));
    EXPECT_EQ(rowTexts(rs), (Rows{"'Ada'|'Ada'"}));
}

TEST_P(EngineResult, EmptyTableGivesRowSetWithColumnsAndNoRows) {
    ASSERT_EQ(e.execute("CREATE TABLE t (a INTEGER, b TEXT)"), Result{Ok{}});
    const RowSet rs = rowsOk(e.execute("SELECT * FROM t"));
    EXPECT_EQ(rs.columns, (std::vector<ResultColumn>{{"a", Type::Integer}, {"b", Type::Text}}));
    EXPECT_TRUE(rs.rows.empty());
    const RowSet f = rowsOk(e.execute("SELECT b FROM t WHERE a = 1"));
    EXPECT_EQ(f.columns, (std::vector<ResultColumn>{{"b", Type::Text}}));
    EXPECT_TRUE(f.rows.empty());
}

TEST_P(EngineResult, DropTableIfExistsOnMissingIsOk) {
    EXPECT_EQ(e.execute("DROP TABLE IF EXISTS nope"), Result{Ok{}});
    EXPECT_TRUE(e.tables().empty());
}

TEST_P(EngineResult, TrailingSemicolonAndWhitespaceAccepted) {
    EXPECT_EQ(e.execute("  CREATE TABLE t (a INTEGER) ;  \n"), Result{Ok{}});
    EXPECT_EQ(e.execute("-- komentar\nINSERT INTO t VALUES (1); -- kraj"), Result{Affected{1}});
}

// ---- Tablica iz §14 (sve s indeksima idx_users_id HASH i idx_users_age BTREE) ----

struct QueryCase {
    const char* name;
    const char* sql;
    std::vector<std::string> columns;
    Rows rows;
    bool ordered; // true: §14 propisuje redoslijed, usporedba je doslovna
};

class Fixture14 : public ::testing::TestWithParam<QueryCase> {};

TEST_P(Fixture14, GivesExactResult) {
    const QueryCase& c = GetParam();
    for (StorageKind kind : allStorageKinds()) { // isti §14 rezultati nad oba storagea
        SCOPED_TRACE(kindName(kind));
        TempDir dir;
        Engine e = makeFixtureEngine(kind, dir);
        const RowSet rs = rowsOk(e.execute(c.sql));
        std::vector<std::string> names;
        for (const ResultColumn& col : rs.columns) {
            names.push_back(col.name);
        }
        EXPECT_EQ(names, c.columns) << c.sql;
        if (c.ordered) {
            EXPECT_EQ(rowTexts(rs), c.rows) << c.sql;
        } else {
            EXPECT_EQ(sorted(rowTexts(rs)), sorted(c.rows)) << c.sql;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(
    Section14, Fixture14,
    ::testing::Values(
        QueryCase{"AgeGt30",
                  "SELECT name, age FROM users WHERE age > 30",
                  {"name", "age"},
                  {"'Cy'|40"},
                  true},
        QueryCase{"AgeEq30",
                  "SELECT name FROM users WHERE age = 30",
                  {"name"},
                  {"'Ada'", "'Zoe'"},
                  false},
        QueryCase{"AgeNe30ExcludesNull",
                  "SELECT name FROM users WHERE age <> 30",
                  {"name"},
                  {"'Cy'"},
                  true},
        QueryCase{
            "AgeIsNull", "SELECT name FROM users WHERE age IS NULL", {"name"}, {"'Ben'"}, true},
        QueryCase{"IdMissing",
                  "SELECT * FROM users WHERE id = 999",
                  {"id", "name", "age", "city_id"},
                  {},
                  true},
        QueryCase{"Id1000FoundThroughIndex",
                  "SELECT * FROM users WHERE id = 1000",
                  {"id", "name", "age", "city_id"},
                  {"1000|'Zoe'|30|NULL"},
                  true},
        QueryCase{"Join2",
                  "SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id",
                  {"u.name", "c.name"},
                  {"'Ada'|'Zagreb'", "'Ben'|'Zagreb'", "'Cy'|'Split'"},
                  false},
        QueryCase{"Join3",
                  "SELECT u.name, c.name, o.total FROM users u JOIN cities c ON u.city_id = c.id "
                  "JOIN orders o ON o.user_id = u.id",
                  {"u.name", "c.name", "o.total"},
                  {"'Ada'|'Zagreb'|50", "'Ada'|'Zagreb'|20", "'Cy'|'Split'|99"},
                  false},
        QueryCase{"AgeGe30Btree",
                  "SELECT * FROM users WHERE age >= 30",
                  {"id", "name", "age", "city_id"},
                  {"1|'Ada'|30|10", "3|'Cy'|40|20", "1000|'Zoe'|30|NULL"},
                  false},
        QueryCase{"NullEqualsNullIsUnknown",
                  "SELECT name FROM users WHERE age = NULL",
                  {"name"},
                  {},
                  true},
        QueryCase{"NullJoinKeyNeverMatches",
                  "SELECT u.name FROM users u JOIN cities c ON u.city_id = c.id "
                  "WHERE u.name = 'Zoe'",
                  {"u.name"},
                  {},
                  true}),
    [](const ::testing::TestParamInfo<QueryCase>& i) { return std::string(i.param.name); });

TEST_P(EngineBasic, AmbiguousColumnInJoin) {
    const Error err = errOf(e.execute("SELECT name FROM users JOIN cities ON "
                                      "users.city_id = cities.id"));
    EXPECT_EQ(err.kind, ErrorKind::AmbiguousColumn);
    EXPECT_EQ(err.message, "ambiguous column: name");
}

TEST_P(EngineBasic, UpdateTypeMismatchChangesNothing) {
    const Rows before = select(e, "SELECT * FROM users");
    const Error err = errOf(e.execute("UPDATE users SET age = 'x' WHERE id = 1"));
    EXPECT_EQ(err.kind, ErrorKind::TypeMismatch);
    EXPECT_EQ(select(e, "SELECT * FROM users"), before);
    EXPECT_EQ(select(e, "SELECT age FROM users WHERE id = 1"), (Rows{"30"}));
}

// ---- §13: veliki ključevi, tombstone, stabilni RID-ovi, sinkronizacija indeksa ----

TEST_P(EngineBasic, Value1000FoundByScanAndByIndex) {
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE id = 1000"), (Rows{"'Zoe'"}));
    // Isti upit bez indeksa (nema indeksa na city_id, pa je ovo pun scan).
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE city_id = 10 OR id = 1000").size(), 3u);
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE id > 127"), (Rows{"'Zoe'"}));
}

TEST_P(EngineBasic, DeletedRowIsGoneFromScanAndIndex) {
    ASSERT_EQ(e.execute("DELETE FROM users WHERE id = 2"), Result{Affected{1}});
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE id = 2"), Rows{});      // indeks
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE age IS NULL"), Rows{}); // scan
    EXPECT_EQ(sorted(select(e, "SELECT name FROM users")), (Rows{"'Ada'", "'Cy'", "'Zoe'"}));
    EXPECT_EQ(sorted(select(e, "SELECT name FROM users WHERE name <> 'x'")),
              (Rows{"'Ada'", "'Cy'", "'Zoe'"}));
}

TEST_P(EngineBasic, QueriesAfterDeleteFromMiddleStayCorrect) {
    ASSERT_EQ(e.execute("DELETE FROM users WHERE id = 3"), Result{Affected{1}});
    ASSERT_EQ(e.execute("INSERT INTO users VALUES (4,'Dan',50,20)"), Result{Affected{1}});
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE id = 1000"), (Rows{"'Zoe'"}));
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE id = 1"), (Rows{"'Ada'"}));
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE id = 4"), (Rows{"'Dan'"}));
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE id = 3"), Rows{});
    EXPECT_EQ(sorted(select(e, "SELECT name FROM users WHERE age >= 30")),
              (Rows{"'Ada'", "'Dan'", "'Zoe'"}));
}

// Nakon svake mutacije isti upit preko indeksa (id, age) i preko scana (stupac bez indeksa
// zadan istom vrijednošću) mora dati iste retke.
TEST_P(EngineBasic, IndexAndScanAgreeAfterEveryMutation) {
    // `id + 0` nije podržan; zato se kao scan koristi redak-usporedba s OR (indeks se ne može
    // iskoristiti za disjunkciju), a kao indeks čista jednakost.
    auto agree = [&](const char* when) {
        for (int id : {1, 2, 3, 4, 1000, 999}) {
            const std::string i = std::to_string(id);
            EXPECT_EQ(select(e, "SELECT * FROM users WHERE id = " + i),
                      select(e, "SELECT * FROM users WHERE id = " + i + " OR id = " + i))
                << when << " id=" << id;
        }
        for (int age : {30, 40, 50, 7}) {
            const std::string a = std::to_string(age);
            EXPECT_EQ(
                sorted(select(e, "SELECT * FROM users WHERE age >= " + a)),
                sorted(select(e, "SELECT * FROM users WHERE age >= " + a + " OR age >= " + a)))
                << when << " age=" << age;
            EXPECT_EQ(sorted(select(e, "SELECT * FROM users WHERE age = " + a)),
                      sorted(select(e, "SELECT * FROM users WHERE age = " + a + " OR age = " + a)))
                << when << " age=" << age;
        }
    };
    agree("start");
    ASSERT_EQ(e.execute("UPDATE users SET age = 50 WHERE id = 1"), Result{Affected{1}});
    agree("after update");
    ASSERT_EQ(e.execute("UPDATE users SET id = 4 WHERE id = 3"), Result{Affected{1}});
    agree("after key update");
    ASSERT_EQ(e.execute("DELETE FROM users WHERE id = 2"), Result{Affected{1}});
    agree("after delete");
    ASSERT_EQ(e.execute("INSERT INTO users VALUES (3,'Eve',7,10)"), Result{Affected{1}});
    agree("after insert");
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE id = 4"), (Rows{"'Cy'"}));
    EXPECT_EQ(select(e, "SELECT name FROM users WHERE age = 7"), (Rows{"'Eve'"}));
}

TEST_P(EngineBasic, AlterAddColumnGivesNullForOldRows) {
    ASSERT_EQ(e.execute("ALTER TABLE cities ADD COLUMN pop INTEGER"), Result{Ok{}});
    EXPECT_EQ(sorted(select(e, "SELECT * FROM cities")),
              (Rows{"10|'Zagreb'|NULL", "20|'Split'|NULL", "30|'Rijeka'|NULL"}));
    EXPECT_EQ(select(e, "SELECT name FROM cities WHERE pop IS NULL").size(), 3u);
}

TEST_P(EngineBasic, TypesOfAllKindsRoundTrip) {
    ASSERT_EQ(e.execute("CREATE TABLE m (i INTEGER, t TEXT, b BOOLEAN, d DOUBLE)"), Result{Ok{}});
    ASSERT_EQ(e.execute("INSERT INTO m VALUES (1,'x',TRUE,NULL)"), Result{Affected{1}});
    const RowSet rs = rowsOk(e.execute("SELECT * FROM m"));
    EXPECT_EQ(
        rs.columns,
        (std::vector<ResultColumn>{
            {"i", Type::Integer}, {"t", Type::Text}, {"b", Type::Boolean}, {"d", Type::Double}}));
    ASSERT_EQ(rs.rows.size(), 1u);
    EXPECT_EQ(rs.rows[0], (Row{makeInt(1), makeText("x"), makeBool(true), Value{kNull}}));
    // Decimalni literali nisu podržani (tokenizer): Double se u ovoj fazi može samo kao NULL.
}

} // namespace

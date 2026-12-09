// Engine: metapodaci (tables, describe), splitStatements i premještanje.

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "engine_test_util.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

using Rows = std::vector<std::string>;

TEST(EngineMeta, TablesEmptyThenSortedWithOriginalSpelling) {
    Engine e = Engine::inMemory();
    EXPECT_TRUE(e.tables().empty());
    ASSERT_EQ(e.execute("CREATE TABLE Zeta (a INTEGER)"), Result{Ok{}});
    ASSERT_EQ(e.execute("CREATE TABLE alpha (a INTEGER)"), Result{Ok{}});
    ASSERT_EQ(e.execute("CREATE TABLE Mid (a INTEGER)"), Result{Ok{}});
    EXPECT_EQ(e.tables(), (Rows{"alpha", "Mid", "Zeta"}));
    ASSERT_EQ(e.execute("DROP TABLE mid"), Result{Ok{}});
    EXPECT_EQ(e.tables(), (Rows{"alpha", "Zeta"}));
}

TEST(EngineMeta, TablesOfFixture) {
    Engine e = makeFixtureEngine();
    EXPECT_EQ(e.tables(), (Rows{"cities", "orders", "users"}));
}

TEST(EngineMeta, DescribeIsCaseInsensitiveAndListsColumnsAndIndexes) {
    Engine e = makeFixtureEngine();
    const OrError<TableInfo> r = e.describe("USERS");
    ASSERT_TRUE(std::holds_alternative<TableInfo>(r));
    const TableInfo want{"users",
                         {{"id", Type::Integer},
                          {"name", Type::Text},
                          {"age", Type::Integer},
                          {"city_id", Type::Integer}},
                         {{"idx_users_id", "id", "HASH"}, {"idx_users_age", "age", "BTREE"}}};
    EXPECT_EQ(std::get<TableInfo>(r), want);
}

TEST(EngineMeta, DescribeIndexesInCreationOrderAndNoIndexes) {
    Engine e = makeFixtureEngine();
    ASSERT_EQ(e.execute("CREATE INDEX b_first ON users(name) USING BTREE"), Result{Ok{}});
    ASSERT_EQ(e.execute("CREATE INDEX a_second ON users(city_id) USING HASH"), Result{Ok{}});
    const TableInfo users = std::get<TableInfo>(e.describe("users"));
    ASSERT_EQ(users.indexes.size(), 4u);
    EXPECT_EQ(users.indexes[2], (IndexInfo{"b_first", "name", "BTREE"}));
    EXPECT_EQ(users.indexes[3], (IndexInfo{"a_second", "city_id", "HASH"}));
    const TableInfo cities = std::get<TableInfo>(e.describe("cities"));
    EXPECT_TRUE(cities.indexes.empty());
    EXPECT_EQ(cities.columns.size(), 2u);
}

TEST(EngineMeta, DescribeSeesAlterAndKeepsSchemaSpelling) {
    Engine e = Engine::inMemory();
    ASSERT_EQ(e.execute("CREATE TABLE MixedCase (A INTEGER)"), Result{Ok{}});
    ASSERT_EQ(e.execute("ALTER TABLE mixedcase ADD COLUMN B DOUBLE"), Result{Ok{}});
    const TableInfo t = std::get<TableInfo>(e.describe("MIXEDCASE"));
    EXPECT_EQ(t.name, "MixedCase");
    EXPECT_EQ(t.columns, (std::vector<ColumnInfo>{{"A", Type::Integer}, {"B", Type::Double}}));
}

TEST(EngineMeta, DescribeUnknownTable) {
    Engine e = makeFixtureEngine();
    const OrError<TableInfo> r = e.describe("nope");
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_EQ(std::get<Error>(r), (Error{ErrorKind::UnknownTable, "no such table: nope", {}}));
}

// ---- splitStatements ----

TEST(SplitStatements, ExampleFromContract) {
    const std::vector<StatementText> got = splitStatements("a;\n  b ; c");
    const std::vector<StatementText> want = {
        {"a", {1, 1}, true}, {"b", {2, 3}, true}, {"c", {2, 7}, false}};
    EXPECT_EQ(got, want);
}

TEST(SplitStatements, SemicolonInsideStringAndCommentDoesNotSplit) {
    const auto got = splitStatements("INSERT INTO t VALUES ('a;b'); -- x; y\nSELECT 1;");
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[0].text, "INSERT INTO t VALUES ('a;b')");
    EXPECT_TRUE(got[0].terminated);
    EXPECT_EQ(got[1].text, "SELECT 1");
    EXPECT_EQ(got[1].start, (SourcePos{2, 1}));
}

TEST(SplitStatements, EmptyStatementsAreDroppedAndNeverThrows) {
    EXPECT_TRUE(splitStatements("").empty());
    EXPECT_TRUE(splitStatements(" ;; \n ; -- c").empty());
    EXPECT_NO_THROW(splitStatements("'neterminiran string; SELECT"));
    EXPECT_NO_THROW(splitStatements("@@@ ## \x01"));
}

TEST(SplitStatements, OriginShiftsStart) {
    const auto got = splitStatements("a; b", SourcePos{10, 5});
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[0].start, (SourcePos{10, 5}));
    EXPECT_EQ(got[1].start, (SourcePos{10, 8}));
}

TEST(SplitStatements, ExecuteWithStartGivesAbsolutePositions) {
    Engine e = Engine::inMemory();
    const std::string script = "CREATE TABLE t (a INTEGER);\n  SELET * FROM t;\n";
    const auto parts = splitStatements(script);
    ASSERT_EQ(parts.size(), 2u);
    EXPECT_EQ(e.execute(parts[0].text, parts[0].start), Result{Ok{}});
    const Error err = errOf(e.execute(parts[1].text, parts[1].start));
    EXPECT_EQ(err.kind, ErrorKind::Parse);
    ASSERT_TRUE(err.pos.has_value());
    EXPECT_EQ(*err.pos, (SourcePos{2, 3}));
    EXPECT_EQ(err.message.rfind("parse error at line 2, column 3: ", 0), 0u) << err.message;
}

// ---- Premještanje ----

TEST(EngineMove, MovedToEngineKeepsWorking) {
    Engine a = makeFixtureEngine();
    Engine b = std::move(a);
    EXPECT_EQ(select(b, "SELECT name FROM users WHERE id = 1"), (Rows{"'Ada'"}));
    EXPECT_EQ(b.tables().size(), 3u);
    EXPECT_TRUE(b.catalog().hasTable("users"));
}

TEST(EngineMove, MoveAssignmentReplacesAndMovedFromReportsInternal) {
    Engine a = makeFixtureEngine();
    Engine b = Engine::inMemory();
    b = std::move(a);
    EXPECT_EQ(b.tables().size(), 3u);
    const std::string moved = "internal error: engine: moved-from Engine";
    // NOLINTBEGIN(bugprone-use-after-move): namjerno, to je ugovor.
    const Error ex = errOf(a.execute("SELECT * FROM users"));
    EXPECT_EQ(ex.kind, ErrorKind::Internal);
    EXPECT_EQ(ex.message, moved);
    const Error ee = errOf(a.explain("SELECT * FROM users"));
    EXPECT_EQ(ee.kind, ErrorKind::Internal);
    EXPECT_EQ(ee.message, moved);
    const OrError<TableInfo> d = a.describe("users");
    ASSERT_TRUE(std::holds_alternative<Error>(d));
    EXPECT_EQ(std::get<Error>(d).message, moved);
    EXPECT_TRUE(a.tables().empty());
    // NOLINTEND(bugprone-use-after-move)
}

TEST(EngineMove, CountedStorageSurvivesMoveOfEngine) {
    CountedEngine ce;
    ASSERT_EQ(ce.engine->execute("CREATE TABLE t (a INTEGER)"), Result{Ok{}});
    Engine moved = std::move(*ce.engine);
    EXPECT_EQ(moved.execute("INSERT INTO t VALUES (1)"), Result{Affected{1}});
    EXPECT_EQ(ce.raw->count(Op::Insert), 1u); // raw vrijedi koliko i (premješteni) engine
}

} // namespace

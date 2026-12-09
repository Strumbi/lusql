// Engine: preslikavanje grešaka na Error (§12), atomarnost neuspjele naredbe i nula pristupa
// storageu pri semantičkim greškama.

#include <gtest/gtest.h>

#include <functional>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "engine_test_util.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

using Rows = std::vector<std::string>;

class EngineErrors : public ::testing::Test {
  protected:
    Engine e = makeFixtureEngine();

    void expectError(std::string_view sql, ErrorKind kind, const std::string& message) {
        Error err;
        ASSERT_NO_THROW(err = errOf(e.execute(sql))) << sql;
        EXPECT_EQ(err.kind, kind) << sql;
        EXPECT_EQ(err.message, message) << sql;
        EXPECT_EQ(err.message.rfind("error: ", 0), std::string::npos) << sql;
    }
};

// ---- Svaka vrsta iz §12 ----

TEST_F(EngineErrors, UnknownTable) {
    expectError("SELECT * FROM nope", ErrorKind::UnknownTable, "no such table: nope");
    expectError("INSERT INTO nope VALUES (1)", ErrorKind::UnknownTable, "no such table: nope");
    expectError("DROP TABLE nope", ErrorKind::UnknownTable, "no such table: nope");
}

TEST_F(EngineErrors, UnknownColumn) {
    expectError("SELECT foo FROM users", ErrorKind::UnknownColumn, "no such column: foo");
    expectError("SELECT u.foo FROM users u", ErrorKind::UnknownColumn, "no such column: u.foo");
    expectError("UPDATE users SET foo = 1", ErrorKind::UnknownColumn, "no such column: foo");
}

TEST_F(EngineErrors, AmbiguousColumn) {
    expectError("SELECT id FROM users JOIN cities ON users.city_id = cities.id",
                ErrorKind::AmbiguousColumn, "ambiguous column: id");
}

TEST_F(EngineErrors, TableExists) {
    expectError("CREATE TABLE users (x INTEGER)", ErrorKind::TableExists,
                "table already exists: users");
}

TEST_F(EngineErrors, DuplicateColumn) {
    expectError("CREATE TABLE t (a INTEGER, a TEXT)", ErrorKind::DuplicateColumn,
                "duplicate column: a");
    expectError("ALTER TABLE users ADD COLUMN age INTEGER", ErrorKind::DuplicateColumn,
                "duplicate column: age");
}

TEST_F(EngineErrors, UnknownType) {
    expectError("CREATE TABLE t (a FOO)", ErrorKind::UnknownType, "unknown type: FOO");
}

TEST_F(EngineErrors, TypeMismatch) {
    const Error err = errOf(e.execute("UPDATE users SET age = 'x' WHERE id = 1"));
    EXPECT_EQ(err.kind, ErrorKind::TypeMismatch);
    EXPECT_EQ(err.message.rfind("type mismatch: ", 0), 0u) << err.message;
    EXPECT_EQ(err.message.rfind("error: ", 0), std::string::npos);
    const Error err2 = errOf(e.execute("SELECT * FROM users WHERE age = 'x'"));
    EXPECT_EQ(err2.kind, ErrorKind::TypeMismatch);
    const Error err3 = errOf(e.execute("INSERT INTO cities VALUES ('a', 'b')"));
    EXPECT_EQ(err3.kind, ErrorKind::TypeMismatch);
}

TEST_F(EngineErrors, ValueCount) {
    expectError("INSERT INTO cities VALUES (1)", ErrorKind::ValueCount,
                "wrong number of values: expected 2, got 1");
    expectError("INSERT INTO cities VALUES (1,'a',3)", ErrorKind::ValueCount,
                "wrong number of values: expected 2, got 3");
}

TEST_F(EngineErrors, IndexExists) {
    expectError("CREATE INDEX idx_users_id ON users(id) USING HASH", ErrorKind::IndexExists,
                "index already exists: idx_users_id");
}

TEST_F(EngineErrors, DuplicateAlias) {
    expectError("SELECT * FROM users u JOIN cities u ON u.id = u.id", ErrorKind::DuplicateAlias,
                "duplicate table alias: u");
}

TEST_F(EngineErrors, UnsupportedCarriesPositionInTextAndField) {
    const Error err = errOf(e.execute("SELECT * FROM users WHERE id != 1"));
    EXPECT_EQ(err.kind, ErrorKind::Unsupported);
    ASSERT_TRUE(err.pos.has_value());
    EXPECT_EQ(*err.pos, (SourcePos{1, 30}));
    EXPECT_EQ(err.message, "unsupported at line 1, column 30: operator != (use <>)");
}

// ---- Parse ----

TEST(EngineParse, ErrorHasPositionInFieldAndText) {
    Engine e = Engine::inMemory();
    const Error err = errOf(e.execute("SELET * FROM t"));
    EXPECT_EQ(err.kind, ErrorKind::Parse);
    ASSERT_TRUE(err.pos.has_value());
    EXPECT_EQ(*err.pos, (SourcePos{1, 1}));
    EXPECT_EQ(err.message.rfind("parse error at line 1, column 1: ", 0), 0u) << err.message;
}

TEST(EngineParse, OriginShiftsPositionAndMessage) {
    Engine e = Engine::inMemory();
    const Error plain = errOf(e.execute("SELET * FROM t"));
    const Error shifted = errOf(e.execute("SELET * FROM t", SourcePos{5, 3}));
    EXPECT_EQ(shifted.kind, ErrorKind::Parse);
    ASSERT_TRUE(shifted.pos.has_value());
    EXPECT_EQ(*shifted.pos, (SourcePos{5, 3}));
    EXPECT_EQ(shifted.message.rfind("parse error at line 5, column 3: ", 0), 0u) << shifted.message;
    // Isti detalj, samo drugačija pozicija.
    EXPECT_EQ(shifted.message.substr(shifted.message.find(": ")),
              plain.message.substr(plain.message.find(": ")));
}

TEST(EngineParse, EmptyAndCommentOnlyInput) {
    Engine e = Engine::inMemory();
    for (const char* sql : {"", "   \n\t ", "-- samo komentar", "  -- a\n -- b\n"}) {
        Error err;
        ASSERT_NO_THROW(err = errOf(e.execute(sql))) << sql;
        EXPECT_EQ(err.kind, ErrorKind::Parse) << sql;
        EXPECT_NE(err.message.find("unexpected end of input"), std::string::npos)
            << sql << " -> " << err.message;
    }
}

// Zaključava stvarno ponašanje: sam ';' NIJE prazan unos, nego neočekivan token.
TEST(EngineParse, LoneSemicolonIsUnexpectedTokenNotEndOfInput) {
    Engine e = Engine::inMemory();
    const Error err = errOf(e.execute(";"));
    EXPECT_EQ(err.kind, ErrorKind::Parse);
    ASSERT_TRUE(err.pos.has_value());
    EXPECT_EQ(*err.pos, (SourcePos{1, 1}));
    EXPECT_EQ(err.message, "parse error at line 1, column 1: unexpected ';'");
}

// Zaključava stvarno ponašanje: decimalni literali nisu podržani (tokenizer), pa DOUBLE
// stupac zasad prima samo NULL.
TEST(EngineParse, DecimalLiteralIsUnsupported) {
    Engine e = Engine::inMemory();
    ASSERT_EQ(e.execute("CREATE TABLE m (d DOUBLE)"), Result{Ok{}});
    const Error err = errOf(e.execute("INSERT INTO m VALUES (1.5)"));
    EXPECT_EQ(err.kind, ErrorKind::Unsupported);
    EXPECT_NE(err.message.find("decimal literals"), std::string::npos) << err.message;
    ASSERT_TRUE(err.pos.has_value());
    EXPECT_EQ(err.message.rfind("unsupported at line 1, column ", 0), 0u) << err.message;
    EXPECT_EQ(select(e, "SELECT * FROM m").size(), 0u);
}

TEST(EngineParse, EmptyInputMessageIsExact) {
    Engine e = Engine::inMemory();
    const Error err = errOf(e.execute(""));
    EXPECT_EQ(err.kind, ErrorKind::Parse);
    ASSERT_TRUE(err.pos.has_value());
    EXPECT_EQ(err.message, "parse error at line " + std::to_string(err.pos->line) + ", column " +
                               std::to_string(err.pos->column) + ": unexpected end of input");
}

TEST(EngineParse, TwoStatementsInOneExecuteExecuteNothing) {
    Engine e = Engine::inMemory();
    const Error err = errOf(e.execute("CREATE TABLE a (x INTEGER); CREATE TABLE b (x INTEGER)"));
    EXPECT_EQ(err.kind, ErrorKind::Parse);
    EXPECT_TRUE(err.pos.has_value());
    EXPECT_TRUE(e.tables().empty());
    EXPECT_EQ(std::holds_alternative<Error>(e.execute("SELECT * FROM a")), true);
    EXPECT_EQ(errOf(e.execute("SELECT * FROM a")).kind, ErrorKind::UnknownTable);
}

// ---- Nula promjena i oporavak ----

TEST_F(EngineErrors, TypeMismatchUpdateLeavesRowsUnchanged) {
    const Rows before = select(e, "SELECT * FROM users");
    EXPECT_EQ(errOf(e.execute("UPDATE users SET age = 'x' WHERE id = 1")).kind,
              ErrorKind::TypeMismatch);
    EXPECT_EQ(select(e, "SELECT * FROM users"), before);
}

TEST_F(EngineErrors, NextStatementWorksAndCatalogUnchangedAfterEveryError) {
    const Catalog before = e.catalog();
    const auto bytes = before.serialize();
    const char* bad[] = {"SELECT * FROM nope",
                         "SELECT foo FROM users",
                         "CREATE TABLE users (x INTEGER)",
                         "CREATE TABLE t (a FOO)",
                         "CREATE TABLE t (a INTEGER, a INTEGER)",
                         "ALTER TABLE nope ADD COLUMN c INTEGER",
                         "ALTER TABLE users ADD COLUMN id INTEGER",
                         "CREATE INDEX idx_users_id ON users(id) USING HASH",
                         "CREATE INDEX i2 ON users(nope) USING HASH",
                         "DROP TABLE nope",
                         "INSERT INTO cities VALUES (1)",
                         "UPDATE users SET age = 'x'",
                         "SELET",
                         ""};
    for (const char* sql : bad) {
        EXPECT_TRUE(std::holds_alternative<Error>(e.execute(sql))) << sql;
        EXPECT_TRUE(e.catalog() == before) << sql;
        EXPECT_EQ(e.catalog().serialize(), bytes) << sql;
        EXPECT_EQ(select(e, "SELECT name FROM users WHERE id = 1"), (Rows{"'Ada'"})) << sql;
    }
    EXPECT_EQ(e.execute("INSERT INTO cities VALUES (40,'Pula')"), Result{Affected{1}});
}

// ---- Strane iznimke (dvojnik storagea) ----

class ThrowingStorage final : public CountingStorage {
  public:
    std::function<void()> thrower;
    Op on = Op::Insert;

  protected:
    void onCall(Op o) override {
        if (o == on && thrower) {
            thrower();
        }
    }
};

struct ThrowCase {
    const char* name;
    std::function<void()> thrower;
    ErrorKind kind;
    std::string message;
};

class ForeignExceptions : public ::testing::TestWithParam<ThrowCase> {};

TEST_P(ForeignExceptions, BecomeErrorNeverEscape) {
    auto st = std::make_unique<ThrowingStorage>();
    ThrowingStorage* raw = st.get();
    Engine e(std::move(st));
    ASSERT_EQ(e.execute("CREATE TABLE t (a INTEGER)"), Result{Ok{}});
    raw->on = Op::Insert;
    raw->thrower = GetParam().thrower;
    Result r;
    EXPECT_NO_THROW(r = e.execute("INSERT INTO t VALUES (1)"));
    const Error err = errOf(r);
    EXPECT_EQ(err.kind, GetParam().kind);
    EXPECT_EQ(err.message, GetParam().message);
    // Engine nakon toga radi dalje.
    raw->thrower = nullptr;
    EXPECT_NO_THROW(r = e.execute("SELECT * FROM t"));
    EXPECT_TRUE(std::holds_alternative<RowSet>(r)) << describeResult(r);
}

TEST_P(ForeignExceptions, AlsoOnScanForSelectAndExplain) {
    auto st = std::make_unique<ThrowingStorage>();
    ThrowingStorage* raw = st.get();
    Engine e(std::move(st));
    ASSERT_EQ(e.execute("CREATE TABLE t (a INTEGER)"), Result{Ok{}});
    ASSERT_EQ(e.execute("CREATE TABLE u (a INTEGER)"), Result{Ok{}});
    ASSERT_EQ(e.execute("INSERT INTO t VALUES (1)"), Result{Affected{1}});
    Result r;
    // Jedna tablica: čitanje ide kroz scan.
    raw->on = Op::Scan;
    raw->thrower = GetParam().thrower;
    EXPECT_NO_THROW(r = e.execute("SELECT * FROM t"));
    EXPECT_EQ(errOf(r).kind, GetParam().kind);
    // Join: planer pita rowCount (i execute i explain).
    raw->on = Op::RowCount;
    EXPECT_NO_THROW(r = e.execute("SELECT * FROM t JOIN u ON t.a = u.a"));
    EXPECT_EQ(errOf(r).message, GetParam().message);
    OrError<std::string> x;
    EXPECT_NO_THROW(x = e.explain("SELECT * FROM t JOIN u ON t.a = u.a"));
    EXPECT_EQ(errOf(x).kind, GetParam().kind);
    EXPECT_EQ(errOf(x).message, GetParam().message);
}

INSTANTIATE_TEST_SUITE_P(
    Foreign, ForeignExceptions,
    ::testing::Values(ThrowCase{"Internal", [] { throw errors::internal("boom-internal"); },
                                ErrorKind::Internal, "internal error: boom-internal"},
                      ThrowCase{"Corrupt", [] { throw errors::corrupt("catalog: bad magic"); },
                                ErrorKind::Corrupt, "database corrupt: catalog: bad magic"},
                      ThrowCase{"BadAlloc", [] { throw std::bad_alloc(); }, ErrorKind::Internal,
                                "internal error: out of memory"},
                      ThrowCase{"RuntimeError", [] { throw std::runtime_error("boom"); },
                                ErrorKind::Internal, "internal error: unexpected exception: boom"},
                      ThrowCase{"Int", [] { throw 42; }, ErrorKind::Internal,
                                "internal error: unknown exception"}),
    [](const ::testing::TestParamInfo<ThrowCase>& i) { return std::string(i.param.name); });

TEST(EngineConstruct, NullStorageThrowsInternal) {
    EXPECT_THROW(Engine(std::unique_ptr<StorageEngine>{}), InternalError);
}

// ---- Nula pristupa storageu kod neuspjele (semantičke) naredbe ----

TEST(EngineNoStorageAccess, EverySemanticErrorLeavesAllCountersAtZero) {
    CountedEngine ce;
    Engine& e = *ce.engine;
    for (const char* sql : kFixtureSql) {
        ASSERT_FALSE(std::holds_alternative<Error>(e.execute(sql))) << sql;
    }
    // Pozitivna kontrola: isti dvojnik MORA brojati kad naredbe uspiju. Bez toga bi "0 poziva"
    // ispod prošlo i kad brojači nikad ne bi rasli, pa ne bi dokazivalo ništa. Ne brisati.
    ce.raw->resetCounters();
    ASSERT_EQ(select(e, "SELECT * FROM users WHERE name = 'Ada'").size(), 1u);
    EXPECT_GT(ce.raw->count(Op::Scan), 0u);
    EXPECT_GT(ce.raw->count(Op::Next), 0u);
    ce.raw->resetCounters();
    ASSERT_EQ(select(e, "SELECT * FROM users u JOIN cities c ON u.city_id = c.id").size(), 3u);
    EXPECT_GT(ce.raw->count(Op::RowCount), 0u);
    ce.raw->resetCounters();
    ASSERT_EQ(select(e, "SELECT * FROM users WHERE id = 1000").size(), 1u);
    EXPECT_GT(ce.raw->count(Op::Index), 0u);
    EXPECT_GT(ce.raw->count(Op::Get), 0u);
    ce.raw->resetCounters();
    ASSERT_EQ(e.execute("INSERT INTO cities VALUES (99,'Tmp')"), Result{Affected{1}});
    EXPECT_GT(ce.raw->count(Op::Insert), 0u);
    ASSERT_EQ(e.execute("DELETE FROM cities WHERE id = 99"), Result{Affected{1}});
    EXPECT_GT(ce.raw->count(Op::Remove), 0u);

    const char* bad[] = {
        "SELECT * FROM nope",
        "SELECT foo FROM users",
        "SELECT name FROM users JOIN cities ON users.city_id = cities.id",
        "SELECT * FROM users u JOIN cities u ON u.id = u.id",
        "SELECT * FROM users WHERE age = 'x'",
        "SELECT * FROM users WHERE id != 1",
        "CREATE TABLE users (x INTEGER)",
        "CREATE TABLE t (a FOO)",
        "CREATE TABLE t (a INTEGER, a INTEGER)",
        "ALTER TABLE nope ADD COLUMN c INTEGER",
        "ALTER TABLE users ADD COLUMN age INTEGER",
        "CREATE INDEX idx_users_id ON users(id) USING HASH",
        "CREATE INDEX ix ON users(nope) USING BTREE",
        "DROP TABLE nope",
        "INSERT INTO nope VALUES (1)",
        "INSERT INTO cities VALUES (1)",
        "INSERT INTO cities VALUES ('a','b')",
        "UPDATE users SET age = 'x' WHERE id = 1",
        "UPDATE users SET foo = 1",
        "UPDATE nope SET a = 1",
        "DELETE FROM nope",
        "DELETE FROM users WHERE foo = 1",
        "SELET * FROM users",
        "",
        "SELECT * FROM users; SELECT * FROM users",
    };
    for (const char* sql : bad) {
        ce.raw->resetCounters();
        const Result r = e.execute(sql);
        EXPECT_TRUE(std::holds_alternative<Error>(r)) << sql << " -> " << describeResult(r);
        EXPECT_EQ(ce.raw->total(), 0u) << sql;
        for (std::size_t i = 0; i < static_cast<std::size_t>(Op::kCount); ++i) {
            EXPECT_EQ(ce.raw->count(static_cast<Op>(i)), 0u) << sql << " op=" << i;
        }
        EXPECT_TRUE(ce.raw->log().empty()) << sql;
    }
    // DROP TABLE IF EXISTS nad nepostojećom tablicom je no-op bez poziva storagea.
    ce.raw->resetCounters();
    EXPECT_EQ(e.execute("DROP TABLE IF EXISTS nope"), Result{Ok{}});
    EXPECT_EQ(ce.raw->total(), 0u);
}

} // namespace

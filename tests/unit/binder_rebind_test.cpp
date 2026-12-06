// Koraci 8.6 i 8.7: binding se radi pri svakom pozivu (nema keša), binder je bez stanja
// i nikad ne mijenja Catalog.

#include <gtest/gtest.h>

#include <string>

#include "binder_test_util.h"

using namespace lusql;
using lusql::analyzer::Binder;
using lusql::testutil::bindSql;
using lusql::testutil::makeFixtureCatalog;

namespace {

class BinderRebind : public ::testing::Test {
  protected:
    Catalog cat = makeFixtureCatalog();

    BinderRebind() { cat.createIndex("idx_users_id", "users", "id", IndexKind::Hash); }
};

} // namespace

TEST_F(BinderRebind, AfterAddColumn) {
    auto stmt = parseStatement("SELECT * FROM users");
    Binder binder(cat);

    auto first = binder.bind(*stmt);
    ASSERT_EQ(first->kind(), bound::BoundStmtKind::Select);
    EXPECT_EQ(first->as<bound::BoundSelect>().output.size(), 4u);

    cat.addColumn("users", {"x", Type::Integer});

    auto second = binder.bind(*stmt); // isti AST, isti Binder
    EXPECT_EQ(second->as<bound::BoundSelect>().output.size(), 5u);
    // Staro vezanje je nepromijenjeno (snimka sheme, ne referenca na catalog).
    EXPECT_EQ(first->as<bound::BoundSelect>().output.size(), 4u);
}

TEST_F(BinderRebind, AfterDrop) {
    auto stmt = parseStatement("SELECT * FROM users");
    EXPECT_NO_THROW(analyzer::Binder(cat).bind(*stmt));

    cat.dropTable("users");

    try {
        analyzer::Binder(cat).bind(*stmt);
        FAIL() << "očekivana greška";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::UnknownTable);
        EXPECT_EQ(std::string(e.what()), "no such table: users");
    }
}

TEST_F(BinderRebind, AfterCreateTable) {
    auto stmt = parseStatement("SELECT * FROM fresh");
    try {
        analyzer::Binder(cat).bind(*stmt);
        FAIL() << "očekivana greška";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::UnknownTable);
        EXPECT_EQ(std::string(e.what()), "no such table: fresh");
    }

    cat.createTable("fresh", {{"a", Type::Integer}});

    auto bound = analyzer::Binder(cat).bind(*stmt);
    EXPECT_EQ(bound->as<bound::BoundSelect>().output.size(), 1u);
}

TEST_F(BinderRebind, CreateTableBindFlipsAfterTableAppears) {
    auto stmt = parseStatement("CREATE TABLE fresh (a INTEGER)");
    EXPECT_NO_THROW(analyzer::Binder(cat).bind(*stmt));
    cat.createTable("fresh", {{"a", Type::Integer}});
    try {
        analyzer::Binder(cat).bind(*stmt);
        FAIL() << "očekivana greška";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::TableExists);
        EXPECT_EQ(std::string(e.what()), "table already exists: fresh");
    }
}

TEST_F(BinderRebind, SameStatementBoundTwiceGivesSameResult) {
    for (const char* sql :
         {"SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id WHERE u.age > 30",
          "DELETE FROM users WHERE id = 1", "INSERT INTO users (id, name) VALUES (1, 'a')",
          "UPDATE users SET age = 31 WHERE id = 1", "CREATE TABLE t (a INTEGER, b TEXT)",
          "DROP TABLE users", "DROP TABLE IF EXISTS nope", "ALTER TABLE users ADD COLUMN e TEXT",
          "CREATE INDEX i ON users(age) USING BTREE"}) {
        auto stmt = parseStatement(sql);
        Binder binder(cat);
        const std::string a = bound::toString(*binder.bind(*stmt));
        const std::string b = bound::toString(*binder.bind(*stmt));
        EXPECT_EQ(a, b) << sql;
        EXPECT_FALSE(a.empty()) << sql;
    }
}

TEST_F(BinderRebind, SameFailingStatementFailsTwiceIdentically) {
    auto stmt = parseStatement("SELECT nope FROM users");
    Binder binder(cat);
    for (int i = 0; i < 2; ++i) {
        try {
            binder.bind(*stmt);
            FAIL() << "očekivana greška";
        } catch (const LusqlError& e) {
            EXPECT_EQ(e.kind(), ErrorKind::UnknownColumn);
            EXPECT_EQ(std::string(e.what()), "no such column: nope");
        }
    }
}

TEST_F(BinderRebind, BinderDoesNotMutateCatalog) {
    const Catalog before = cat;
    // Uspješni i neuspješni bindovi svih vrsta naredbi.
    const char* sqls[] = {
        // SELECT
        "SELECT * FROM users", "SELECT nope FROM users", "SELECT * FROM nope",
        // DELETE
        "DELETE FROM users WHERE id = 1", "DELETE FROM users WHERE name = 5",
        // INSERT
        "INSERT INTO users (id, name) VALUES (1, 'a')", "INSERT INTO users VALUES (1)",
        "INSERT INTO nope VALUES (1)",
        // UPDATE
        "UPDATE users SET age = 31", "UPDATE users SET age = 'x'",
        // CREATE TABLE
        "CREATE TABLE t (a INTEGER)", "CREATE TABLE users (a INTEGER)", "CREATE TABLE t (a FOO)",
        "CREATE TABLE t (a INTEGER, A TEXT)",
        // DROP TABLE
        "DROP TABLE users", "DROP TABLE nope", "DROP TABLE IF EXISTS nope",
        // ALTER
        "ALTER TABLE users ADD COLUMN e TEXT", "ALTER TABLE users ADD COLUMN age TEXT",
        "ALTER TABLE nope ADD COLUMN e TEXT", "ALTER TABLE users ADD COLUMN e FOO",
        // CREATE INDEX
        "CREATE INDEX i ON users(age) USING BTREE", "CREATE INDEX i ON users(foo) USING HASH",
        "CREATE INDEX idx_users_id ON cities(id) USING HASH",
        "CREATE INDEX i ON nope(a) USING HASH"};
    int threw = 0;
    int passed = 0;
    for (const char* sql : sqls) {
        try {
            bindSql(cat, sql);
            ++passed;
        } catch (const LusqlError&) {
            ++threw;
        }
        EXPECT_EQ(cat, before) << sql;
    }
    // Sanity: skup stvarno miješa uspjehe i greške (nije tautologija).
    EXPECT_GT(passed, 5);
    EXPECT_GT(threw, 5);
}

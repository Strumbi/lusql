#include <gtest/gtest.h>

#include <string>

#include "binder_test_util.h"

using namespace lusql;
using lusql::bound::BoundColumn;
using lusql::bound::BoundSelect;
using lusql::testutil::bindSql;
using lusql::testutil::makeFixtureCatalog;

namespace {

const std::string kJoinUC = "SELECT * FROM users u JOIN cities c ON u.city_id = c.id";
const std::string kThreeWay = "SELECT u.name, c.name, o.total FROM users u "
                              "JOIN cities c ON u.city_id = c.id "
                              "JOIN orders o ON o.user_id = u.id";

class BinderSelect : public ::testing::Test {
  protected:
    Catalog cat = makeFixtureCatalog();

    bound::BoundStmtPtr bind(const std::string& sql) { return bindSql(cat, sql); }
    void err(const std::string& sql, ErrorKind k, const std::string& msg) {
        testutil::expectErr(cat, sql, k, msg);
    }
};

} // namespace

TEST_F(BinderSelect, StarExpandsDeclarationOrder) {
    auto st = bind("SELECT * FROM users");
    ASSERT_EQ(st->kind(), bound::BoundStmtKind::Select);
    const auto& s = st->as<BoundSelect>();
    ASSERT_EQ(s.output.size(), 4u);
    const char* names[] = {"id", "name", "age", "city_id"};
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(s.output[i].name, names[i]);
        EXPECT_EQ(s.output[i].source.tableSlot, 0u);
        EXPECT_EQ(s.output[i].source.columnIndex, i);
    }
}

TEST_F(BinderSelect, StarJoinExpandsFromOrder) {
    auto st = bind(kJoinUC);
    const auto& s = st->as<BoundSelect>();
    ASSERT_EQ(s.output.size(), 6u);
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(s.output[i].source, (BoundColumn{0, i, s.output[i].type}));
    }
    EXPECT_EQ(s.output[4].source, (BoundColumn{1, 0, Type::Integer}));
    EXPECT_EQ(s.output[5].source, (BoundColumn{1, 1, Type::Text}));
    ASSERT_EQ(s.tables.size(), 2u);
    ASSERT_EQ(s.joinConditions.size(), 1u);
}

TEST_F(BinderSelect, ProjectionReorder) {
    auto st = bind("SELECT age, name FROM users");
    const auto& s = st->as<BoundSelect>();
    ASSERT_EQ(s.output.size(), 2u);
    EXPECT_EQ(s.output[0].source, (BoundColumn{0, 2, Type::Integer}));
    EXPECT_EQ(s.output[1].source, (BoundColumn{0, 1, Type::Text}));
}

TEST_F(BinderSelect, AmbiguousFixture) {
    err("SELECT name FROM users JOIN cities ON users.city_id = cities.id",
        ErrorKind::AmbiguousColumn, "ambiguous column: name");
}

TEST_F(BinderSelect, AmbiguousInWhere) {
    err("SELECT users.name FROM users JOIN cities ON users.city_id = cities.id WHERE id = 1",
        ErrorKind::AmbiguousColumn, "ambiguous column: id");
}

TEST_F(BinderSelect, QualifiedResolvesAmbiguity) {
    auto st = bind("SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id");
    const auto& s = st->as<BoundSelect>();
    ASSERT_EQ(s.output.size(), 2u);
    EXPECT_EQ(s.output[0].source, (BoundColumn{0, 1, Type::Text}));
    EXPECT_EQ(s.output[1].source, (BoundColumn{1, 1, Type::Text}));
}

TEST_F(BinderSelect, ThreeWayJoinSlots) {
    auto st = bind(kThreeWay);
    const auto& s = st->as<BoundSelect>();
    ASSERT_EQ(s.output.size(), 3u);
    EXPECT_EQ(s.output[2].source, (BoundColumn{2, 2, Type::Integer}));
    EXPECT_EQ(s.tables.size(), 3u);
    EXPECT_EQ(s.joinConditions.size(), 2u);
}

TEST_F(BinderSelect, NoSuchTable) {
    err("SELECT * FROM nope", ErrorKind::UnknownTable, "no such table: nope");
    err("SELECT * FROM users JOIN nope ON users.id = nope.id", ErrorKind::UnknownTable,
        "no such table: nope");
}

TEST_F(BinderSelect, NoSuchColumn) {
    err("SELECT foo FROM users", ErrorKind::UnknownColumn, "no such column: foo");
}

TEST_F(BinderSelect, SelfJoinSameNameRejected) {
    err("SELECT * FROM users JOIN users ON users.id = users.id", ErrorKind::DuplicateAlias,
        "duplicate table alias: users");
}

TEST_F(BinderSelect, SelfJoinAliasesOk) {
    auto st = bind("SELECT a.id, b.id FROM users a JOIN users b ON a.id = b.id");
    const auto& s = st->as<BoundSelect>();
    EXPECT_EQ(s.output[0].source, (BoundColumn{0, 0, Type::Integer}));
    EXPECT_EQ(s.output[1].source, (BoundColumn{1, 0, Type::Integer}));
}

TEST_F(BinderSelect, OnSeesOnlyLeftTables) {
    err("SELECT * FROM users u JOIN cities c ON o.id = c.id JOIN orders o ON o.user_id = u.id",
        ErrorKind::UnknownColumn, "no such column: o.id");
}

TEST_F(BinderSelect, CaseInsensitive) {
    auto st = bind("SELECT NAME FROM USERS");
    const auto& s = st->as<BoundSelect>();
    ASSERT_EQ(s.output.size(), 1u);
    EXPECT_EQ(s.output[0].name, "NAME");
    EXPECT_EQ(s.output[0].source, (BoundColumn{0, 1, Type::Text}));
}

TEST_F(BinderSelect, DeleteWithoutWhere) {
    auto st = bind("DELETE FROM users");
    ASSERT_EQ(st->kind(), bound::BoundStmtKind::Delete);
    EXPECT_EQ(st->as<bound::BoundDelete>().where, nullptr);
    EXPECT_EQ(st->as<bound::BoundDelete>().table.name, "users");
}

TEST_F(BinderSelect, DeleteWithWhere) {
    auto st = bind("DELETE FROM users WHERE id = 1000");
    ASSERT_NE(st->as<bound::BoundDelete>().where, nullptr);
}

TEST_F(BinderSelect, DeleteErrors) {
    err("DELETE FROM nope", ErrorKind::UnknownTable, "no such table: nope");
    err("DELETE FROM users WHERE foo = 1", ErrorKind::UnknownColumn, "no such column: foo");
    // DELETE nema alias: ime tablice je kvalifikator.
    EXPECT_NO_THROW(bind("DELETE FROM users WHERE users.id = 1"));
}

TEST_F(BinderSelect, OnAcceptsNonEquality) {
    EXPECT_NO_THROW(bind("SELECT * FROM users u JOIN cities c ON u.city_id > c.id"));
    EXPECT_NO_THROW(bind("SELECT * FROM users u JOIN cities c ON u.city_id = c.id AND u.age > 30"));
}

TEST_F(BinderSelect, NotImplementedStatementsAreInternalErrors) {
    // Dokumentira granicu komada K2 (samo DDL); ukloniti kad stigne K3.
    const char* ddl[] = {"CREATE TABLE z (a INTEGER)", "DROP TABLE users",
                         "ALTER TABLE users ADD COLUMN z INTEGER",
                         "CREATE INDEX ix ON users (age) USING HASH"};
    for (const char* sql : ddl) {
        try {
            bind(sql);
            ADD_FAILURE() << sql;
        } catch (const LusqlError& e) {
            EXPECT_EQ(e.kind(), ErrorKind::Internal) << sql;
        }
    }
}

TEST_F(BinderSelect, BindDoesNotMutateCatalog) {
    const auto before = *cat.findTable("users");
    bind(kJoinUC);
    bind("DELETE FROM users WHERE id = 1");
    EXPECT_EQ(*cat.findTable("users"), before);
}

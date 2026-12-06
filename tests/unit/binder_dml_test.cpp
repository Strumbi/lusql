#include <gtest/gtest.h>

#include <string>

#include "binder_test_util.h"

using namespace lusql;
using lusql::testutil::bindSql;
using lusql::testutil::makeFixtureCatalog;

namespace {

class BinderDml : public ::testing::Test {
  protected:
    Catalog cat = makeFixtureCatalog();

    BinderDml() { cat.createTable("t", {{"c", Type::Boolean}, {"d", Type::Double}}); }

    bound::BoundStmtPtr bind(const std::string& sql) { return bindSql(cat, sql); }
    std::string print(const std::string& sql) { return bound::toString(*bind(sql)); }
    void err(const std::string& sql, ErrorKind k, const std::string& msg) {
        testutil::expectErr(cat, sql, k, msg);
    }
};

const std::string kAssignAge = "type mismatch: cannot assign TEXT to INTEGER column age";

} // namespace

// ---- UPDATE ----

// §14: traženi test faze 8.
TEST_F(BinderDml, UpdateTypeMismatchFixture) {
    err("UPDATE users SET age = 'x' WHERE id = 1", ErrorKind::TypeMismatch, kAssignAge);
}

TEST_F(BinderDml, UpdateAssignmentErrorPrecedesWhereBinding) {
    // Greška tipa dodjele pobjeđuje nepoznati stupac u WHERE-u.
    err("UPDATE users SET age = 'x' WHERE nope = 1", ErrorKind::TypeMismatch, kAssignAge);
}

TEST_F(BinderDml, UpdateBindsAssignmentsToPositions) {
    auto st = bind("UPDATE users SET age = 5, name = 'x' WHERE id = 1");
    ASSERT_EQ(st->kind(), bound::BoundStmtKind::Update);
    const auto& u = st->as<bound::BoundUpdate>();
    ASSERT_EQ(u.assignments.size(), 2u);
    EXPECT_EQ(u.assignments[0].column, 2u);
    EXPECT_EQ(u.assignments[1].column, 1u);
    EXPECT_NE(u.where, nullptr);
    EXPECT_EQ(bound::toString(*st), "(UPDATE users (SET (#0.2 5) (#0.1 'x')) (WHERE (= #0.0 1)))");
}

TEST_F(BinderDml, UpdateNullIsCompatibleWithAnyType) {
    EXPECT_EQ(print("UPDATE users SET age = NULL"), "(UPDATE users (SET (#0.2 NULL)))");
    EXPECT_NO_THROW(bind("UPDATE users SET name = NULL"));
}

TEST_F(BinderDml, UpdateRightSideMayReferenceColumns) {
    EXPECT_EQ(print("UPDATE users SET age = id"), "(UPDATE users (SET (#0.2 #0.0)))");
    err("UPDATE users SET age = name", ErrorKind::TypeMismatch, kAssignAge);
}

TEST_F(BinderDml, UpdateIntegerToDoubleAndBooleanExpression) {
    EXPECT_EQ(print("UPDATE t SET d = 1, c = (1 = 1)"), "(UPDATE t (SET (#0.1 1) (#0.0 (= 1 1))))");
}

TEST_F(BinderDml, UpdateErrors) {
    err("UPDATE users SET foo = 1", ErrorKind::UnknownColumn, "no such column: foo");
    err("UPDATE users SET age = 1, AGE = 2", ErrorKind::DuplicateColumn, "duplicate column: AGE");
    err("UPDATE nope SET a = 1", ErrorKind::UnknownTable, "no such table: nope");
    err("UPDATE users SET age = 1 WHERE age", ErrorKind::TypeMismatch,
        "type mismatch: WHERE must be BOOLEAN, got INTEGER");
}

// ---- INSERT ----

TEST_F(BinderDml, InsertAllColumns) {
    auto st = bind("INSERT INTO users VALUES (1,'Ada',30,10)");
    ASSERT_EQ(st->kind(), bound::BoundStmtKind::Insert);
    EXPECT_EQ(bound::toString(*st), "(INSERT users (VALUES (1 'Ada' 30 10)))");
    EXPECT_EQ(st->as<bound::BoundInsert>().table.name, "users");
}

TEST_F(BinderDml, InsertMultipleRows) {
    auto st = bind("INSERT INTO users VALUES (1,'a',NULL,NULL),(2,'b',3,4)");
    EXPECT_EQ(st->as<bound::BoundInsert>().rows.size(), 2u);
    EXPECT_EQ(bound::toString(*st), "(INSERT users (VALUES (1 'a' NULL NULL) (2 'b' 3 4)))");
}

TEST_F(BinderDml, InsertUnlistedColumnsBecomeNullLiterals) {
    auto st = bind("INSERT INTO users (name, id) VALUES ('Z', 7)");
    const auto& ins = st->as<bound::BoundInsert>();
    ASSERT_EQ(ins.rows.size(), 1u);
    const auto& row = ins.rows[0];
    ASSERT_EQ(row.size(), 4u); // puna širina, redoslijed deklaracije
    ASSERT_EQ(row[0]->kind(), bound::BoundExprKind::Literal);
    ASSERT_EQ(row[1]->kind(), bound::BoundExprKind::Literal);
    ASSERT_EQ(row[2]->kind(), bound::BoundExprKind::Literal);
    ASSERT_EQ(row[3]->kind(), bound::BoundExprKind::Literal);
    EXPECT_FALSE(isNull(row[0]->as<bound::BoundLiteral>().value));
    EXPECT_FALSE(isNull(row[1]->as<bound::BoundLiteral>().value));
    EXPECT_TRUE(isNull(row[2]->as<bound::BoundLiteral>().value));
    EXPECT_TRUE(isNull(row[3]->as<bound::BoundLiteral>().value));
    EXPECT_EQ(bound::toString(*st), "(INSERT users (VALUES (7 'Z' NULL NULL)))");
}

TEST_F(BinderDml, InsertUnlistedColumnsNullInEveryRow) {
    EXPECT_EQ(print("INSERT INTO users (id) VALUES (1),(2)"),
              "(INSERT users (VALUES (1 NULL NULL NULL) (2 NULL NULL NULL)))");
}

TEST_F(BinderDml, InsertValueCountErrors) {
    err("INSERT INTO users VALUES (1,'Ada')", ErrorKind::ValueCount,
        "wrong number of values: expected 4, got 2");
    err("INSERT INTO users (id) VALUES (1, 2)", ErrorKind::ValueCount,
        "wrong number of values: expected 1, got 2");
    // Greška u kasnijem retku.
    err("INSERT INTO users VALUES (1,'a',1,1),(2)", ErrorKind::ValueCount,
        "wrong number of values: expected 4, got 1");
}

TEST_F(BinderDml, InsertTypeMismatch) {
    err("INSERT INTO users VALUES ('x','Ada',30,10)", ErrorKind::TypeMismatch,
        "type mismatch: cannot assign TEXT to INTEGER column id");
    // Nepodudaranje tek u drugom retku: nijedan red ne izlazi iz bindera.
    err("INSERT INTO users VALUES (1,'a',1,1),(2,'b','x',1)", ErrorKind::TypeMismatch, kAssignAge);
}

TEST_F(BinderDml, InsertColumnListErrors) {
    err("INSERT INTO users (id, foo) VALUES (1, 2)", ErrorKind::UnknownColumn,
        "no such column: foo");
    err("INSERT INTO users (id, ID) VALUES (1, 2)", ErrorKind::DuplicateColumn,
        "duplicate column: ID");
    err("INSERT INTO nope VALUES (1)", ErrorKind::UnknownTable, "no such table: nope");
}

TEST_F(BinderDml, InsertValuesCannotReferenceColumns) {
    err("INSERT INTO users VALUES (id, 'a', 1, 1)", ErrorKind::UnknownColumn, "no such column: id");
    err("INSERT INTO users VALUES (u.id, 'a', 1, 1)", ErrorKind::UnknownColumn,
        "no such column: u.id");
}

TEST_F(BinderDml, InsertIntegerIntoDoubleColumnButNotText) {
    EXPECT_EQ(print("INSERT INTO t VALUES (1 = 1, 1)"), "(INSERT t (VALUES ((= 1 1) 1)))");
    err("INSERT INTO t (d) VALUES ('x')", ErrorKind::TypeMismatch,
        "type mismatch: cannot assign TEXT to DOUBLE column d");
}

TEST_F(BinderDml, InsertErrorPrecedence) {
    // tablica -> lista stupaca slijeva nadesno -> broj vrijednosti po retku -> tipovi.
    err("INSERT INTO users (foo) VALUES (1, 2)", ErrorKind::UnknownColumn, "no such column: foo");
    err("INSERT INTO users (id, ID) VALUES ('x')", ErrorKind::DuplicateColumn,
        "duplicate column: ID");
    err("INSERT INTO nope (foo) VALUES (1, 2)", ErrorKind::UnknownTable, "no such table: nope");
    err("INSERT INTO users VALUES ('x','a',1)", ErrorKind::ValueCount,
        "wrong number of values: expected 4, got 3");
}

TEST_F(BinderDml, AssignmentRejectsIncompatibleTypes) {
    err("INSERT INTO t (c) VALUES (1)", ErrorKind::TypeMismatch,
        "type mismatch: cannot assign INTEGER to BOOLEAN column c");
    // Parser ne podržava decimalne literale ("unsupported: decimal literals"), pa se izraz tipa
    // DOUBLE dobiva iz DOUBLE stupca.
    cat.createTable("m", {{"i", Type::Integer}, {"d", Type::Double}});
    err("UPDATE m SET i = d", ErrorKind::TypeMismatch,
        "type mismatch: cannot assign DOUBLE to INTEGER column i");
    EXPECT_NO_THROW(bind("UPDATE m SET d = d"));
    err("UPDATE t SET c = d", ErrorKind::TypeMismatch,
        "type mismatch: cannot assign DOUBLE to BOOLEAN column c");
    err("UPDATE users SET age = (1 = 1)", ErrorKind::TypeMismatch,
        "type mismatch: cannot assign BOOLEAN to INTEGER column age");
    // NULL prolazi u BOOLEAN i DOUBLE; DOUBLE u DOUBLE također.
    EXPECT_EQ(print("INSERT INTO t VALUES (NULL, NULL)"), "(INSERT t (VALUES (NULL NULL)))");
}

// ---- Catalog ----

TEST_F(BinderDml, DmlBindDoesNotMutateCatalog) {
    const auto users = *cat.findTable("users");
    const auto t = *cat.findTable("t");
    bind("INSERT INTO users (name, id) VALUES ('Z', 7)");
    bind("UPDATE users SET age = 5 WHERE id = 1");
    bind("INSERT INTO t VALUES (1 = 1, 1)");
    // I kad bind baci.
    EXPECT_THROW(bind("INSERT INTO users VALUES ('x','Ada',30,10)"), LusqlError);
    EXPECT_THROW(bind("UPDATE users SET age = 'x'"), LusqlError);
    EXPECT_EQ(*cat.findTable("users"), users);
    EXPECT_EQ(*cat.findTable("t"), t);
    EXPECT_EQ(cat.findTable("cities")->columns.size(), 2u);
}

#include <gtest/gtest.h>

#include <string>

#include "binder_test_util.h"

using namespace lusql;
using lusql::bound::BoundSelect;
using lusql::testutil::bindSql;
using lusql::testutil::makeFixtureCatalog;

namespace {

class BinderTypes : public ::testing::Test {
  protected:
    Catalog cat = makeFixtureCatalog();

    bound::BoundStmtPtr bind(const std::string& sql) { return bindSql(cat, sql); }
    void err(const std::string& sql, const std::string& msg) {
        testutil::expectErr(cat, sql, ErrorKind::TypeMismatch, msg);
    }
    std::string print(const std::string& sql) { return bound::toString(*bind(sql)); }

    const bound::BoundExpr& whereOf(const bound::BoundStatement& st) {
        const auto& w = st.as<BoundSelect>().where;
        EXPECT_NE(w, nullptr);
        return *w;
    }
};

} // namespace

TEST_F(BinderTypes, IntVsTextInWhere) {
    err("SELECT * FROM users WHERE age > 'hi'", "type mismatch: INTEGER > TEXT");
}

TEST_F(BinderTypes, TextVsIntReversed) {
    err("SELECT * FROM users WHERE 'hi' < age", "type mismatch: TEXT < INTEGER");
}

TEST_F(BinderTypes, NullLiteralCompatible) {
    for (const char* sql :
         {"SELECT * FROM users WHERE age = NULL", "SELECT * FROM users WHERE NULL = name"}) {
        auto st = bind(sql);
        EXPECT_EQ(whereOf(*st).type(), std::optional<Type>(Type::Boolean)) << sql;
    }
}

TEST_F(BinderTypes, WhereMustBeBoolean) {
    err("SELECT * FROM users WHERE age", "type mismatch: WHERE must be BOOLEAN, got INTEGER");
}

TEST_F(BinderTypes, WhereNullAllowed) {
    auto st = bind("SELECT * FROM users WHERE NULL");
    EXPECT_FALSE(whereOf(*st).type().has_value());
}

TEST_F(BinderTypes, AndOperandNotBoolean) {
    err("SELECT * FROM users WHERE age = 1 AND name",
        "type mismatch: AND operand must be BOOLEAN, got TEXT");
    err("SELECT * FROM users WHERE age = 1 OR name",
        "type mismatch: OR operand must be BOOLEAN, got TEXT");
    err("SELECT * FROM users WHERE NOT age",
        "type mismatch: NOT operand must be BOOLEAN, got INTEGER");
}

TEST_F(BinderTypes, IsNullAnyType) {
    auto st = bind("SELECT * FROM users WHERE name IS NOT NULL");
    EXPECT_EQ(whereOf(*st).type(), std::optional<Type>(Type::Boolean));
}

TEST_F(BinderTypes, BetweenMismatch) {
    err("SELECT * FROM users WHERE age BETWEEN 1 AND 'x'",
        "type mismatch: INTEGER BETWEEN INTEGER AND TEXT");
    EXPECT_NO_THROW(bind("SELECT * FROM users WHERE age BETWEEN NULL AND 10"));
}

TEST_F(BinderTypes, NestedBoolCompare) {
    EXPECT_NO_THROW(bind("SELECT * FROM users WHERE (age = 1) = TRUE"));
}

TEST_F(BinderTypes, OnMustBeBoolean) {
    err("SELECT * FROM users u JOIN cities c ON u.id",
        "type mismatch: ON must be BOOLEAN, got INTEGER");
}

TEST_F(BinderTypes, NameBeforeType) {
    testutil::expectErr(cat, "SELECT * FROM users WHERE foo > 'x'", ErrorKind::UnknownColumn,
                        "no such column: foo");
}

TEST_F(BinderTypes, PrinterShape) {
    EXPECT_EQ(print("SELECT * FROM users WHERE age > 30"),
              "(SELECT (OUTPUT (id #0.0 INTEGER) (name #0.1 TEXT) (age #0.2 INTEGER) "
              "(city_id #0.3 INTEGER)) (FROM (#0 users AS users)) (WHERE (> #0.2 30)))");
    EXPECT_EQ(print("SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id "
                    "WHERE u.age > 20"),
              "(SELECT (OUTPUT (u.name #0.1 TEXT) (c.name #1.1 TEXT)) (FROM (#0 users AS u)) "
              "(JOIN (#1 cities AS c) (= #0.3 #1.0)) (WHERE (> #0.2 20)))");
    EXPECT_EQ(print("SELECT u.name, c.name, o.total FROM users u "
                    "JOIN cities c ON u.city_id = c.id JOIN orders o ON o.user_id = u.id"),
              "(SELECT (OUTPUT (u.name #0.1 TEXT) (c.name #1.1 TEXT) (o.total #2.2 INTEGER)) "
              "(FROM (#0 users AS u)) (JOIN (#1 cities AS c) (= #0.3 #1.0)) "
              "(JOIN (#2 orders AS o) (= #2.1 #0.0)))");
    EXPECT_EQ(print("SELECT NAME FROM USERS WHERE name IS NOT NULL AND NOT (age BETWEEN 1 AND 10)"),
              "(SELECT (OUTPUT (NAME #0.1 TEXT)) (FROM (#0 users AS USERS)) "
              "(WHERE (AND (IS NOT NULL #0.1) (NOT (BETWEEN #0.2 1 10)))))");
    EXPECT_EQ(print("DELETE FROM users"), "(DELETE users)");
    EXPECT_EQ(print("DELETE FROM users WHERE id = 1000"), "(DELETE users (WHERE (= #0.0 1000)))");
}

TEST_F(BinderTypes, DoubleVsIntLimitation) {
    cat.createTable("t", {{"d", Type::Double}});
    err("SELECT * FROM t WHERE d > 1", "type mismatch: DOUBLE > INTEGER");
}

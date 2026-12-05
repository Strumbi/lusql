#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <variant>

#include "lusql/value.h"

using namespace lusql;

TEST(Value, IsNull) {
    EXPECT_TRUE(isNull(kNull));
    EXPECT_FALSE(isNull(makeInt(0)));
    EXPECT_FALSE(isNull(makeText("")));
    EXPECT_FALSE(isNull(makeBool(false)));
}

TEST(Value, TypeOf) {
    EXPECT_EQ(typeOf(makeInt(1)), Type::Integer);
    EXPECT_EQ(typeOf(makeText("a")), Type::Text);
    EXPECT_EQ(typeOf(makeBool(true)), Type::Boolean);
    EXPECT_EQ(typeOf(makeDouble(1.5)), Type::Double);
    EXPECT_EQ(typeOf(kNull), std::nullopt);
}

TEST(Value, ToString) {
    EXPECT_EQ(toString(makeInt(1000)), "1000");
    EXPECT_EQ(toString(makeInt(-5)), "-5");
    EXPECT_EQ(toString(makeInt(std::numeric_limits<std::int64_t>::min())), "-9223372036854775808");
    EXPECT_EQ(toString(makeText("it's")), "it's");
    EXPECT_EQ(toString(makeText("")), "");
    EXPECT_EQ(toString(makeBool(true)), "TRUE");
    EXPECT_EQ(toString(makeBool(false)), "FALSE");
    EXPECT_EQ(toString(makeDouble(2.5)), "2.5");
    EXPECT_EQ(toString(makeDouble(2.0)), "2.0");
    EXPECT_EQ(toString(makeDouble(0.1)), "0.1");
    EXPECT_EQ(toString(makeDouble(0.1 + 0.2)), "0.30000000000000004");
    EXPECT_EQ(toString(makeDouble(1e20)), "1e+20");
    EXPECT_EQ(toString(kNull), "NULL");
}

TEST(Value, ToSqlLiteral) {
    EXPECT_EQ(toSqlLiteral(makeText("it's")), "'it''s'");
    EXPECT_EQ(toSqlLiteral(makeText("")), "''");
    EXPECT_EQ(toSqlLiteral(kNull), "NULL");
    EXPECT_EQ(toSqlLiteral(makeInt(1000)), "1000");
    EXPECT_EQ(toSqlLiteral(makeBool(true)), "TRUE");
}

TEST(Value, Construction) {
    EXPECT_TRUE(std::holds_alternative<std::string>(Value{"abc"}));
    EXPECT_TRUE(std::holds_alternative<std::int64_t>(Value{std::int64_t{1}}));
    EXPECT_TRUE(std::holds_alternative<double>(Value{2.5}));
    EXPECT_TRUE(std::holds_alternative<bool>(Value{true}));

    EXPECT_TRUE(std::holds_alternative<std::int64_t>(makeInt(1)));
    EXPECT_TRUE(std::holds_alternative<std::string>(makeText("x")));
    EXPECT_TRUE(std::holds_alternative<bool>(makeBool(true)));
    EXPECT_TRUE(std::holds_alternative<double>(makeDouble(1.0)));
    EXPECT_TRUE(std::holds_alternative<Null>(Value{kNull}));
}

TEST(Value, ConstructionFromIntLiteral) {
    // Value{1}: int se pretvara u int64_t (jedina neuska konverzija u cijeli broj).
    Value v{1};
    EXPECT_TRUE(std::holds_alternative<std::int64_t>(v));
}

TEST(Value, Row) {
    Row r{makeInt(1), kNull, makeText("x")};
    EXPECT_EQ(r.size(), 3u);
    EXPECT_TRUE(isNull(r[1]));
    EXPECT_FALSE(isNull(r[0]));
}

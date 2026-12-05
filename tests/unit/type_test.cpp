#include "lusql/type.h"

#include <gtest/gtest.h>

#include <string_view>

namespace lusql {
namespace {

TEST(Type, ParsesIntegerCaseInsensitive) {
    EXPECT_EQ(parseType("integer"), Type::Integer);
    EXPECT_EQ(parseType("INTEGER"), Type::Integer);
    EXPECT_EQ(parseType("BigInt"), Type::Integer);
}

TEST(Type, ParsesTextCaseInsensitive) {
    EXPECT_EQ(parseType("text"), Type::Text);
    EXPECT_EQ(parseType("VarChar"), Type::Text);
}

TEST(Type, ParsesBooleanAndDouble) {
    EXPECT_EQ(parseType("boolean"), Type::Boolean);
    EXPECT_EQ(parseType("DOUBLE"), Type::Double);
}

TEST(Type, RejectsUnknownNames) {
    for (std::string_view s :
         {"FOO", "", "INT", "BOOL", "VARCHAR(10)", " INTEGER", "INTEGER ", "INTEGERX", "INTEGE"}) {
        EXPECT_FALSE(parseType(s).has_value()) << "'" << s << "'";
    }
}

TEST(Type, TypeNameCanonical) {
    EXPECT_EQ(typeName(Type::Integer), "INTEGER");
    EXPECT_EQ(typeName(Type::Text), "TEXT");
    EXPECT_EQ(typeName(Type::Boolean), "BOOLEAN");
    EXPECT_EQ(typeName(Type::Double), "DOUBLE");
}

TEST(Type, RoundTrip) {
    for (Type t : {Type::Integer, Type::Text, Type::Boolean, Type::Double}) {
        EXPECT_EQ(parseType(typeName(t)), t);
    }
}

TEST(Type, AliasesMapToCanonicalName) {
    EXPECT_EQ(typeName(*parseType("bigint")), "INTEGER");
    EXPECT_EQ(typeName(*parseType("varchar")), "TEXT");
}

} // namespace
} // namespace lusql

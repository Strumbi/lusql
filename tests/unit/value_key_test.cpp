// Testovi pomocnih funkcija ključa indeksa (korak 5.1).
#include "index/value_key.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "lusql/error.h"

namespace lusql {
namespace {

const double kNaN = std::numeric_limits<double>::quiet_NaN();

TEST(ValueKey, IsIndexable) {
    EXPECT_FALSE(isIndexable(kNull));
    EXPECT_FALSE(isIndexable(makeDouble(kNaN)));
    EXPECT_TRUE(isIndexable(makeInt(0)));
    EXPECT_TRUE(isIndexable(makeText("")));
    EXPECT_TRUE(isIndexable(makeBool(false)));
    EXPECT_TRUE(isIndexable(makeDouble(-0.0)));
}

TEST(ValueKey, NegativeZeroEqualsZeroWithSameHash) {
    EXPECT_TRUE(keyEquals(makeDouble(-0.0), makeDouble(0.0)));
    EXPECT_EQ(keyHash(makeDouble(-0.0)), keyHash(makeDouble(0.0)));
}

TEST(ValueKey, EqualsSameValueSameHash) {
    EXPECT_TRUE(keyEquals(makeInt(7), makeInt(7)));
    EXPECT_EQ(keyHash(makeInt(7)), keyHash(makeInt(7)));
    EXPECT_EQ(keyHash(makeText("abc")), keyHash(makeText("abc")));
    EXPECT_FALSE(keyEquals(makeInt(7), makeInt(8)));
}

TEST(ValueKey, DifferentTypesAreNotEqualAndDoNotThrow) {
    EXPECT_FALSE(keyEquals(makeInt(1), makeBool(true)));
    EXPECT_FALSE(keyEquals(makeInt(1), makeDouble(1.0)));
    EXPECT_FALSE(keyEquals(makeBool(true), makeDouble(1.0)));
    EXPECT_FALSE(keyEquals(makeInt(1), makeText("1")));
}

TEST(ValueKey, TextEqualityIsCaseSensitive) {
    EXPECT_FALSE(keyEquals(makeText("a"), makeText("A")));
    EXPECT_TRUE(keyEquals(makeText("a"), makeText("a")));
}

TEST(ValueKey, LessIsNumericNotTextual) {
    EXPECT_TRUE(keyLess(makeInt(127), makeInt(1000)));
    EXPECT_FALSE(keyLess(makeInt(1000), makeInt(127)));
}

TEST(ValueKey, LessTextIsBytewise) {
    EXPECT_TRUE(keyLess(makeText("B"), makeText("a")));
    EXPECT_FALSE(keyLess(makeText("a"), makeText("B")));
}

TEST(ValueKey, LessBoolAndDouble) {
    EXPECT_TRUE(keyLess(makeBool(false), makeBool(true)));
    EXPECT_FALSE(keyLess(makeBool(true), makeBool(false)));
    EXPECT_TRUE(keyLess(makeDouble(-1.5), makeDouble(2.0)));
    EXPECT_FALSE(keyLess(makeDouble(2.0), makeDouble(-1.5)));
}

TEST(ValueKey, LessMixedTypesOrderedByVariantIndexAndDoNotThrow) {
    // 1 = INTEGER, 2 = TEXT, 3 = BOOLEAN, 4 = DOUBLE
    EXPECT_TRUE(keyLess(makeInt(999), makeText("a")));
    EXPECT_FALSE(keyLess(makeText("a"), makeInt(999)));
    EXPECT_TRUE(keyLess(makeText("z"), makeBool(false)));
    EXPECT_TRUE(keyLess(makeBool(true), makeDouble(-100.0)));
    EXPECT_FALSE(keyLess(makeDouble(-100.0), makeBool(true)));
}

TEST(ValueKey, LessIsIrreflexiveAndAsymmetric) {
    const std::vector<Value> sample = {makeInt(0),    makeInt(-5),      makeText(""),
                                       makeText("x"), makeBool(false),  makeBool(true),
                                       makeDouble(0), makeDouble(-0.0), makeDouble(2.5)};
    for (const auto& a : sample) {
        EXPECT_FALSE(keyLess(a, a)) << toSqlLiteral(a);
        for (const auto& b : sample)
            EXPECT_FALSE(keyLess(a, b) && keyLess(b, a));
    }
}

TEST(ValueKey, FunctorsDelegate) {
    EXPECT_TRUE(KeyEq{}(makeInt(1), makeInt(1)));
    EXPECT_TRUE(KeyLess{}(makeInt(1), makeInt(2)));
    EXPECT_EQ(KeyHash{}(makeInt(1)), keyHash(makeInt(1)));
}

TEST(ValueKey, CheckKeyTypeThrowsWithBothTypeNames) {
    try {
        checkKeyType(Type::Integer, makeText("x"));
        FAIL() << "ocekivana iznimka";
    } catch (const InternalError& e) {
        const std::string w = e.what();
        EXPECT_NE(w.find("key type mismatch"), std::string::npos) << w;
        EXPECT_NE(w.find("INTEGER"), std::string::npos) << w;
        EXPECT_NE(w.find("TEXT"), std::string::npos) << w;
    }
}

TEST(ValueKey, CheckKeyTypeAcceptsMatchingNullAndNaN) {
    EXPECT_NO_THROW(checkKeyType(Type::Integer, kNull));
    EXPECT_NO_THROW(checkKeyType(Type::Integer, makeInt(1)));
    EXPECT_NO_THROW(checkKeyType(Type::Double, makeDouble(kNaN)));
    EXPECT_THROW(checkKeyType(Type::Double, makeInt(1)), InternalError);
    EXPECT_THROW(checkKeyType(Type::Boolean, makeInt(1)), InternalError);
}

TEST(ValueKey, RidListHelpers) {
    std::vector<RID> v;
    EXPECT_TRUE(insertRid(v, RID{0, 3}));
    EXPECT_TRUE(insertRid(v, RID{0, 1}));
    EXPECT_TRUE(insertRid(v, RID{1, 0}));
    EXPECT_FALSE(insertRid(v, RID{0, 1}));
    EXPECT_EQ(v, (std::vector<RID>{{0, 1}, {0, 3}, {1, 0}}));
    EXPECT_TRUE(containsRid(v, RID{0, 3}));
    EXPECT_FALSE(containsRid(v, RID{0, 2}));
    EXPECT_TRUE(eraseRid(v, RID{0, 3}));
    EXPECT_FALSE(eraseRid(v, RID{0, 3}));
    EXPECT_EQ(v, (std::vector<RID>{{0, 1}, {1, 0}}));
}

} // namespace
} // namespace lusql

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <string>

#include "common/compare.h"
#include "lusql/error.h"

using namespace lusql;

namespace {
constexpr std::array<CmpOp, 6> kOps = {CmpOp::Eq, CmpOp::Ne, CmpOp::Lt,
                                       CmpOp::Le, CmpOp::Gt, CmpOp::Ge};
constexpr Tri T = Tri::True;
constexpr Tri F = Tri::False;
constexpr Tri U = Tri::Unknown;

// Redoslijed: Eq, Ne, Lt, Le, Gt, Ge.
void expectAll(const Value& a, const Value& b, std::array<Tri, 6> want) {
    for (std::size_t i = 0; i < kOps.size(); ++i) {
        EXPECT_EQ(compare(a, kOps[i], b), want[i])
            << "op " << cmpOpSymbol(kOps[i]) << " a=" << toSqlLiteral(a)
            << " b=" << toSqlLiteral(b);
    }
}

void expectInternal(const Value& a, const Value& b) {
    for (CmpOp op : kOps) {
        try {
            (void)compare(a, op, b);
            ADD_FAILURE() << "expected LusqlError";
        } catch (const LusqlError& e) {
            EXPECT_EQ(e.kind(), ErrorKind::Internal);
        }
    }
}
}  // namespace

TEST(Compare, NullEqualsNullIsUnknownForAllOps) {
    for (CmpOp op : kOps) {
        EXPECT_EQ(compare(kNull, op, kNull), U) << cmpOpSymbol(op);
    }
}

TEST(Compare, NullWithAnythingIsUnknownWithoutThrow) {
    for (CmpOp op : kOps) {
        EXPECT_EQ(compare(kNull, op, makeInt(1)), U);
        EXPECT_EQ(compare(makeInt(1), op, kNull), U);
        EXPECT_EQ(compare(kNull, op, makeText("x")), U);
        EXPECT_EQ(compare(makeText("x"), op, kNull), U);
        EXPECT_EQ(compare(kNull, op, makeBool(true)), U);
        EXPECT_EQ(compare(makeDouble(1.0), op, kNull), U);
    }
}

TEST(Compare, NullAgeNotEqual30IsUnknown) {
    EXPECT_EQ(compare(kNull, CmpOp::Ne, makeInt(30)), U);
}

TEST(Compare, Integer1000Vs127) {
    const Value a = makeInt(1000), b = makeInt(127);
    EXPECT_EQ(compare(a, CmpOp::Gt, b), T);
    EXPECT_EQ(compare(a, CmpOp::Lt, b), F);
    EXPECT_EQ(compare(a, CmpOp::Eq, b), F);
    EXPECT_EQ(compare(a, CmpOp::Ne, b), T);
    EXPECT_EQ(compare(a, CmpOp::Ge, b), T);
    EXPECT_EQ(compare(a, CmpOp::Le, b), F);
}

TEST(Compare, IntegerBoundaries) {
    expectAll(makeInt(127), makeInt(128), {F, T, T, T, F, F});
    expectAll(makeInt(255), makeInt(256), {F, T, T, T, F, F});
    expectAll(makeInt(-1), makeInt(1), {F, T, T, T, F, F});
    expectAll(makeInt(std::numeric_limits<std::int64_t>::min()),
              makeInt(std::numeric_limits<std::int64_t>::max()), {F, T, T, T, F, F});
    expectAll(makeInt(30), makeInt(30), {T, F, F, T, F, T});
}

TEST(Compare, TextLexicographic) {
    auto lt = [](const char* a, const char* b) {
        expectAll(makeText(a), makeText(b), {F, T, T, T, F, F});
    };
    lt("Ada", "Ben");
    lt("Split", "Zagreb");
    lt("abc", "abd");
    lt("ab", "abc");
    lt("", "a");
    lt("Z", "a");
    lt("10", "9");
    EXPECT_EQ(compare(makeText("Zagreb"), CmpOp::Gt, makeText("Split")), T);
    expectAll(makeText("Ada"), makeText("Ada"), {T, F, F, T, F, T});
}

TEST(Compare, Boolean) {
    EXPECT_EQ(compare(makeBool(true), CmpOp::Eq, makeBool(true)), T);
    EXPECT_EQ(compare(makeBool(true), CmpOp::Ne, makeBool(false)), T);
    EXPECT_EQ(compare(makeBool(false), CmpOp::Lt, makeBool(true)), T);
    EXPECT_EQ(compare(makeBool(true), CmpOp::Lt, makeBool(false)), F);
}

TEST(Compare, Double) {
    EXPECT_EQ(compare(makeDouble(1.5), CmpOp::Lt, makeDouble(2.5)), T);
    EXPECT_EQ(compare(makeDouble(2.0), CmpOp::Eq, makeDouble(2.0)), T);
}

TEST(Compare, DoubleNaN) {
    const Value nan = makeDouble(std::numeric_limits<double>::quiet_NaN());
    EXPECT_EQ(compare(nan, CmpOp::Ne, makeDouble(1.0)), T);
    EXPECT_EQ(compare(nan, CmpOp::Eq, makeDouble(1.0)), F);
    EXPECT_EQ(compare(nan, CmpOp::Lt, makeDouble(1.0)), F);
    EXPECT_EQ(compare(nan, CmpOp::Ge, makeDouble(1.0)), F);
    EXPECT_EQ(compare(nan, CmpOp::Eq, nan), F);
}

TEST(Compare, IncompatibleTypesThrowInternal) {
    expectInternal(makeInt(1), makeText("a"));
    expectInternal(makeText("a"), makeInt(1));
    expectInternal(makeInt(1), makeBool(true));
    expectInternal(makeText("a"), makeBool(true));
    expectInternal(makeInt(1), makeDouble(1.0));
    expectInternal(makeDouble(1.0), makeInt(1));
}

TEST(Compare, IncompatibleMessage) {
    try {
        (void)compare(makeInt(1), CmpOp::Eq, makeText("a"));
        FAIL() << "expected LusqlError";
    } catch (const LusqlError& e) {
        EXPECT_STREQ(e.what(), "internal error: cannot compare INTEGER with TEXT");
    }
}

TEST(Compare, Comparable) {
    const std::array<Type, 4> ts = {Type::Integer, Type::Text, Type::Boolean, Type::Double};
    for (Type a : ts) {
        for (Type b : ts) {
            EXPECT_EQ(comparable(a, b), a == b) << typeName(a) << " " << typeName(b);
        }
    }
}

TEST(Compare, OpSymbol) {
    EXPECT_EQ(cmpOpSymbol(CmpOp::Eq), "=");
    EXPECT_EQ(cmpOpSymbol(CmpOp::Ne), "<>");
    EXPECT_EQ(cmpOpSymbol(CmpOp::Lt), "<");
    EXPECT_EQ(cmpOpSymbol(CmpOp::Le), "<=");
    EXPECT_EQ(cmpOpSymbol(CmpOp::Gt), ">");
    EXPECT_EQ(cmpOpSymbol(CmpOp::Ge), ">=");
}

TEST(Compare, FlipIsInvolutionAndSwapsSides) {
    const std::array<std::pair<Value, Value>, 5> samples = {
        std::pair<Value, Value>{makeInt(1), makeInt(2)},
        {makeInt(5), makeInt(5)},
        {makeText("a"), makeText("b")},
        {makeBool(false), makeBool(true)},
        {makeDouble(2.5), makeDouble(1.5)}};
    for (CmpOp op : kOps) {
        EXPECT_EQ(flip(flip(op)), op);
        for (const auto& [a, b] : samples) {
            EXPECT_EQ(compare(a, flip(op), b), compare(b, op, a));
        }
    }
}

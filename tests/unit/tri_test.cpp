#include "common/tri.h"

#include <gtest/gtest.h>

#include <array>
#include <sstream>
#include <type_traits>

namespace lusql {
namespace {

constexpr Tri T = Tri::True;
constexpr Tri F = Tri::False;
constexpr Tri U = Tri::Unknown;

struct Case {
    Tri a;
    Tri b;
    Tri expected;
};

constexpr std::array<Tri, 3> kAll{T, F, U};

// Constexpr provjere.
static_assert(triAnd(T, U) == U);
static_assert(triAnd(F, U) == F);
static_assert(triOr(T, U) == T);
static_assert(triOr(F, U) == U);
static_assert(triNot(U) == U);
static_assert(triNot(T) == F);
static_assert(toTri(true) == T);
static_assert(toTri(false) == F);
static_assert(isTrue(T) && !isTrue(F) && !isTrue(U));
static_assert(!std::is_convertible_v<Tri, bool>);

TEST(Tri, AndFullTable) {
    const Case cases[] = {{T, T, T}, {T, F, F}, {T, U, U}, {F, T, F}, {F, F, F},
                          {F, U, F}, {U, T, U}, {U, F, F}, {U, U, U}};
    for (const auto& c : cases) {
        EXPECT_EQ(triAnd(c.a, c.b), c.expected) << triName(c.a) << " AND " << triName(c.b);
    }
}

TEST(Tri, OrFullTable) {
    const Case cases[] = {{T, T, T}, {T, F, T}, {T, U, T}, {F, T, T}, {F, F, F},
                          {F, U, U}, {U, T, T}, {U, F, U}, {U, U, U}};
    for (const auto& c : cases) {
        EXPECT_EQ(triOr(c.a, c.b), c.expected) << triName(c.a) << " OR " << triName(c.b);
    }
}

TEST(Tri, Commutativity) {
    for (Tri a : kAll) {
        for (Tri b : kAll) {
            EXPECT_EQ(triAnd(a, b), triAnd(b, a)) << triName(a) << "," << triName(b);
            EXPECT_EQ(triOr(a, b), triOr(b, a)) << triName(a) << "," << triName(b);
        }
    }
}

TEST(Tri, Not) {
    EXPECT_EQ(triNot(T), F);
    EXPECT_EQ(triNot(F), T);
    EXPECT_EQ(triNot(U), U);
}

TEST(Tri, DoubleNegation) {
    for (Tri a : kAll) {
        EXPECT_EQ(triNot(triNot(a)), a);
    }
}

TEST(Tri, IsTrueOnlyForTrue) {
    EXPECT_TRUE(isTrue(T));
    EXPECT_FALSE(isTrue(F));
    EXPECT_FALSE(isTrue(U));
}

TEST(Tri, ToTri) {
    EXPECT_EQ(toTri(true), T);
    EXPECT_EQ(toTri(false), F);
}

TEST(Tri, Names) {
    EXPECT_EQ(triName(T), "TRUE");
    EXPECT_EQ(triName(F), "FALSE");
    EXPECT_EQ(triName(U), "UNKNOWN");
}

TEST(Tri, StreamOperator) {
    std::ostringstream os;
    os << T << ' ' << F << ' ' << U;
    EXPECT_EQ(os.str(), "TRUE FALSE UNKNOWN");
}

} // namespace
} // namespace lusql

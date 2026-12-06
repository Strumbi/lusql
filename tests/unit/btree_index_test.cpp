// Testovi BTreeIndex raspona (korak 5.3).
#include "index/btree_index.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "lusql/error.h"

namespace lusql {
namespace {

using Rids = std::vector<RID>;
using OV = std::optional<Value>;
const double kNaN = std::numeric_limits<double>::quiet_NaN();

// Ključ k (1..10) ima RID (0, 11-k): RID-ovi su dodijeljeni obrnuto od ključeva.
RID ridFor(int k) {
    return RID{0, static_cast<std::uint16_t>(11 - k)};
}

class BTreeRange : public ::testing::Test {
  protected:
    BTreeRange() : idx(Type::Integer) {
        for (int k = 1; k <= 10; ++k)
            idx.insert(makeInt(k), ridFor(k));
    }
    // Očekivani rezultat za skup ključeva: sortiran po RID-u.
    static Rids expect(int from, int to) {
        Rids r;
        for (int k = from; k <= to; ++k)
            r.push_back(ridFor(k));
        std::sort(r.begin(), r.end());
        return r;
    }
    Rids range(OV lo, OV hi, bool li, bool hi_) const { return idx.range(lo, hi, li, hi_); }
    BTreeIndex idx;
};

TEST_F(BTreeRange, SupportsRange) {
    EXPECT_TRUE(idx.supportsRange());
}

TEST_F(BTreeRange, GreaterThan) {
    EXPECT_EQ(range(makeInt(3), std::nullopt, false, false), expect(4, 10));
}
TEST_F(BTreeRange, GreaterEqual) {
    EXPECT_EQ(range(makeInt(3), std::nullopt, true, false), expect(3, 10));
}
TEST_F(BTreeRange, LessThan) {
    EXPECT_EQ(range(std::nullopt, makeInt(3), false, false), expect(1, 2));
}
TEST_F(BTreeRange, LessEqual) {
    EXPECT_EQ(range(std::nullopt, makeInt(3), false, true), expect(1, 3));
}
TEST_F(BTreeRange, Between) {
    EXPECT_EQ(range(makeInt(3), makeInt(5), true, true), expect(3, 5));
}
TEST_F(BTreeRange, ExclusiveBoth) {
    EXPECT_EQ(range(makeInt(3), makeInt(5), false, false), expect(4, 4));
}
TEST_F(BTreeRange, HalfOpen) {
    EXPECT_EQ(range(makeInt(3), makeInt(5), true, false), expect(3, 4));
    EXPECT_EQ(range(makeInt(3), makeInt(5), false, true), expect(4, 5));
}

TEST_F(BTreeRange, ResultSortedByRidNotByKey) {
    Rids r = range(makeInt(3), makeInt(5), true, true);
    EXPECT_TRUE(std::is_sorted(r.begin(), r.end()));
    // ključ 3 ima najveći RID od tri, pa je zadnji; po ključu bi bio prvi
    EXPECT_EQ(r, (Rids{ridFor(5), ridFor(4), ridFor(3)}));
    EXPECT_NE(r.front(), ridFor(3));
}

TEST_F(BTreeRange, SortedByRidAcrossKeysWithDuplicates) {
    idx.insert(makeInt(3), RID{0, 100});
    idx.insert(makeInt(5), RID{0, 0});
    Rids r = range(makeInt(3), makeInt(5), true, true);
    EXPECT_EQ(r.size(), 5u);
    EXPECT_TRUE(std::is_sorted(r.begin(), r.end()));
    EXPECT_EQ(r.front(), (RID{0, 0}));
    EXPECT_EQ(r.back(), (RID{0, 100}));
}

TEST_F(BTreeRange, NoBoundsReturnsEverythingRegardlessOfFlags) {
    for (bool a : {false, true})
        for (bool b : {false, true}) {
            Rids r = range(std::nullopt, std::nullopt, a, b);
            EXPECT_EQ(r, expect(1, 10));
        }
}

TEST_F(BTreeRange, NulloptBoundIgnoresItsFlag) {
    for (bool flag : {false, true}) {
        EXPECT_EQ(range(makeInt(3), std::nullopt, true, flag), expect(3, 10));
        EXPECT_EQ(range(makeInt(3), std::nullopt, false, flag), expect(4, 10));
        EXPECT_EQ(range(std::nullopt, makeInt(3), flag, true), expect(1, 3));
        EXPECT_EQ(range(std::nullopt, makeInt(3), flag, false), expect(1, 2));
    }
}

TEST_F(BTreeRange, LoGreaterThanHiIsEmpty) {
    EXPECT_TRUE(range(makeInt(5), makeInt(3), true, true).empty());
}

TEST_F(BTreeRange, LoEqualsHi) {
    EXPECT_TRUE(range(makeInt(4), makeInt(4), false, true).empty());
    EXPECT_TRUE(range(makeInt(4), makeInt(4), true, false).empty());
    EXPECT_TRUE(range(makeInt(4), makeInt(4), false, false).empty());
    EXPECT_EQ(range(makeInt(4), makeInt(4), true, true), idx.lookup(makeInt(4)));
    EXPECT_EQ(range(makeInt(4), makeInt(4), true, true), (Rids{ridFor(4)}));
}

TEST_F(BTreeRange, NullOrNaNBoundIsEmpty) {
    EXPECT_TRUE(range(OV{kNull}, makeInt(5), true, true).empty());
    EXPECT_TRUE(range(makeInt(1), OV{kNull}, true, true).empty());
    EXPECT_TRUE(range(OV{kNull}, std::nullopt, true, true).empty());
    EXPECT_TRUE(range(std::nullopt, OV{kNull}, true, true).empty());

    BTreeIndex d(Type::Double);
    d.insert(makeDouble(1.0), RID{0, 1});
    EXPECT_TRUE(d.range(OV{makeDouble(kNaN)}, std::nullopt, true, true).empty());
    EXPECT_TRUE(d.range(std::nullopt, OV{makeDouble(kNaN)}, true, true).empty());
}

TEST_F(BTreeRange, OutOfRangeBounds) {
    EXPECT_TRUE(range(makeInt(100), std::nullopt, true, true).empty());
    EXPECT_EQ(range(makeInt(-100), makeInt(100), true, true), expect(1, 10));
    EXPECT_TRUE(range(std::nullopt, makeInt(0), true, true).empty());
}

TEST_F(BTreeRange, WrongBoundTypeThrowsSeparately) {
    EXPECT_THROW(range(OV{makeText("a")}, std::nullopt, true, true), InternalError);
    EXPECT_THROW(range(std::nullopt, OV{makeText("a")}, true, true), InternalError);
    EXPECT_THROW(range(makeInt(1), OV{makeBool(true)}, true, true), InternalError);
    EXPECT_THROW(range(OV{makeDouble(1.0)}, makeInt(3), true, true), InternalError);
}

TEST_F(BTreeRange, RangeAfterRemoveReflectsRemoval) {
    idx.remove(makeInt(4), ridFor(4));
    EXPECT_EQ(range(makeInt(3), makeInt(5), true, true).size(), 2u);
    EXPECT_EQ(idx.keyCount(), 9u);
}

TEST(BTreeIndex, TextRange) {
    BTreeIndex idx(Type::Text);
    const std::vector<std::string> keys = {"a", "b", "c", "d", "e"};
    for (std::uint16_t i = 0; i < keys.size(); ++i)
        idx.insert(makeText(keys[i]), RID{0, i});
    EXPECT_EQ(idx.range(OV{makeText("b")}, OV{makeText("d")}, true, true),
              (Rids{RID{0, 1}, RID{0, 2}, RID{0, 3}}));
    EXPECT_EQ(idx.range(OV{makeText("b")}, OV{makeText("d")}, false, false), (Rids{RID{0, 2}}));
}

TEST(BTreeIndex, IntegerOrderIsNumeric) {
    BTreeIndex idx(Type::Integer);
    idx.insert(makeInt(1000), RID{0, 1});
    idx.insert(makeInt(127), RID{0, 2});
    idx.insert(makeInt(-5), RID{0, 3});
    EXPECT_EQ(idx.range(OV{makeInt(100)}, OV{makeInt(500)}, true, true), (Rids{RID{0, 2}}));
    EXPECT_EQ(idx.range(makeInt(127), std::nullopt, false, false), (Rids{RID{0, 1}}));
}

TEST(BTreeIndex, DoubleRangeIncludesNegativeZero) {
    BTreeIndex idx(Type::Double);
    idx.insert(makeDouble(-0.0), RID{0, 1});
    idx.insert(makeDouble(1.5), RID{0, 2});
    EXPECT_EQ(idx.range(OV{makeDouble(0.0)}, OV{makeDouble(1.0)}, true, true), (Rids{RID{0, 1}}));
    EXPECT_TRUE(idx.range(OV{makeDouble(0.0)}, OV{makeDouble(1.0)}, false, true).empty());
}

} // namespace
} // namespace lusql

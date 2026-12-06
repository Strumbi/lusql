// Testovi zajednickog ponasanja indeksa (TYPED_TEST nad HashIndex i BTreeIndex)
// i specificnosti HashIndexa (koraci 5.2, 5.4, 5.5).
#include "index/btree_index.h"
#include "index/hash_index.h"

#include <gtest/gtest.h>

#include <limits>
#include <string>
#include <vector>

#include "lusql/error.h"

namespace lusql {
namespace {

using Rids = std::vector<RID>;
const double kNaN = std::numeric_limits<double>::quiet_NaN();
const RID r1{0, 1}, r2{0, 2}, r3{0, 3};

template <typename F> void expectInternal(F&& f, const std::string& part) {
    try {
        f();
        FAIL() << "ocekivana iznimka: " << part;
    } catch (const InternalError& e) {
        const std::string w = e.what();
        EXPECT_EQ(w.rfind("internal error: ", 0), 0u) << w;
        EXPECT_NE(w.find(part), std::string::npos) << w;
    }
}

template <typename T> class IndexCommon : public ::testing::Test {};
using IndexTypes = ::testing::Types<HashIndex, BTreeIndex>;
TYPED_TEST_SUITE(IndexCommon, IndexTypes);

TYPED_TEST(IndexCommon, DuplicatesReturnedSortedByRid) {
    TypeParam idx(Type::Integer);
    idx.insert(makeInt(5), r1);
    idx.insert(makeInt(5), r3);
    idx.insert(makeInt(5), r2);
    EXPECT_EQ(idx.lookup(makeInt(5)), (Rids{r1, r2, r3}));
    EXPECT_EQ(idx.keyCount(), 1u);
    EXPECT_EQ(idx.entryCount(), 3u);
    EXPECT_EQ(idx.keyType(), Type::Integer);
}

TYPED_TEST(IndexCommon, RemoveOneOfManyThenAll) {
    TypeParam idx(Type::Integer);
    idx.insert(makeInt(5), r1);
    idx.insert(makeInt(5), r2);
    idx.insert(makeInt(5), r3);
    idx.remove(makeInt(5), r2);
    EXPECT_EQ(idx.lookup(makeInt(5)), (Rids{r1, r3}));
    EXPECT_EQ(idx.keyCount(), 1u);
    EXPECT_EQ(idx.entryCount(), 2u);
    idx.remove(makeInt(5), r1);
    EXPECT_EQ(idx.keyCount(), 1u); // ključ ostaje dok ima RID-ova
    idx.remove(makeInt(5), r3);
    EXPECT_EQ(idx.keyCount(), 0u);
    EXPECT_EQ(idx.entryCount(), 0u);
    EXPECT_TRUE(idx.lookup(makeInt(5)).empty());
}

TYPED_TEST(IndexCommon, ReinsertAfterRemove) {
    TypeParam idx(Type::Integer);
    idx.insert(makeInt(5), r1);
    idx.remove(makeInt(5), r1);
    idx.insert(makeInt(5), r1);
    EXPECT_EQ(idx.lookup(makeInt(5)), (Rids{r1}));
}

TYPED_TEST(IndexCommon, NullIsNeverStored) {
    TypeParam idx(Type::Integer);
    idx.insert(kNull, r1);
    EXPECT_EQ(idx.entryCount(), 0u);
    EXPECT_EQ(idx.keyCount(), 0u);
    EXPECT_NO_THROW(idx.remove(kNull, r1));
    EXPECT_TRUE(idx.lookup(kNull).empty());
    // dvaput isti (NULL, RID) nije duplikat jer se ne pohranjuje
    EXPECT_NO_THROW(idx.insert(kNull, r1));
}

TYPED_TEST(IndexCommon, NaNIsNeverStored) {
    TypeParam idx(Type::Double);
    idx.insert(makeDouble(kNaN), r1);
    EXPECT_EQ(idx.entryCount(), 0u);
    EXPECT_EQ(idx.keyCount(), 0u);
    EXPECT_NO_THROW(idx.remove(makeDouble(kNaN), r1));
    EXPECT_TRUE(idx.lookup(makeDouble(kNaN)).empty());
}

TYPED_TEST(IndexCommon, DuplicatePairThrowsAndStateUnchanged) {
    TypeParam idx(Type::Integer);
    idx.insert(makeInt(5), RID{0, 3});
    expectInternal([&] { idx.insert(makeInt(5), RID{0, 3}); },
                   "index: duplicate entry for rid (0,3)");
    EXPECT_EQ(idx.entryCount(), 1u);
    EXPECT_EQ(idx.keyCount(), 1u);
    EXPECT_EQ(idx.lookup(makeInt(5)), (Rids{RID{0, 3}}));
}

TYPED_TEST(IndexCommon, RemoveMissingKeyThrowsNoEmptyKeyLeft) {
    TypeParam idx(Type::Integer);
    idx.insert(makeInt(1), r1);
    expectInternal([&] { idx.remove(makeInt(9), RID{2, 4}); }, "index: no entry for rid (2,4)");
    EXPECT_EQ(idx.entryCount(), 1u);
    EXPECT_EQ(idx.keyCount(), 1u);
}

TYPED_TEST(IndexCommon, RemoveExistingKeyMissingRidThrows) {
    TypeParam idx(Type::Integer);
    idx.insert(makeInt(1), r1);
    expectInternal([&] { idx.remove(makeInt(1), r2); }, "index: no entry for rid (0,2)");
    EXPECT_EQ(idx.entryCount(), 1u);
    EXPECT_EQ(idx.keyCount(), 1u);
    EXPECT_EQ(idx.lookup(makeInt(1)), (Rids{r1}));
}

TYPED_TEST(IndexCommon, WrongKeyTypeThrowsEverywhere) {
    TypeParam idx(Type::Integer);
    idx.insert(makeInt(1), r1);
    expectInternal([&] { idx.insert(makeText("x"), r2); },
                   "index: key type mismatch: expected INTEGER, got TEXT");
    expectInternal([&] { idx.remove(makeText("x"), r1); },
                   "index: key type mismatch: expected INTEGER, got TEXT");
    expectInternal([&] { (void)idx.lookup(makeText("x")); },
                   "index: key type mismatch: expected INTEGER, got TEXT");
    expectInternal([&] { idx.insert(makeBool(true), r2); }, "got BOOLEAN");
    expectInternal([&] { idx.insert(makeDouble(1.0), r2); }, "got DOUBLE");
    EXPECT_EQ(idx.entryCount(), 1u);
    EXPECT_EQ(idx.keyCount(), 1u);
}

TYPED_TEST(IndexCommon, LookupMissingKeyIsEmpty) {
    TypeParam idx(Type::Integer);
    idx.insert(makeInt(1), r1);
    EXPECT_TRUE(idx.lookup(makeInt(2)).empty());
    TypeParam empty(Type::Text);
    EXPECT_TRUE(empty.lookup(makeText("a")).empty());
}

TYPED_TEST(IndexCommon, NegativeZeroFindsZero) {
    TypeParam idx(Type::Double);
    idx.insert(makeDouble(0.0), r1);
    EXPECT_EQ(idx.lookup(makeDouble(-0.0)), (Rids{r1}));
    idx.insert(makeDouble(-0.0), r2); // isti ključ
    EXPECT_EQ(idx.keyCount(), 1u);
    EXPECT_EQ(idx.lookup(makeDouble(0.0)), (Rids{r1, r2}));
}

TYPED_TEST(IndexCommon, TextKeysCaseSensitive) {
    TypeParam idx(Type::Text);
    idx.insert(makeText("a"), r1);
    idx.insert(makeText("A"), r2);
    EXPECT_EQ(idx.keyCount(), 2u);
    EXPECT_EQ(idx.lookup(makeText("a")), (Rids{r1}));
    EXPECT_EQ(idx.lookup(makeText("A")), (Rids{r2}));
}

TYPED_TEST(IndexCommon, BooleanKeys) {
    TypeParam idx(Type::Boolean);
    idx.insert(makeBool(true), r1);
    idx.insert(makeBool(false), r2);
    idx.insert(makeBool(true), r3);
    EXPECT_EQ(idx.lookup(makeBool(true)), (Rids{r1, r3}));
    EXPECT_EQ(idx.lookup(makeBool(false)), (Rids{r2}));
}

TYPED_TEST(IndexCommon, ManyKeysRoundTrip) {
    TypeParam idx(Type::Integer);
    for (std::uint32_t i = 0; i < 500; ++i)
        idx.insert(makeInt(i % 50), RID{i / 100, static_cast<std::uint16_t>(i % 100)});
    EXPECT_EQ(idx.keyCount(), 50u);
    EXPECT_EQ(idx.entryCount(), 500u);
    EXPECT_EQ(idx.lookup(makeInt(7)).size(), 10u);
    for (std::uint32_t i = 0; i < 500; ++i)
        idx.remove(makeInt(i % 50), RID{i / 100, static_cast<std::uint16_t>(i % 100)});
    EXPECT_EQ(idx.keyCount(), 0u);
    EXPECT_EQ(idx.entryCount(), 0u);
}

TEST(HashIndex, DoesNotSupportRange) {
    HashIndex idx(Type::Integer);
    EXPECT_FALSE(idx.supportsRange());
    expectInternal([&] { (void)idx.range(makeInt(1), makeInt(2), true, true); },
                   "index: hash index does not support range");
    expectInternal([&] { (void)idx.range(std::nullopt, std::nullopt, true, true); },
                   "index: hash index does not support range");
}

} // namespace
} // namespace lusql

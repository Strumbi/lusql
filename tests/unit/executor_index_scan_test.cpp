// IndexScan (faza 9, K2, korak 9a.3): Eq, Range i Param preko HASH i BTREE indeksa.

#include <gtest/gtest.h>

#include <cmath>
#include <limits>

#include "executor/scan.h"
#include "executor_test_util.h"

using namespace lusql;
using namespace lusql::testutil;
using executor::IndexRange;
using executor::IndexScan;
using executor::OuterRowRef;
using executor::SeqScan;

namespace {

constexpr TableId kT = 1;
const double kNaN = std::numeric_limits<double>::quiet_NaN();

// Tablica t(k INTEGER, s TEXT, d DOUBLE). Indeksi: ix_k, ix_s, ix_d (vrsta ovisi o parametru).
// Redci (r[i]): k = 1,2,2,3,NULL,5,5,5,7,NULL,9,10.
class IdxScan : public ::testing::TestWithParam<IndexKind> {
  protected:
    void SetUp() override {
        st.createTable(kT, {Type::Integer, Type::Text, Type::Double});
        st.createIndex(kT, "ix_k", 0, GetParam());
        st.createIndex(kT, "ix_s", 1, GetParam());
        st.createIndex(kT, "ix_d", 2, GetParam());
        add(makeInt(1), makeText("a"), makeDouble(1.5));
        add(makeInt(2), makeText("b"), makeDouble(2.5));
        add(makeInt(2), makeText("c"), makeDouble(2.5));
        // NaN stoji u retku s NULL ključem k (nikad u rasponu po k), jer NaN != NaN u operator==.
        add(makeInt(3), makeText("d"), makeDouble(4.5));
        add(Value{kNull}, makeText("e"), makeDouble(kNaN));
        add(makeInt(5), makeText("f"), makeDouble(5.5));
        add(makeInt(5), makeText("g"), makeDouble(5.5));
        add(makeInt(5), makeText("h"), makeDouble(7.5));
        add(makeInt(7), Value{kNull}, makeDouble(7.5));
        add(Value{kNull}, makeText("j"), makeDouble(9.5));
        add(makeInt(9), makeText("k"), makeDouble(9.5));
        add(makeInt(10), makeText("l"), makeDouble(10.5));
    }

    void add(Value k, Value s, Value d) { r.push_back(st.insert(kT, {k, s, d})); }

    std::vector<RID> rids(std::initializer_list<std::size_t> idx) const {
        std::vector<RID> out;
        for (std::size_t i : idx) {
            out.push_back(r[i]);
        }
        return out;
    }

    static std::vector<RID> ridsOf(const std::vector<ScanItem>& items) {
        std::vector<RID> out;
        for (const ScanItem& it : items) {
            out.push_back(it.first);
        }
        return out;
    }

    std::vector<ScanItem> run(std::unique_ptr<IndexScan> op) { return drainItems(*op); }

    std::vector<ScanItem> eqK(std::int64_t k) {
        return run(IndexScan::eq(st, kT, "ix_k", makeInt(k)));
    }

    std::vector<ScanItem> rangeK(std::optional<std::int64_t> lo, bool loIncl,
                                 std::optional<std::int64_t> hi, bool hiIncl) {
        IndexRange rg;
        if (lo) {
            rg.lo = makeInt(*lo);
        }
        if (hi) {
            rg.hi = makeInt(*hi);
        }
        rg.loIncl = loIncl;
        rg.hiIncl = hiIncl;
        return run(IndexScan::range(st, kT, "ix_k", std::move(rg)));
    }

    bool isBTree() const { return GetParam() == IndexKind::BTree; }

    InMemoryStorage st;
    std::vector<RID> r;
};

INSTANTIATE_TEST_SUITE_P(Kinds, IdxScan, ::testing::Values(IndexKind::Hash, IndexKind::BTree),
                         [](const ::testing::TestParamInfo<IndexKind>& i) {
                             return i.param == IndexKind::Hash ? "Hash" : "BTree";
                         });

} // namespace

// --- Eq ----------------------------------------------------------------------

TEST_P(IdxScan, EqSingleMatch) {
    const auto items = eqK(1);
    ASSERT_EQ(items.size(), 1U);
    EXPECT_EQ(items[0].first, r[0]);
    EXPECT_EQ(items[0].second[1], makeText("a"));
}

TEST_P(IdxScan, EqMultipleMatchesInRidOrder) {
    EXPECT_EQ(ridsOf(eqK(5)), rids({5, 6, 7}));
    EXPECT_EQ(ridsOf(eqK(2)), rids({1, 2}));
}

TEST_P(IdxScan, EqNoMatch) {
    EXPECT_TRUE(eqK(4).empty());
    EXPECT_TRUE(eqK(-100).empty());
}

TEST_P(IdxScan, EqTextKey) {
    const auto items = run(IndexScan::eq(st, kT, "ix_s", makeText("g")));
    ASSERT_EQ(items.size(), 1U);
    EXPECT_EQ(items[0].first, r[6]);
    EXPECT_TRUE(run(IndexScan::eq(st, kT, "ix_s", makeText("zz"))).empty());
}

TEST_P(IdxScan, EqDoubleKey) {
    EXPECT_EQ(ridsOf(run(IndexScan::eq(st, kT, "ix_d", makeDouble(2.5)))), rids({1, 2}));
    EXPECT_EQ(ridsOf(run(IndexScan::eq(st, kT, "ix_d", makeDouble(7.5)))), rids({7, 8}));
    EXPECT_TRUE(run(IndexScan::eq(st, kT, "ix_d", makeDouble(3.0))).empty());
}

TEST_P(IdxScan, EqNullKeyYieldsNothing) {
    EXPECT_TRUE(run(IndexScan::eq(st, kT, "ix_k", Value{kNull})).empty());
}

TEST_P(IdxScan, EqNaNKeyYieldsNothing) {
    EXPECT_TRUE(run(IndexScan::eq(st, kT, "ix_d", makeDouble(kNaN))).empty());
}

// --- Range -------------------------------------------------------------------

TEST_P(IdxScan, RangeBoundCombinations) {
    if (!isBTree()) {
        GTEST_SKIP() << "range samo za BTREE";
    }
    // k: 1,2,2,3,_,5,5,5,7,_,9,10 -> r0..r11
    EXPECT_EQ(ridsOf(rangeK(2, true, 7, true)), rids({1, 2, 3, 5, 6, 7, 8}));
    EXPECT_EQ(ridsOf(rangeK(2, true, 7, false)), rids({1, 2, 3, 5, 6, 7}));
    EXPECT_EQ(ridsOf(rangeK(2, false, 7, true)), rids({3, 5, 6, 7, 8}));
    EXPECT_EQ(ridsOf(rangeK(2, false, 7, false)), rids({3, 5, 6, 7}));
}

TEST_P(IdxScan, RangeOneSidedBounds) {
    if (!isBTree()) {
        GTEST_SKIP() << "range samo za BTREE";
    }
    EXPECT_EQ(ridsOf(rangeK(7, true, std::nullopt, false)), rids({8, 10, 11}));
    EXPECT_EQ(ridsOf(rangeK(7, false, std::nullopt, false)), rids({10, 11}));
    EXPECT_EQ(ridsOf(rangeK(std::nullopt, false, 3, true)), rids({0, 1, 2, 3}));
    EXPECT_EQ(ridsOf(rangeK(std::nullopt, false, 3, false)), rids({0, 1, 2}));
}

TEST_P(IdxScan, RangeWithoutBoundsReturnsAllNonNullRows) {
    if (!isBTree()) {
        GTEST_SKIP() << "range samo za BTREE";
    }
    const auto items = rangeK(std::nullopt, false, std::nullopt, false);
    EXPECT_EQ(ridsOf(items), rids({0, 1, 2, 3, 5, 6, 7, 8, 10, 11}));
    for (const ScanItem& it : items) {
        EXPECT_FALSE(isNull(it.second[0]));
    }
}

TEST_P(IdxScan, RangeEmptyWhenLoGreaterThanHi) {
    if (!isBTree()) {
        GTEST_SKIP() << "range samo za BTREE";
    }
    EXPECT_TRUE(rangeK(7, true, 2, true).empty());
}

TEST_P(IdxScan, RangeLoEqualsHiNeedsBothInclusive) {
    if (!isBTree()) {
        GTEST_SKIP() << "range samo za BTREE";
    }
    EXPECT_EQ(ridsOf(rangeK(5, true, 5, true)), rids({5, 6, 7}));
    EXPECT_TRUE(rangeK(5, true, 5, false).empty());
    EXPECT_TRUE(rangeK(5, false, 5, true).empty());
    EXPECT_TRUE(rangeK(5, false, 5, false).empty());
}

TEST_P(IdxScan, RangeOnHashThrowsInternalOnOpenNotOnConstruction) {
    if (isBTree()) {
        GTEST_SKIP() << "samo za HASH";
    }
    IndexRange rg;
    rg.lo = makeInt(1);
    rg.loIncl = true;
    std::unique_ptr<IndexScan> op;
    ASSERT_NO_THROW(op = IndexScan::range(st, kT, "ix_k", rg));
    EXPECT_THROW(op->open(), InternalError);
    // Nakon neuspjelog open() operator nije otvoren.
    EXPECT_THROW(op->nextItem(), InternalError);
}

// --- Isto kao SeqScan + Filter (§8) ------------------------------------------

TEST_P(IdxScan, EqMatchesSeqScanFilterIncludingRids) {
    const auto pred = cmp(CmpOp::Eq, col(0, 0), litInt(5));
    EXPECT_EQ(eqK(5), scanWhere(st, kT, *pred));
    const auto pred2 = cmp(CmpOp::Eq, col(0, 0), litInt(2));
    EXPECT_EQ(eqK(2), scanWhere(st, kT, *pred2));
}

TEST_P(IdxScan, RangeMatchesSeqScanFilterIncludingRids) {
    if (!isBTree()) {
        GTEST_SKIP() << "range samo za BTREE";
    }
    const auto pred =
        andE(cmp(CmpOp::Gt, col(0, 0), litInt(2)), cmp(CmpOp::Le, col(0, 0), litInt(9)));
    EXPECT_EQ(rangeK(2, false, 9, true), scanWhere(st, kT, *pred));
    // Redoslijed je RID-ov (kao scan), ne ključa: ključevi 5,5,5 stoje prije 3 samo ako je RID
    // manji.
    const auto all = cmp(CmpOp::Ge, col(0, 0), litInt(-1000));
    EXPECT_EQ(rangeK(std::nullopt, false, std::nullopt, false), scanWhere(st, kT, *all));
}

TEST_P(IdxScan, StillMatchesScanAfterDeleteFromMiddle) {
    st.remove(kT, r[6]);
    st.remove(kT, r[1]);
    const auto pred = cmp(CmpOp::Eq, col(0, 0), litInt(5));
    EXPECT_EQ(eqK(5), scanWhere(st, kT, *pred));
    EXPECT_EQ(ridsOf(eqK(5)), rids({5, 7}));
    EXPECT_EQ(ridsOf(eqK(2)), rids({2}));
    if (isBTree()) {
        const auto all = cmp(CmpOp::Ge, col(0, 0), litInt(-1000));
        EXPECT_EQ(rangeK(std::nullopt, false, std::nullopt, false), scanWhere(st, kT, *all));
    }
}

TEST_P(IdxScan, StillMatchesScanAfterUpdateThatGrowsText) {
    // Dulji TEXT može premjestiti red unutar storagea; RID mora ostati isti, a indeks točan.
    const std::string big(5000, 'x');
    st.update(kT, r[5], {makeInt(5), makeText(big), makeDouble(5.5)});
    st.update(kT, r[0], {makeInt(1), makeText(big), makeDouble(1.5)});
    const auto pred = cmp(CmpOp::Eq, col(0, 0), litInt(5));
    EXPECT_EQ(eqK(5), scanWhere(st, kT, *pred));
    EXPECT_EQ(ridsOf(eqK(5)), rids({5, 6, 7}));
    EXPECT_EQ(eqK(5).front().second[1], makeText(big));
    const auto pred1 = cmp(CmpOp::Eq, col(0, 0), litInt(1));
    EXPECT_EQ(eqK(1), scanWhere(st, kT, *pred1));
    // Tekstualni indeks vidi novu vrijednost, ne staru.
    EXPECT_TRUE(run(IndexScan::eq(st, kT, "ix_s", makeText("f"))).empty());
    EXPECT_EQ(ridsOf(run(IndexScan::eq(st, kT, "ix_s", makeText(big)))), rids({0, 5}));
}

// --- Vidljivost promjena ---------------------------------------------------------

TEST_P(IdxScan, DeletedRidIsNeverReturned) {
    st.remove(kT, r[0]);
    EXPECT_TRUE(eqK(1).empty());
    st.remove(kT, r[7]);
    EXPECT_EQ(ridsOf(eqK(5)), rids({5, 6}));
}

TEST_P(IdxScan, UpdateKeyToNullRemovesRowFromIndex) {
    st.update(kT, r[8], {Value{kNull}, makeText("x"), makeDouble(7.5)});
    EXPECT_TRUE(eqK(7).empty());
    if (isBTree()) {
        for (const ScanItem& it : rangeK(std::nullopt, false, std::nullopt, false)) {
            EXPECT_NE(it.first, r[8]);
        }
    }
}

TEST_P(IdxScan, UpdateKeyToOtherValueMovesRow) {
    st.update(kT, r[0], {makeInt(42), makeText("a"), makeDouble(1.5)});
    EXPECT_TRUE(eqK(1).empty());
    const auto items = eqK(42);
    ASSERT_EQ(items.size(), 1U);
    EXPECT_EQ(items[0].first, r[0]);
    EXPECT_EQ(items[0].second[0], makeInt(42));
}

TEST_P(IdxScan, UpdateKeyFromNullToValueAppearsInIndex) {
    st.update(kT, r[4], {makeInt(5), makeText("e"), Value{kNull}});
    EXPECT_EQ(ridsOf(eqK(5)), rids({4, 5, 6, 7}));
}

TEST_P(IdxScan, NullKeyRowsNeverAppearInUnboundedRange) {
    if (!isBTree()) {
        GTEST_SKIP() << "range samo za BTREE";
    }
    for (const ScanItem& it : rangeK(std::nullopt, false, std::nullopt, false)) {
        EXPECT_NE(it.first, r[4]);
        EXPECT_NE(it.first, r[9]);
    }
}

// --- Param -------------------------------------------------------------------

TEST_P(IdxScan, ParamKeyWithMatches) {
    OuterRowRef ref;
    auto op = IndexScan::param(st, kT, "ix_k", ref, 1);
    const Row outer = {makeText("ignored"), makeInt(5)};
    ref.row = &outer;
    EXPECT_EQ(ridsOf(drainItems(*op)), rids({5, 6, 7}));
}

TEST_P(IdxScan, ParamKeyWithoutMatchesOrNullOrNaN) {
    OuterRowRef ref;
    auto op = IndexScan::param(st, kT, "ix_k", ref, 0);
    const Row none = {makeInt(4)};
    ref.row = &none;
    EXPECT_TRUE(drainItems(*op).empty());
    const Row nul = {Value{kNull}};
    ref.row = &nul;
    EXPECT_TRUE(drainItems(*op).empty());

    OuterRowRef dref;
    auto dop = IndexScan::param(st, kT, "ix_d", dref, 0);
    const Row nan = {makeDouble(kNaN)};
    dref.row = &nan;
    EXPECT_TRUE(drainItems(*dop).empty());
    const Row ok = {makeDouble(5.5)};
    dref.row = &ok;
    EXPECT_EQ(ridsOf(drainItems(*dop)), rids({5, 6}));
}

TEST_P(IdxScan, ParamNullOuterRowThrowsOnOpenNotOnConstruction) {
    OuterRowRef ref;
    std::unique_ptr<IndexScan> op;
    ASSERT_NO_THROW(op = IndexScan::param(st, kT, "ix_k", ref, 0));
    EXPECT_THROW(op->open(), InternalError);
    EXPECT_THROW(op->nextItem(), InternalError);
}

TEST_P(IdxScan, ParamPositionOutOfRangeThrows) {
    OuterRowRef ref;
    const Row outer = {makeInt(5), makeInt(6)};
    ref.row = &outer;
    auto op = IndexScan::param(st, kT, "ix_k", ref, 2);
    EXPECT_THROW(op->open(), InternalError);
    auto op2 = IndexScan::param(st, kT, "ix_k", ref, 100);
    EXPECT_THROW(op2->open(), InternalError);
}

TEST_P(IdxScan, ParamReopenReadsNewOuterRow) {
    OuterRowRef ref;
    auto op = IndexScan::param(st, kT, "ix_k", ref, 0);
    const Row a = {makeInt(5)};
    const Row b = {makeInt(2)};
    ref.row = &a;
    EXPECT_EQ(ridsOf(drainItems(*op)), rids({5, 6, 7}));
    ref.row = &b;
    EXPECT_EQ(ridsOf(drainItems(*op)), rids({1, 2}));
    ref.row = &a;
    EXPECT_EQ(ridsOf(drainItems(*op)), rids({5, 6, 7}));
}

TEST_P(IdxScan, ParamKeyReadAtOpenNotAtNext) {
    OuterRowRef ref;
    auto op = IndexScan::param(st, kT, "ix_k", ref, 0);
    Row a = {makeInt(5)};
    ref.row = &a;
    op->open();
    ref.row = nullptr; // nakon open() ključ se više ne čita
    EXPECT_EQ(op->nextItem()->first, r[5]);
    EXPECT_EQ(op->nextItem()->first, r[6]);
    EXPECT_EQ(op->nextItem()->first, r[7]);
    EXPECT_FALSE(op->nextItem().has_value());
    op->close();
}

// --- Ugovor operatora ----------------------------------------------------------

TEST_P(IdxScan, NextBeforeOpenAndAfterCloseThrows) {
    auto op = IndexScan::eq(st, kT, "ix_k", makeInt(5));
    EXPECT_THROW(op->next(), InternalError);
    EXPECT_THROW(op->nextItem(), InternalError);
    op->open();
    EXPECT_TRUE(op->next().has_value());
    op->close();
    EXPECT_THROW(op->next(), InternalError);
    EXPECT_THROW(op->nextItem(), InternalError);
}

TEST_P(IdxScan, DoubleCloseDoesNotThrow) {
    auto op = IndexScan::eq(st, kT, "ix_k", makeInt(5));
    EXPECT_NO_THROW(op->close()); // bez open
    op->open();
    EXPECT_NO_THROW(op->close());
    EXPECT_NO_THROW(op->close());
}

TEST_P(IdxScan, StaysAtEndAfterExhaustion) {
    auto op = IndexScan::eq(st, kT, "ix_k", makeInt(1));
    op->open();
    EXPECT_TRUE(op->nextItem().has_value());
    EXPECT_FALSE(op->nextItem().has_value());
    EXPECT_FALSE(op->nextItem().has_value());
    EXPECT_FALSE(op->next().has_value());
    op->close();
}

TEST_P(IdxScan, DoubleOpenWithoutCloseRestarts) {
    auto op = IndexScan::eq(st, kT, "ix_k", makeInt(5));
    op->open();
    EXPECT_EQ(op->nextItem()->first, r[5]);
    EXPECT_EQ(op->nextItem()->first, r[6]);
    op->open();
    EXPECT_EQ(op->nextItem()->first, r[5]);
    EXPECT_EQ(op->nextItem()->first, r[6]);
    EXPECT_EQ(op->nextItem()->first, r[7]);
    EXPECT_FALSE(op->nextItem().has_value());
    op->close();
}

TEST_P(IdxScan, ReopenAfterCloseGivesSameResult) {
    auto op = IndexScan::eq(st, kT, "ix_k", makeInt(5));
    const auto first = drainItems(*op);
    EXPECT_EQ(first.size(), 3U);
    EXPECT_EQ(drainItems(*op), first);
}

TEST_P(IdxScan, NextReturnsRowOnlyNextItemReturnsRidAndRow) {
    auto op = IndexScan::eq(st, kT, "ix_k", makeInt(1));
    op->open();
    const std::optional<Row> row = op->next();
    ASSERT_TRUE(row.has_value());
    EXPECT_EQ(*row, st.get(kT, r[0]));
    op->close();

    op->open();
    const std::optional<ScanItem> item = op->nextItem();
    ASSERT_TRUE(item.has_value());
    EXPECT_EQ(item->first, r[0]);
    EXPECT_EQ(item->second, *row);
    op->close();
}

TEST_P(IdxScan, ReopenSeesChangesMadeBetweenOpens) {
    auto op = IndexScan::eq(st, kT, "ix_k", makeInt(5));
    EXPECT_EQ(drainItems(*op).size(), 3U);
    st.remove(kT, r[5]);
    EXPECT_EQ(ridsOf(drainItems(*op)), rids({6, 7}));
}

// --- Nepostojeći indeks/tablica, dropIndex nakon open ------------------------

TEST_P(IdxScan, MissingIndexThrowsOnOpenNotOnConstruction) {
    std::unique_ptr<IndexScan> op;
    ASSERT_NO_THROW(op = IndexScan::eq(st, kT, "nema_ga", makeInt(1)));
    EXPECT_THROW(op->open(), InternalError);
    EXPECT_THROW(op->nextItem(), InternalError);
}

TEST_P(IdxScan, MissingTableThrowsOnOpenNotOnConstruction) {
    std::unique_ptr<IndexScan> op;
    ASSERT_NO_THROW(op = IndexScan::eq(st, 99, "ix_k", makeInt(1)));
    EXPECT_THROW(op->open(), InternalError);
}

TEST_P(IdxScan, DropIndexAfterOpenStillIterates) {
    auto op = IndexScan::eq(st, kT, "ix_k", makeInt(5));
    op->open();
    st.dropIndex(kT, "ix_k");
    EXPECT_EQ(op->nextItem()->first, r[5]);
    EXPECT_EQ(op->nextItem()->first, r[6]);
    EXPECT_EQ(op->nextItem()->first, r[7]);
    EXPECT_FALSE(op->nextItem().has_value());
    op->close();
    EXPECT_THROW(op->open(), InternalError); // indeks više ne postoji
}

// --- Indeks izgrađen nad postojećim podacima -----------------------------------

TEST(IndexScanBackfill, IndexCreatedAfterInsertsReturnsSameRowsAsScan) {
    InMemoryStorage st;
    st.createTable(kT, {Type::Integer, Type::Text, Type::Double});
    for (std::int64_t i = 0; i < 30; ++i) {
        st.insert(kT, {i % 4 == 0 ? Value{kNull} : makeInt(i % 5), makeText("t"), makeDouble(0.0)});
    }
    st.createIndex(kT, "late", 0, IndexKind::BTree);
    for (std::int64_t k = 0; k < 5; ++k) {
        auto op = IndexScan::eq(st, kT, "late", makeInt(k));
        const auto pred = cmp(CmpOp::Eq, col(0, 0), litInt(k));
        EXPECT_EQ(drainItems(*op), scanWhere(st, kT, *pred)) << "k=" << k;
    }
}

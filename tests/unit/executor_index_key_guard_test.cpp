// Zaštita od NULL/NaN ključeva u IndexScanu (sva tri načina: eq, range, param) i
// common::isIndexableKey (korak 9b.1, regresijska provjera nakon uklanjanja isUnmatchableKey).
//
// NULL i NaN nikad nisu u indeksu i nikad se ne spajaju: upit preko indeksa mora vratiti prazan
// rezultat, a ne pasti ni vratiti retke. Svaki slučaj se uspoređuje i s referentnim scanom.

#include <gtest/gtest.h>

#include <cmath>
#include <functional>
#include <limits>

#include "common/compare.h"
#include "executor/scan.h"
#include "executor_test_util.h"

using namespace lusql;
using namespace lusql::testutil;
using executor::IndexRange;
using executor::IndexScan;
using executor::OuterRowRef;

namespace {

constexpr TableId kT = 1;
const double kNaN = std::numeric_limits<double>::quiet_NaN();

// t(k INTEGER, d DOUBLE) s indeksima ix_k i ix_d; retci s NULL i NaN postoje u tablici (NULL nije u
// indeksu), da bi "prazan rezultat" imao smisla.
class KeyGuard : public ::testing::TestWithParam<IndexKind> {
  protected:
    void SetUp() override {
        st.createTable(kT, {Type::Integer, Type::Double});
        st.createIndex(kT, "ix_k", 0, GetParam());
        st.createIndex(kT, "ix_d", 1, GetParam());
        st.insert(kT, {makeInt(1), makeDouble(1.5)});
        st.insert(kT, {makeInt(2), makeDouble(2.5)});
        st.insert(kT, {Value{kNull}, makeDouble(kNaN)});
        st.insert(kT, {makeInt(3), Value{kNull}});
        st.insert(kT, {makeInt(4), makeDouble(4.5)});
    }

    std::size_t count(std::unique_ptr<IndexScan> op) { return drainItems(*op).size(); }

    InMemoryStorage st;
};

// Range zahtijeva BTREE (nad HASH-om open() baca internal; to pokriva executor_index_scan_test).
class KeyGuardRange : public KeyGuard {};

INSTANTIATE_TEST_SUITE_P(BTreeOnly, KeyGuardRange, ::testing::Values(IndexKind::BTree));

INSTANTIATE_TEST_SUITE_P(Kinds, KeyGuard, ::testing::Values(IndexKind::Hash, IndexKind::BTree),
                         [](const ::testing::TestParamInfo<IndexKind>& i) {
                             return i.param == IndexKind::Hash ? "Hash" : "BTree";
                         });

} // namespace

// --- eq ----------------------------------------------------------------------

TEST_P(KeyGuard, EqNullKeyIsEmpty) {
    EXPECT_EQ(count(IndexScan::eq(st, kT, "ix_k", Value{kNull})), 0U);
    EXPECT_EQ(count(IndexScan::eq(st, kT, "ix_d", Value{kNull})), 0U);
}

TEST_P(KeyGuard, EqNaNKeyIsEmpty) {
    EXPECT_EQ(count(IndexScan::eq(st, kT, "ix_d", makeDouble(kNaN))), 0U);
}

TEST_P(KeyGuard, EqControlValidKeyStillFinds) {
    EXPECT_EQ(count(IndexScan::eq(st, kT, "ix_k", makeInt(2))), 1U);
    EXPECT_EQ(count(IndexScan::eq(st, kT, "ix_d", makeDouble(4.5))), 1U);
}

// --- range -------------------------------------------------------------------

TEST_P(KeyGuardRange, NullBoundIsEmpty) {
    for (bool incl : {false, true}) {
        IndexRange loNull;
        loNull.lo = Value{kNull};
        loNull.loIncl = incl;
        EXPECT_EQ(count(IndexScan::range(st, kT, "ix_k", loNull)), 0U) << "lo NULL incl=" << incl;

        IndexRange hiNull;
        hiNull.hi = Value{kNull};
        hiNull.hiIncl = incl;
        EXPECT_EQ(count(IndexScan::range(st, kT, "ix_k", hiNull)), 0U) << "hi NULL incl=" << incl;
    }
}

TEST_P(KeyGuardRange, NullBoundWithValidOtherBoundIsEmpty) {
    IndexRange r;
    r.lo = makeInt(1);
    r.hi = Value{kNull};
    r.loIncl = r.hiIncl = true;
    EXPECT_EQ(count(IndexScan::range(st, kT, "ix_k", r)), 0U);

    IndexRange r2;
    r2.lo = Value{kNull};
    r2.hi = makeInt(4);
    r2.loIncl = r2.hiIncl = true;
    EXPECT_EQ(count(IndexScan::range(st, kT, "ix_k", r2)), 0U);
}

TEST_P(KeyGuardRange, NaNBoundIsEmpty) {
    for (bool incl : {false, true}) {
        IndexRange loNaN;
        loNaN.lo = makeDouble(kNaN);
        loNaN.loIncl = incl;
        EXPECT_EQ(count(IndexScan::range(st, kT, "ix_d", loNaN)), 0U) << "lo NaN incl=" << incl;

        IndexRange hiNaN;
        hiNaN.hi = makeDouble(kNaN);
        hiNaN.hiIncl = incl;
        EXPECT_EQ(count(IndexScan::range(st, kT, "ix_d", hiNaN)), 0U) << "hi NaN incl=" << incl;

        IndexRange mixed;
        mixed.lo = makeDouble(1.0);
        mixed.hi = makeDouble(kNaN);
        mixed.loIncl = mixed.hiIncl = incl;
        EXPECT_EQ(count(IndexScan::range(st, kT, "ix_d", mixed)), 0U) << "lo ok, hi NaN";
    }
}

TEST_P(KeyGuardRange, ControlValidBoundsStillFind) {
    IndexRange r;
    r.lo = makeInt(2);
    r.loIncl = true;
    EXPECT_EQ(count(IndexScan::range(st, kT, "ix_k", r)), 3U); // 2, 3, 4
}

// --- param -------------------------------------------------------------------

TEST_P(KeyGuard, ParamNullAndNaNOuterKeyIsEmptyOnEveryOpen) {
    OuterRowRef kref;
    auto kop = IndexScan::param(st, kT, "ix_k", kref, 1);
    const Row nul = {makeInt(0), Value{kNull}};
    kref.row = &nul;
    EXPECT_TRUE(drainItems(*kop).empty());
    const Row ok = {makeInt(0), makeInt(2)};
    kref.row = &ok;
    EXPECT_EQ(drainItems(*kop).size(), 1U); // isti operator, ponovno otvoren
    kref.row = &nul;
    EXPECT_TRUE(drainItems(*kop).empty());

    OuterRowRef dref;
    auto dop = IndexScan::param(st, kT, "ix_d", dref, 0);
    const Row nan = {makeDouble(kNaN)};
    dref.row = &nan;
    EXPECT_TRUE(drainItems(*dop).empty());
    const Row dnul = {Value{kNull}};
    dref.row = &dnul;
    EXPECT_TRUE(drainItems(*dop).empty());
}

// --- ključ krivog tipa kroz operator (rupa iz koraka K2) --------------------------
// Planer nikad ne šalje ključ krivog tipa (binder odbija INTEGER = TEXT, a planer provjerava tip
// literala), pa je ovo obrana u dubini. Stvarno ponašanje, jednako za HASH i BTREE: factory ne
// baca, a open() baca internal "index: key type mismatch: expected X, got Y". Ključ krivog tipa
// se NE pretvara tiho u prazan rezultat (INTEGER 1 nije jednak DOUBLE 1.0 ni TEXT '1').

namespace {

void expectKeyTypeMismatch(const std::function<void()>& open) {
    try {
        open();
        ADD_FAILURE() << "očekivan internal error: key type mismatch";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
        EXPECT_NE(std::string(e.what()).find("key type mismatch"), std::string::npos) << e.what();
    }
}

} // namespace

TEST_P(KeyGuard, EqKeyOfWrongTypeThrowsInternalAtOpenNotAtConstruction) {
    for (const Value& k : {makeText("1"), makeBool(true), makeDouble(1.0)}) {
        std::unique_ptr<IndexScan> op;
        ASSERT_NO_THROW(op = IndexScan::eq(st, kT, "ix_k", k)) << toSqlLiteral(k);
        expectKeyTypeMismatch([&] { op->open(); });
    }
    // Obrnuto: INTEGER ključ nad DOUBLE indeksom.
    std::unique_ptr<IndexScan> d;
    ASSERT_NO_THROW(d = IndexScan::eq(st, kT, "ix_d", makeInt(1)));
    expectKeyTypeMismatch([&] { d->open(); });
}

TEST_P(KeyGuard, EqKeyOfWrongTypeThrowsEvenWhenNoRowCouldMatch) {
    // Nepostojeća vrijednost pravog tipa je prazan rezultat; kriva vrsta je greška, ne prazno.
    EXPECT_EQ(count(IndexScan::eq(st, kT, "ix_k", makeInt(999))), 0U);
    auto op = IndexScan::eq(st, kT, "ix_k", makeText("999"));
    expectKeyTypeMismatch([&] { op->open(); });
}

TEST_P(KeyGuard, ParamOuterValueOfWrongTypeThrowsInternalAtOpen) {
    OuterRowRef ref;
    auto op = IndexScan::param(st, kT, "ix_k", ref, 0);
    const Row bad = {makeText("2")};
    ref.row = &bad;
    expectKeyTypeMismatch([&] { op->open(); });
    // Nakon greške isti operator se i dalje može otvoriti ispravnim ključem.
    const Row ok = {makeInt(2)};
    ref.row = &ok;
    EXPECT_EQ(drainItems(*op).size(), 1U);
}

TEST_P(KeyGuardRange, RangeBoundOfWrongTypeThrowsInternalAtOpen) {
    IndexRange lo;
    lo.lo = makeText("1");
    auto a = IndexScan::range(st, kT, "ix_k", lo);
    expectKeyTypeMismatch([&] { a->open(); });
    IndexRange hi;
    hi.hi = makeDouble(3.0);
    auto b = IndexScan::range(st, kT, "ix_k", hi);
    expectKeyTypeMismatch([&] { b->open(); });
}

// --- isIndexableKey (B8) -----------------------------------------------------

TEST(IsIndexableKey, NullAndNaNAreNotIndexable) {
    EXPECT_FALSE(isIndexableKey(Value{kNull}));
    EXPECT_FALSE(isIndexableKey(makeDouble(kNaN)));
    EXPECT_FALSE(isIndexableKey(makeDouble(-kNaN)));
    EXPECT_FALSE(isIndexableKey(makeDouble(std::numeric_limits<double>::signaling_NaN())));
}

TEST(IsIndexableKey, FalsyButRealValuesAreIndexable) {
    EXPECT_TRUE(isIndexableKey(makeInt(0)));
    EXPECT_TRUE(isIndexableKey(makeText("")));
    EXPECT_TRUE(isIndexableKey(makeBool(false)));
    EXPECT_TRUE(isIndexableKey(makeBool(true)));
    EXPECT_TRUE(isIndexableKey(makeDouble(-0.0)));
    EXPECT_TRUE(isIndexableKey(makeDouble(0.0)));
}

TEST(IsIndexableKey, OrdinaryAndExtremeValuesAreIndexable) {
    EXPECT_TRUE(isIndexableKey(makeInt(-1)));
    EXPECT_TRUE(isIndexableKey(makeInt(std::numeric_limits<std::int64_t>::min())));
    EXPECT_TRUE(isIndexableKey(makeText("Ada")));
    EXPECT_TRUE(isIndexableKey(makeDouble(std::numeric_limits<double>::infinity())));
    EXPECT_TRUE(isIndexableKey(makeDouble(-std::numeric_limits<double>::infinity())));
}

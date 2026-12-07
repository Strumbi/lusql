// Evaluator bound izraza (faza 9, korak 9a.7): trostruka logika, pozicije, kratki spoj.

#include <gtest/gtest.h>

#include <array>

#include "common/tri.h"
#include "executor/eval.h"
#include "executor_test_util.h"

using namespace lusql;
using namespace lusql::testutil;
using executor::evalConjunction;
using executor::evalPredicate;
using executor::evalValue;

namespace {

const Row kRow = {makeInt(10), makeText("ana"), Value{kNull}};

Tri pred(const bound::BoundExpr& e, const Row& r = kRow) {
    return evalPredicate(e, r, layout1());
}

constexpr std::array<Tri, 3> kAll = {Tri::False, Tri::True, Tri::Unknown};

} // namespace

TEST(ExecutorEval, NullEqualsNullIsUnknown) {
    EXPECT_EQ(pred(*cmp(CmpOp::Eq, litNull(), litNull())), Tri::Unknown);
}

TEST(ExecutorEval, ColumnEqualsNullIsUnknown) {
    EXPECT_EQ(pred(*cmp(CmpOp::Eq, col(0, 0), litNull())), Tri::Unknown);
    // NULL stupac (age) uspoređen s brojem
    EXPECT_EQ(pred(*cmp(CmpOp::Eq, col(0, 2), litInt(1))), Tri::Unknown);
}

TEST(ExecutorEval, NullNotEqualOneIsUnknown) {
    EXPECT_EQ(pred(*cmp(CmpOp::Ne, litNull(), litInt(1))), Tri::Unknown);
    EXPECT_EQ(pred(*cmp(CmpOp::Ne, col(0, 2), litInt(30))), Tri::Unknown);
}

TEST(ExecutorEval, CompareOnColumnsGivesTrueAndFalse) {
    EXPECT_EQ(pred(*cmp(CmpOp::Gt, col(0, 0), litInt(5))), Tri::True);
    EXPECT_EQ(pred(*cmp(CmpOp::Lt, col(0, 0), litInt(5))), Tri::False);
    EXPECT_EQ(pred(*cmp(CmpOp::Eq, col(0, 1, Type::Text), lit(makeText("ana")))), Tri::True);
}

TEST(ExecutorEval, EvalValueOfPredicateMapsTriToBoolOrNull) {
    const Row r = {makeInt(1)};
    const auto l = layout1();
    EXPECT_EQ(evalValue(*cmp(CmpOp::Eq, col(0, 0), litInt(1)), r, l), makeBool(true));
    EXPECT_EQ(evalValue(*cmp(CmpOp::Eq, col(0, 0), litInt(2)), r, l), makeBool(false));
    EXPECT_TRUE(isNull(evalValue(*cmp(CmpOp::Eq, col(0, 0), litNull()), r, l)));
}

TEST(ExecutorEval, EvalValueOfLiteralAndColumn) {
    EXPECT_EQ(evalValue(*litInt(7), kRow, layout1()), makeInt(7));
    EXPECT_EQ(evalValue(*col(0, 1, Type::Text), kRow, layout1()), makeText("ana"));
    EXPECT_TRUE(isNull(evalValue(*col(0, 2), kRow, layout1())));
}

TEST(ExecutorEval, AndFullTruthTable) {
    for (Tri a : kAll) {
        for (Tri b : kAll) {
            EXPECT_EQ(pred(*andE(triConst(a), triConst(b))), triAnd(a, b))
                << static_cast<int>(a) << " AND " << static_cast<int>(b);
        }
    }
    // Ručno napisane očekivane vrijednosti (ne oslanja se samo na triAnd).
    EXPECT_EQ(pred(*andE(triConst(Tri::True), triConst(Tri::Unknown))), Tri::Unknown);
    EXPECT_EQ(pred(*andE(triConst(Tri::Unknown), triConst(Tri::False))), Tri::False);
    EXPECT_EQ(pred(*andE(triConst(Tri::True), triConst(Tri::True))), Tri::True);
    EXPECT_EQ(pred(*andE(triConst(Tri::Unknown), triConst(Tri::Unknown))), Tri::Unknown);
}

TEST(ExecutorEval, OrFullTruthTable) {
    for (Tri a : kAll) {
        for (Tri b : kAll) {
            EXPECT_EQ(pred(*orE(triConst(a), triConst(b))), triOr(a, b))
                << static_cast<int>(a) << " OR " << static_cast<int>(b);
        }
    }
    EXPECT_EQ(pred(*orE(triConst(Tri::False), triConst(Tri::Unknown))), Tri::Unknown);
    EXPECT_EQ(pred(*orE(triConst(Tri::Unknown), triConst(Tri::True))), Tri::True);
    EXPECT_EQ(pred(*orE(triConst(Tri::False), triConst(Tri::False))), Tri::False);
    EXPECT_EQ(pred(*orE(triConst(Tri::Unknown), triConst(Tri::Unknown))), Tri::Unknown);
}

TEST(ExecutorEval, NotTable) {
    EXPECT_EQ(pred(*notE(triConst(Tri::True))), Tri::False);
    EXPECT_EQ(pred(*notE(triConst(Tri::False))), Tri::True);
    EXPECT_EQ(pred(*notE(triConst(Tri::Unknown))), Tri::Unknown);
}

TEST(ExecutorEval, BetweenBasic) {
    EXPECT_EQ(pred(*betweenE(litInt(5), litInt(1), litInt(10))), Tri::True);
    EXPECT_EQ(pred(*betweenE(litInt(5), litInt(1), litInt(5))), Tri::True); // granice uključive
    EXPECT_EQ(pred(*betweenE(litInt(5), litInt(6), litInt(10))), Tri::False);
    EXPECT_EQ(pred(*betweenE(litInt(5), litInt(1), litInt(4), true)), Tri::True);
}

TEST(ExecutorEval, BetweenNullBoundIsUnknownUnlessOtherBoundFails) {
    EXPECT_EQ(pred(*betweenE(litInt(5), litInt(1), litNull())), Tri::Unknown);
    EXPECT_EQ(pred(*betweenE(litInt(5), litNull(), litInt(10))), Tri::Unknown);
    // 5 >= 6 je False, pa je cijeli AND False čak i uz NULL gornju granicu
    EXPECT_EQ(pred(*betweenE(litInt(5), litInt(6), litNull())), Tri::False);
    // 5 <= 4 je False
    EXPECT_EQ(pred(*betweenE(litInt(5), litNull(), litInt(4))), Tri::False);
    EXPECT_EQ(pred(*betweenE(litNull(), litInt(1), litInt(10))), Tri::Unknown);
}

TEST(ExecutorEval, NotBetweenOfUnknownIsUnknown) {
    EXPECT_EQ(pred(*betweenE(litInt(5), litInt(1), litNull(), true)), Tri::Unknown);
    EXPECT_EQ(pred(*betweenE(litNull(), litInt(1), litInt(10), true)), Tri::Unknown);
    // NOT BETWEEN od False je True
    EXPECT_EQ(pred(*betweenE(litInt(5), litInt(6), litNull(), true)), Tri::True);
}

TEST(ExecutorEval, IsNullNeverUnknown) {
    EXPECT_EQ(pred(*isNullE(litNull())), Tri::True);
    EXPECT_EQ(pred(*isNullE(litNull(), true)), Tri::False);
    EXPECT_EQ(pred(*isNullE(litInt(1))), Tri::False);
    EXPECT_EQ(pred(*isNullE(litInt(1), true)), Tri::True);
    EXPECT_EQ(pred(*isNullE(col(0, 2))), Tri::True);
    EXPECT_EQ(pred(*isNullE(col(0, 2), true)), Tri::False);
    // Operand je sam Unknown predikat (NULL = NULL): IS NULL i dalje nije Unknown
    EXPECT_EQ(pred(*isNullE(cmp(CmpOp::Eq, litNull(), litNull()))), Tri::True);
    EXPECT_EQ(pred(*isNullE(cmp(CmpOp::Eq, litNull(), litNull()), true)), Tri::False);
}

TEST(ExecutorEval, BooleanColumnAndLiteralAsPredicate) {
    const Row r = {makeBool(true), makeBool(false), Value{kNull}};
    EXPECT_EQ(pred(*col(0, 0, Type::Boolean), r), Tri::True);
    EXPECT_EQ(pred(*col(0, 1, Type::Boolean), r), Tri::False);
    EXPECT_EQ(pred(*col(0, 2, Type::Boolean), r), Tri::Unknown);
    EXPECT_EQ(pred(*litBool(true)), Tri::True);
    EXPECT_EQ(pred(*litNull()), Tri::Unknown);
}

TEST(ExecutorEval, IntegerLiteralAsPredicateIsInternal) {
    EXPECT_THROW(pred(*litInt(1)), InternalError);
    EXPECT_THROW(pred(*col(0, 0)), InternalError); // INTEGER stupac kao predikat
}

TEST(ExecutorEval, AbsentSlotThrows) {
    const auto l = planner::SlotLayout::single(2, 0); // slot 1 je kAbsent
    EXPECT_THROW(evalValue(*col(1, 0), kRow, l), InternalError);
}

TEST(ExecutorEval, SlotBeyondOffsetVectorThrows) {
    EXPECT_THROW(evalValue(*col(5, 0), kRow, layout1()), InternalError);
}

TEST(ExecutorEval, PositionBeyondRowThrows) {
    const Row shortRow = {makeInt(1)};
    EXPECT_THROW(evalValue(*col(0, 1), shortRow, layout1()), InternalError);
    EXPECT_THROW(evalValue(*col(0, 0), Row{}, layout1()), InternalError);
}

TEST(ExecutorEval, SlotOffsetIsHonored) {
    planner::SlotLayout l;
    l.offset = {3, 0};
    const Row r = {makeInt(0), makeInt(1), makeInt(2), makeInt(30), makeInt(40)};
    // slot 0, stupac 1 -> pozicija 3 + 1 = 4
    EXPECT_EQ(evalValue(*col(0, 1), r, l), makeInt(40));
    EXPECT_EQ(evalValue(*col(0, 0), r, l), makeInt(30));
    // slot 1 ima pomak 0
    EXPECT_EQ(evalValue(*col(1, 2), r, l), makeInt(2));
}

TEST(ExecutorEval, ConjunctionEmptyIsTrue) {
    const std::vector<const bound::BoundExpr*> none;
    EXPECT_EQ(evalConjunction(none, kRow, layout1()), Tri::True);
}

TEST(ExecutorEval, ConjunctionCombinesWithAnd) {
    auto t = triConst(Tri::True);
    auto u = triConst(Tri::Unknown);
    auto f = triConst(Tri::False);
    EXPECT_EQ(
        evalConjunction(std::vector<const bound::BoundExpr*>{t.get(), t.get()}, kRow, layout1()),
        Tri::True);
    EXPECT_EQ(
        evalConjunction(std::vector<const bound::BoundExpr*>{t.get(), u.get()}, kRow, layout1()),
        Tri::Unknown);
    EXPECT_EQ(
        evalConjunction(std::vector<const bound::BoundExpr*>{u.get(), f.get()}, kRow, layout1()),
        Tri::False);
}

TEST(ExecutorEval, ConjunctionNullConjunctThrows) {
    const std::vector<const bound::BoundExpr*> cs = {nullptr};
    EXPECT_THROW(evalConjunction(cs, kRow, layout1()), InternalError);
}

TEST(ExecutorEval, ShortCircuitAndSkipsInvalidRightOperand) {
    // Stupac izvan layouta bi bacio InternalError da se evaluira.
    auto bad = [] { return cmp(CmpOp::Eq, col(7, 0), litInt(1)); };
    EXPECT_EQ(pred(*andE(litBool(false), bad())), Tri::False);
    EXPECT_THROW(pred(*andE(litBool(true), bad())), InternalError);
    // Kontrola: bez kratkog spoja (Unknown na lijevoj strani) desna strana se evaluira.
    EXPECT_THROW(pred(*andE(litNull(), bad())), InternalError);
}

TEST(ExecutorEval, ShortCircuitOrSkipsInvalidRightOperand) {
    auto bad = [] { return cmp(CmpOp::Eq, col(7, 0), litInt(1)); };
    EXPECT_EQ(pred(*orE(litBool(true), bad())), Tri::True);
    EXPECT_THROW(pred(*orE(litBool(false), bad())), InternalError);
    EXPECT_THROW(pred(*orE(litNull(), bad())), InternalError);
}

TEST(ExecutorEval, ConjunctionStopsAtFirstFalse) {
    auto f = triConst(Tri::False);
    auto bad = cmp(CmpOp::Eq, col(7, 0), litInt(1));
    EXPECT_EQ(
        evalConjunction(std::vector<const bound::BoundExpr*>{f.get(), bad.get()}, kRow, layout1()),
        Tri::False);
}

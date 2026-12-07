// Operatori executora (faza 9, K1): SeqScan, Filter, Project.

#include <gtest/gtest.h>

#include "executor/operators.h"
#include "executor/scan.h"
#include "executor_test_util.h"

using namespace lusql;
using namespace lusql::testutil;
using executor::Filter;
using executor::OperatorPtr;
using executor::Project;
using executor::SeqScan;

namespace {

OperatorPtr scanOf(ExecFixture& f) {
    return std::make_unique<SeqScan>(f.storage, f.users);
}

} // namespace

// --- SeqScan -----------------------------------------------------------------

TEST(ExecutorSeqScan, EmptyTableYieldsNothing) {
    ExecFixture f;
    SeqScan s(f.storage, f.users);
    EXPECT_TRUE(drain(s).empty());
}

TEST(ExecutorSeqScan, ThreeRowsInOrder) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", 30);
    f.addUser(3, "cid", 40);
    SeqScan s(f.storage, f.users);
    const auto rows = drain(s);
    ASSERT_EQ(rows.size(), 3U);
    EXPECT_EQ(rows[0][0], makeInt(1));
    EXPECT_EQ(rows[1][1], makeText("bob"));
    EXPECT_EQ(rows[2][2], makeInt(40));
}

TEST(ExecutorSeqScan, ShortRowAfterAddColumnIsPaddedWithNull) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addColumn("email", Type::Text);
    SeqScan s(f.storage, f.users);
    const auto rows = drain(s);
    ASSERT_EQ(rows.size(), 1U);
    ASSERT_EQ(rows[0].size(), 4U);
    EXPECT_TRUE(isNull(rows[0][3]));
    EXPECT_EQ(rows[0][0], makeInt(1));
}

TEST(ExecutorSeqScan, TombstoneInMiddleIsSkipped) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    const RID mid = f.addUser(2, "bob", 30);
    f.addUser(3, "cid", 40);
    f.storage.remove(f.users, mid);
    SeqScan s(f.storage, f.users);
    const auto rows = drain(s);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[0][0], makeInt(1));
    EXPECT_EQ(rows[1][0], makeInt(3));
}

TEST(ExecutorSeqScan, NextBeforeOpenThrows) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    SeqScan s(f.storage, f.users);
    EXPECT_THROW(s.next(), InternalError);
    EXPECT_THROW(s.nextItem(), InternalError);
}

TEST(ExecutorSeqScan, NextAfterCloseThrows) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    SeqScan s(f.storage, f.users);
    s.open();
    EXPECT_TRUE(s.next().has_value());
    s.close();
    EXPECT_THROW(s.next(), InternalError);
}

TEST(ExecutorSeqScan, DoubleOpenRestartsFromBeginning) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", 30);
    SeqScan s(f.storage, f.users);
    s.open();
    ASSERT_TRUE(s.next().has_value()); // potroši prvi red
    s.open();                          // ponovno bez close()
    const auto first = s.next();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ((*first)[0], makeInt(1));
    const auto second = s.next();
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ((*second)[0], makeInt(2));
    EXPECT_FALSE(s.next().has_value());
    s.close();
}

TEST(ExecutorSeqScan, ReopenAfterCloseRestarts) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", 30);
    SeqScan s(f.storage, f.users);
    EXPECT_EQ(drain(s).size(), 2U);
    EXPECT_EQ(drain(s).size(), 2U);
}

TEST(ExecutorSeqScan, StaysAtEndAfterExhaustion) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    SeqScan s(f.storage, f.users);
    s.open();
    EXPECT_TRUE(s.next().has_value());
    EXPECT_FALSE(s.next().has_value());
    EXPECT_FALSE(s.next().has_value());
    EXPECT_FALSE(s.next().has_value());
    s.close();
}

TEST(ExecutorSeqScan, CloseTwiceDoesNotThrow) {
    ExecFixture f;
    SeqScan s(f.storage, f.users);
    s.open();
    EXPECT_NO_THROW(s.close());
    EXPECT_NO_THROW(s.close());
    SeqScan never(f.storage, f.users);
    EXPECT_NO_THROW(never.close()); // close bez open
}

TEST(ExecutorSeqScan, NextItemReturnsRidsMatchingStorage) {
    ExecFixture f;
    const RID r1 = f.addUser(1, "ana", 20);
    const RID r2 = f.addUser(2, "bob", 30);
    const RID r3 = f.addUser(3, "cid", 40);
    f.storage.remove(f.users, r2);
    SeqScan s(f.storage, f.users);
    s.open();
    const auto a = s.nextItem();
    const auto b = s.nextItem();
    ASSERT_TRUE(a && b);
    EXPECT_EQ(a->first, r1);
    EXPECT_EQ(b->first, r3);
    EXPECT_EQ(f.storage.get(f.users, a->first), a->second);
    EXPECT_FALSE(s.nextItem().has_value());
    s.close();
}

// --- Filter ------------------------------------------------------------------

TEST(ExecutorFilter, UnknownAndFalseAreRejectedOnlyTrueRemains) {
    // §14: age <> 30 ne vraća NULL retke
    ExecFixture f;
    f.addUser(1, "ana", 30);
    f.addUser(2, "bob", 25);
    f.addUser(3, "cid", std::nullopt);
    f.addUser(4, "dan", 41);
    auto pred = cmp(CmpOp::Ne, col(0, 2), litInt(30));
    Filter flt(scanOf(f), {pred.get()}, layout1());
    const auto rows = drain(flt);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[0][0], makeInt(2));
    EXPECT_EQ(rows[1][0], makeInt(4));
}

TEST(ExecutorFilter, NullEqualsNullRejectsEverything) {
    ExecFixture f;
    f.addUser(1, "ana", std::nullopt);
    f.addUser(2, "bob", 5);
    auto pred = cmp(CmpOp::Eq, col(0, 2), litNull());
    Filter flt(scanOf(f), {pred.get()}, layout1());
    EXPECT_TRUE(drain(flt).empty());
}

TEST(ExecutorFilter, IsNullPassesNullRows) {
    ExecFixture f;
    f.addUser(1, "ana", std::nullopt);
    f.addUser(2, "bob", 5);
    auto pred = isNullE(col(0, 2));
    Filter flt(scanOf(f), {pred.get()}, layout1());
    const auto rows = drain(flt);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0][0], makeInt(1));
}

TEST(ExecutorFilter, MultipleConjunctsAreAnded) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", 30);
    f.addUser(3, "cid", 40);
    auto p1 = cmp(CmpOp::Gt, col(0, 2), litInt(20));
    auto p2 = cmp(CmpOp::Lt, col(0, 2), litInt(40));
    Filter flt(scanOf(f), {p1.get(), p2.get()}, layout1());
    const auto rows = drain(flt);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0][0], makeInt(2));
}

TEST(ExecutorFilter, ReopenAfterCloseReturnsSameRows) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", 30);
    f.addUser(3, "cid", 40);
    auto pred = cmp(CmpOp::Ge, col(0, 2), litInt(30));
    Filter flt(scanOf(f), {pred.get()}, layout1());
    const auto first = drain(flt);
    const auto second = drain(flt);
    ASSERT_EQ(first.size(), 2U);
    EXPECT_EQ(first, second);
}

TEST(ExecutorFilter, ReopenWithoutCloseRestarts) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", 30);
    auto pred = cmp(CmpOp::Ge, col(0, 2), litInt(0));
    Filter flt(scanOf(f), {pred.get()}, layout1());
    flt.open();
    ASSERT_TRUE(flt.next().has_value());
    flt.open();
    const auto r = flt.next();
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ((*r)[0], makeInt(1));
    flt.close();
}

TEST(ExecutorFilter, EmptyConjunctListPassesAll) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", std::nullopt);
    Filter flt(scanOf(f), {}, layout1());
    EXPECT_EQ(drain(flt).size(), 2U);
}

TEST(ExecutorFilter, NullChildThrows) {
    auto pred = litBool(true);
    EXPECT_THROW(Filter(nullptr, {pred.get()}, layout1()), InternalError);
}

TEST(ExecutorFilter, NullConjunctThrows) {
    ExecFixture f;
    EXPECT_THROW(Filter(scanOf(f), {nullptr}, layout1()), InternalError);
}

TEST(ExecutorFilter, NextBeforeOpenAndAfterCloseThrows) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    Filter flt(scanOf(f), {}, layout1());
    EXPECT_THROW(flt.next(), InternalError);
    flt.open();
    flt.close();
    EXPECT_THROW(flt.next(), InternalError);
}

TEST(ExecutorFilter, ColumnOutsideLayoutPropagatesInternal) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    auto pred = cmp(CmpOp::Eq, col(3, 0), litInt(1));
    Filter flt(scanOf(f), {pred.get()}, layout1());
    flt.open();
    EXPECT_THROW(flt.next(), InternalError);
}

// --- Project -----------------------------------------------------------------

TEST(ExecutorProject, HonorsPositionOrder) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    Project p(scanOf(f), {2, 0});
    const auto rows = drain(p);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0], (Row{makeInt(20), makeInt(1)}));
}

TEST(ExecutorProject, SamePositionMayRepeat) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", 30);
    Project p(scanOf(f), {1, 1});
    const auto rows = drain(p);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[0], (Row{makeText("ana"), makeText("ana")}));
    EXPECT_EQ(rows[1], (Row{makeText("bob"), makeText("bob")}));
}

TEST(ExecutorProject, EmptyPositionsGiveEmptyRowsButSameCount) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", 30);
    f.addUser(3, "cid", 40);
    Project p(scanOf(f), {});
    const auto rows = drain(p);
    ASSERT_EQ(rows.size(), 3U);
    for (const Row& r : rows) {
        EXPECT_TRUE(r.empty());
    }
}

TEST(ExecutorProject, PositionOutOfRangeThrows) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    Project p(scanOf(f), {3});
    p.open();
    EXPECT_THROW(p.next(), InternalError);
}

TEST(ExecutorProject, ReopenWorks) {
    ExecFixture f;
    f.addUser(1, "ana", 20);
    f.addUser(2, "bob", 30);
    Project p(scanOf(f), {0});
    const auto first = drain(p);
    const auto second = drain(p);
    ASSERT_EQ(first.size(), 2U);
    EXPECT_EQ(first, second);
}

TEST(ExecutorProject, NullChildThrows) {
    EXPECT_THROW(Project(nullptr, {0}), InternalError);
}

TEST(ExecutorProject, NextBeforeOpenThrows) {
    ExecFixture f;
    Project p(scanOf(f), {0});
    EXPECT_THROW(p.next(), InternalError);
}

TEST(ExecutorProject, ComposesWithFilterOnScan) {
    ExecFixture f;
    f.addUser(1, "ana", 30);
    f.addUser(2, "bob", 25);
    f.addUser(3, "cid", std::nullopt);
    auto pred = cmp(CmpOp::Ne, col(0, 2), litInt(30));
    auto flt = std::make_unique<Filter>(scanOf(f), std::vector<const bound::BoundExpr*>{pred.get()},
                                        layout1());
    Project p(std::move(flt), {1});
    const auto rows = drain(p);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0], (Row{makeText("bob")}));
}

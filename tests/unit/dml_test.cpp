// DML semantika (faza 9, korak 9c): INSERT / UPDATE / DELETE kroz pipeline
// parse -> bind -> planTableAccess -> runInsert/runUpdate/runDelete.

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "pipeline_test_util.h"
#include "storage_doubles.h"
#include "storage_factory.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

using Rows = std::vector<std::string>;

// Korak 11c.6: svi testovi idu nad InMemoryStorage i PersistentStorage (pool 16), oba omotana
// CountingStorage dekoratorom. TempDir je prvi član pa se uništava zadnji.
class Dml : public ::testing::TestWithParam<StorageKind> {
  protected:
    void SetUp() override {
        run("CREATE TABLE t (a INTEGER, b INTEGER, c TEXT)");
        run("INSERT INTO t VALUES (1, 10, 'x'), (2, 20, 'y'), (3, 30, 'z')");
        tid = cat.getTable("t").id;
    }

    SqlResult run(std::string_view sql) { return runSql(cat, st, sql); }
    std::size_t cnt(std::string_view sql) { return countOf(run(sql)); }
    Rows rows(std::string_view sql) { return rowsOf(cat, st, sql); }

    TempDir dir_;
    Catalog cat;
    CountingStorage st{makeStorage(GetParam(), dir_)};
    TableId tid = kInvalidTableId;
};
INSTANTIATE_TEST_SUITE_P(Storages, Dml,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

TEST_P(Dml, InsertMultipleRowsReturnsCount) {
    EXPECT_EQ(cnt("INSERT INTO t VALUES (4, 40, 'p'), (5, 50, 'q')"), 2u);
    EXPECT_EQ(st.storage().rowCount(tid), 5u);
    EXPECT_EQ(rows("SELECT * FROM t WHERE a >= 4"), (Rows{"4|40|'p'", "5|50|'q'"}));
}

TEST_P(Dml, InsertWithColumnListFillsOthersWithNull) {
    EXPECT_EQ(cnt("INSERT INTO t (c, a) VALUES ('w', 9)"), 1u);
    EXPECT_EQ(rows("SELECT * FROM t WHERE a = 9"), (Rows{"9|NULL|'w'"}));
}

TEST_P(Dml, IntegerInDoubleColumnIsStoredAsDouble) {
    run("CREATE TABLE d (x DOUBLE)");
    EXPECT_EQ(cnt("INSERT INTO d VALUES (1)"), 1u);
    const TableId id = cat.getTable("d").id;
    const auto first = allRows(st, id);
    ASSERT_EQ(first.size(), 1u);
    const Value& v = first[0].second[0];
    ASSERT_TRUE(std::holds_alternative<double>(v));
    EXPECT_EQ(std::get<double>(v), 1.0);
    EXPECT_EQ(cnt("UPDATE d SET x = 2"), 1u);
    const auto second = allRows(st, id);
    ASSERT_EQ(second.size(), 1u);
    const Value& u = second[0].second[0];
    ASSERT_TRUE(std::holds_alternative<double>(u));
    EXPECT_EQ(std::get<double>(u), 2.0);
}

TEST_P(Dml, SetEvaluatesRightSidesAgainstOldRowSwap) {
    run("CREATE TABLE s (a INTEGER, b INTEGER)");
    run("INSERT INTO s VALUES (2, 20)");
    EXPECT_EQ(cnt("UPDATE s SET a = b, b = a"), 1u);
    EXPECT_EQ(rows("SELECT * FROM s"), (Rows{"20|2"}));
}

TEST_P(Dml, HalloweenWithBtreeIndexCountsEachRowOnce) {
    run("CREATE INDEX ia ON t(a) USING BTREE");
    // a=2 -> 20, a=3 -> 30; novi ključevi su opet >= 2, pa bi ih skeniranje po indeksu
    // ponovno obradilo kad skup ne bi bio zamrznut.
    EXPECT_EQ(cnt("UPDATE t SET a = b WHERE a >= 2"), 2u);
    EXPECT_EQ(rows("SELECT a, b FROM t"), (Rows{"1|10", "20|20", "30|30"}));
    expectIndexMatchesScan(st, tid, 0, "ia");
}

TEST_P(Dml, HalloweenWithoutIndexCountsEachRowOnce) {
    EXPECT_EQ(cnt("UPDATE t SET a = b WHERE a >= 2"), 2u);
    EXPECT_EQ(rows("SELECT a, b FROM t"), (Rows{"1|10", "20|20", "30|30"}));
}

TEST_P(Dml, SetColumnToItselfCountsAllRows) {
    EXPECT_EQ(cnt("UPDATE t SET b = b"), 3u);
    EXPECT_EQ(rows("SELECT b FROM t"), (Rows{"10", "20", "30"}));
}

TEST_P(Dml, NoMatchReturnsZeroWithoutCallingMutators) {
    st.resetCounters();
    EXPECT_EQ(cnt("UPDATE t SET b = 1 WHERE a = 999"), 0u);
    EXPECT_EQ(cnt("DELETE FROM t WHERE a = 999"), 0u);
    EXPECT_EQ(st.writes(), 0u);
    EXPECT_GT(st.reads(), 0u); // pozitivna kontrola: čitanja su se dogodila
}

TEST_P(Dml, SetNullOnIndexedColumnRemovesRowFromIndex) {
    run("CREATE INDEX ib ON t(b) USING HASH");
    EXPECT_EQ(cnt("UPDATE t SET b = NULL WHERE a = 2"), 1u);
    EXPECT_EQ(st.storage().index(tid, "ib").entryCount(), 2u);
    EXPECT_TRUE(rows("SELECT * FROM t WHERE b = 20").empty());       // preko indeksa
    EXPECT_EQ(rows("SELECT a FROM t WHERE b IS NULL"), (Rows{"2"})); // scan
    expectIndexMatchesScan(st, tid, 1, "ib");
}

TEST_P(Dml, UpdateAndDeleteOnShortRowsAfterAddColumn) {
    run("ALTER TABLE t ADD COLUMN d INTEGER");
    run("INSERT INTO t VALUES (4, 40, 'p', 7)");
    EXPECT_EQ(cnt("UPDATE t SET d = 5 WHERE a = 1"), 1u);
    EXPECT_EQ(rows("SELECT a, d FROM t"), (Rows{"1|5", "2|NULL", "3|NULL", "4|7"}));
    EXPECT_EQ(cnt("DELETE FROM t WHERE d IS NULL"), 2u);
    EXPECT_EQ(rows("SELECT a FROM t"), (Rows{"1", "4"}));
}

TEST_P(Dml, DeleteFromMiddleKeepsOtherRidsStable) {
    run("CREATE INDEX ia ON t(a) USING BTREE");
    const auto before = allRows(st, tid);
    ASSERT_EQ(before.size(), 3u);
    EXPECT_EQ(cnt("DELETE FROM t WHERE a = 2"), 1u);
    const auto after = allRows(st, tid);
    ASSERT_EQ(after.size(), 2u);
    EXPECT_EQ(after[0].first, before[0].first);
    EXPECT_EQ(after[1].first, before[2].first);
    EXPECT_THROW(st.storage().get(tid, before[1].first), LusqlError);
    EXPECT_TRUE(st.storage().index(tid, "ia").lookup(makeInt(2)).empty());
    expectIndexMatchesScan(st, tid, 0, "ia");
    // RID se ne koristi ponovno.
    EXPECT_EQ(cnt("INSERT INTO t VALUES (2, 21, 'n')"), 1u);
    const auto again = allRows(st, tid);
    ASSERT_EQ(again.size(), 3u);
    EXPECT_GT(again.back().first, before.back().first);
}

TEST_P(Dml, DeleteWithoutWhereKeepsTableAndAcceptsInsert) {
    EXPECT_EQ(cnt("DELETE FROM t"), 3u);
    EXPECT_EQ(st.storage().rowCount(tid), 0u);
    EXPECT_TRUE(rows("SELECT * FROM t").empty());
    EXPECT_EQ(cnt("INSERT INTO t VALUES (1, 1, 'a')"), 1u);
    EXPECT_EQ(rows("SELECT * FROM t"), (Rows{"1|1|'a'"}));
}

TEST_P(Dml, PlanForAnotherTableIsInternal) {
    run("CREATE TABLE other (a INTEGER, b INTEGER, c TEXT)");
    auto stmt = bindSql(cat, "UPDATE t SET b = 1");
    const auto& u = stmt->as<bound::BoundUpdate>();
    auto otherPlan = planner::planTableAccess(cat.getTable("other"), nullptr);
    try {
        executor::runUpdate(u, *otherPlan, st);
        FAIL() << "očekivan internal";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
        EXPECT_NE(std::string(e.what()).find("executor: DML plan does not match statement"),
                  std::string::npos)
            << e.what();
    }
    auto dstmt = bindSql(cat, "DELETE FROM t");
    EXPECT_THROW(executor::runDelete(dstmt->as<bound::BoundDelete>(), *otherPlan, st), LusqlError);
}

TEST_P(Dml, PlanWithSlotNotZeroIsInternal) {
    auto stmt = bindSql(cat, "UPDATE t SET b = 1");
    const auto& u = stmt->as<bound::BoundUpdate>();
    planner::ScanPlan bad(1, tid, "t", planner::ScanAccess{}, {},
                          planner::SlotLayout::single(2, 1));
    try {
        executor::runUpdate(u, bad, st);
        FAIL() << "očekivan internal";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
        EXPECT_NE(std::string(e.what()).find("executor: DML plan does not match statement"),
                  std::string::npos);
    }
}

TEST_P(Dml, IndexAndScanAgreeAfterEveryMutation) {
    run("CREATE INDEX ia ON t(a) USING BTREE");
    run("CREATE INDEX ib ON t(b) USING HASH");
    auto check = [&] {
        expectIndexMatchesScan(st, tid, 0, "ia");
        expectIndexMatchesScan(st, tid, 1, "ib");
    };
    check();
    for (const char* sql : {
             "INSERT INTO t VALUES (4, 10, 'p'), (5, NULL, 'q')",
             "UPDATE t SET a = b WHERE a >= 2",
             "UPDATE t SET b = NULL WHERE a = 1",
             "UPDATE t SET b = a",
             "DELETE FROM t WHERE c = 'y'",
             "INSERT INTO t VALUES (2, 2, 'r')",
             "DELETE FROM t WHERE b IS NULL",
             "UPDATE t SET a = 7, b = 7",
             "DELETE FROM t",
         }) {
        run(sql);
        check();
    }
}

} // namespace

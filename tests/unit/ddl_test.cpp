// DDL (faza 9, korak 9c.3): engine::executeDdl nad Catalogom i storageom, uz jaku garanciju.

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "pipeline_test_util.h"
#include "planner_test_util.h"
#include "storage_doubles.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

using Rows = std::vector<std::string>;

class Ddl : public ::testing::Test {
  protected:
    void SetUp() override {
        run("CREATE TABLE t (a INTEGER, b TEXT)");
        run("INSERT INTO t VALUES (1, 'x'), (2, 'y'), (3, NULL)");
        tid = cat.getTable("t").id;
        st.resetCounters();
    }

    SqlResult run(std::string_view sql) { return runSql(cat, st, sql); }
    Rows rows(std::string_view sql) { return rowsOf(cat, st, sql); }

    // Naredba mora pasti s danom vrstom; Catalog i storage ostaju nepromijenjeni.
    void expectUnchanged(std::string_view sql, ErrorKind kind) {
        const Catalog before = cat;
        const auto bytes = cat.serialize();
        const auto rowsBefore = allRows(st, tid);
        ErrorKind got = ErrorKind::Parse;
        const std::string msg = errorOf(cat, st, sql, &got);
        EXPECT_FALSE(msg.empty()) << sql;
        EXPECT_EQ(got, kind) << sql << " -> " << msg;
        EXPECT_TRUE(cat == before) << sql;
        EXPECT_EQ(cat.serialize(), bytes) << sql;
        EXPECT_EQ(allRows(st, tid), rowsBefore) << sql;
    }

    Catalog cat;
    FailingStorage st;
    TableId tid = kInvalidTableId;
};

// ---- Uspjeh ----

TEST_F(Ddl, CreateTableAddsToCatalogAndStorage) {
    run("CREATE TABLE z (p INTEGER, q TEXT)");
    ASSERT_TRUE(cat.hasTable("z"));
    const TableId id = cat.getTable("z").id;
    EXPECT_NE(id, tid);
    EXPECT_TRUE(st.inner().hasTable(id));
    EXPECT_EQ(st.inner().rowCount(id), 0u);
    EXPECT_EQ(st.count(Op::CreateTable), 1u);
    EXPECT_EQ(countOf(run("INSERT INTO z VALUES (1, 'a')")), 1u);
}

TEST_F(Ddl, DropTableRemovesFromCatalogAndStorageWithIndexes) {
    run("CREATE INDEX ia ON t(a) USING BTREE");
    run("DROP TABLE t");
    EXPECT_FALSE(cat.hasTable("t"));
    EXPECT_FALSE(st.inner().hasTable(tid));
    EXPECT_EQ(st.count(Op::DropTable), 1u);
}

TEST_F(Ddl, AlterAddColumnExtendsCatalogAndStorage) {
    run("ALTER TABLE t ADD COLUMN c INTEGER");
    EXPECT_EQ(cat.getTable("t").columns.size(), 3u);
    EXPECT_EQ(cat.getTable("t").columns[2], (ColumnDef{"c", Type::Integer}));
    EXPECT_EQ(rows("SELECT * FROM t"), (Rows{"1|'x'|NULL", "2|'y'|NULL", "3|NULL|NULL"}));
    EXPECT_EQ(st.count(Op::AddColumn), 1u);
}

TEST_F(Ddl, CreateIndexBuildsFromExistingDataAndPlannerUsesIt) {
    run("CREATE INDEX ia ON t(a) USING BTREE");
    ASSERT_EQ(cat.getTable("t").indexes.size(), 1u);
    EXPECT_EQ(cat.getTable("t").indexes[0].name, "ia");
    EXPECT_EQ(st.inner().index(tid, "ia").entryCount(), 3u);
    expectIndexMatchesScan(st, tid, 0, "ia");

    const Planned p = planSql(cat, "SELECT * FROM t WHERE a = 2");
    EXPECT_NE(p.print().find("IndexScan"), std::string::npos) << p.print();
    EXPECT_EQ(rows("SELECT * FROM t WHERE a = 2"), (Rows{"2|'y'"}));
}

TEST_F(Ddl, CreateIndexOverNullsSkipsThem) {
    run("CREATE INDEX ib ON t(b) USING HASH");
    EXPECT_EQ(st.inner().index(tid, "ib").entryCount(), 2u);
    expectIndexMatchesScan(st, tid, 1, "ib");
}

TEST_F(Ddl, DropTableIfExistsOnMissingTableCallsNoStorage) {
    const Catalog before = cat;
    st.resetCounters();
    run("DROP TABLE IF EXISTS nope");
    EXPECT_EQ(st.total(), 0u);
    EXPECT_TRUE(cat == before);
}

TEST_F(Ddl, DropThenCreateSameNameGivesNewIdEmptyTableAndFreeIndexName) {
    run("CREATE INDEX ia ON t(a) USING HASH");
    run("DROP TABLE t");
    run("CREATE TABLE t (a INTEGER, b TEXT)");
    const TableId fresh = cat.getTable("t").id;
    EXPECT_GT(fresh, tid);
    EXPECT_EQ(st.inner().rowCount(fresh), 0u);
    EXPECT_TRUE(rows("SELECT * FROM t").empty());
    EXPECT_NO_THROW(run("CREATE INDEX ia ON t(a) USING HASH")); // ime indeksa je opet slobodno
}

TEST_F(Ddl, IndexNameInAnotherTableIsRejected) {
    run("CREATE TABLE u (a INTEGER)");
    run("CREATE INDEX ia ON t(a) USING HASH");
    st.resetCounters();
    ErrorKind k = ErrorKind::Parse;
    EXPECT_FALSE(errorOf(cat, st, "CREATE INDEX ia ON u(a) USING HASH", &k).empty());
    EXPECT_EQ(k, ErrorKind::IndexExists);
    EXPECT_EQ(st.total(), 0u); // brojači prije provjere koja i sama čita storage
    expectUnchanged("CREATE INDEX ia ON u(a) USING HASH", ErrorKind::IndexExists);
}

TEST_F(Ddl, IndexNameDuplicateIsCaseInsensitive) {
    run("CREATE INDEX ia ON t(a) USING HASH");
    expectUnchanged("CREATE INDEX IA ON t(b) USING HASH", ErrorKind::IndexExists);
    run("CREATE TABLE u (a INTEGER)");
    expectUnchanged("CREATE INDEX IA ON u(a) USING BTREE", ErrorKind::IndexExists);
}

// ---- Atomarnost: kvar storagea ----

TEST_F(Ddl, CreateTableStorageFailureLeavesCatalogAndNextIdUntouched) {
    Catalog probe = cat;
    const TableId expected = probe.createTable("w", {{"a", Type::Integer}});
    const Catalog before = cat;
    const auto bytes = cat.serialize();

    st.arm(Op::CreateTable, 1);
    EXPECT_THROW(run("CREATE TABLE w (a INTEGER)"), LusqlError);
    st.disarm();
    EXPECT_TRUE(cat == before);
    EXPECT_EQ(cat.serialize(), bytes);
    EXPECT_FALSE(cat.hasTable("w"));

    run("CREATE TABLE w (a INTEGER)");
    EXPECT_EQ(cat.getTable("w").id, expected); // id nije potrošen
    EXPECT_TRUE(st.inner().hasTable(expected));
}

TEST_F(Ddl, AddColumnStorageFailureLeavesCatalogUntouched) {
    const Catalog before = cat;
    const auto bytes = cat.serialize();
    st.arm(Op::AddColumn, 1);
    EXPECT_THROW(run("ALTER TABLE t ADD COLUMN c INTEGER"), LusqlError);
    st.disarm();
    EXPECT_TRUE(cat == before);
    EXPECT_EQ(cat.serialize(), bytes);
    EXPECT_EQ(rows("SELECT * FROM t").size(), 3u);
    EXPECT_EQ(rows("SELECT * FROM t")[0], "1|'x'");
}

TEST_F(Ddl, CreateIndexStorageFailureLeavesCatalogUntouchedAndNoIndexInStorage) {
    const Catalog before = cat;
    const auto bytes = cat.serialize();
    st.arm(Op::CreateIndex, 1);
    EXPECT_THROW(run("CREATE INDEX ia ON t(a) USING BTREE"), LusqlError);
    st.disarm();
    EXPECT_TRUE(cat == before);
    EXPECT_EQ(cat.serialize(), bytes);
    EXPECT_THROW(st.index(tid, "ia"), LusqlError);
    EXPECT_NO_THROW(run("CREATE INDEX ia ON t(a) USING BTREE")); // ime nije zauzeto
}

TEST_F(Ddl, DropTableStorageFailureLeavesCatalogAndDataUntouched) {
    run("CREATE INDEX ia ON t(a) USING BTREE");
    const Catalog before = cat;
    const auto bytes = cat.serialize();
    const auto rowsBefore = allRows(st, tid);
    st.arm(Op::DropTable, 1);
    EXPECT_THROW(run("DROP TABLE t"), LusqlError);
    st.disarm();
    EXPECT_TRUE(cat == before);
    EXPECT_EQ(cat.serialize(), bytes);
    EXPECT_TRUE(st.inner().hasTable(tid));
    EXPECT_EQ(allRows(st, tid), rowsBefore);
    expectIndexMatchesScan(st, tid, 0, "ia");
}

// ---- Zastarjele naredbe (DDL između bind i execute) ----

TEST_F(Ddl, StaleAlterAfterDropAndRecreateIsInternalAndChangesNothing) {
    auto stmt = bindSql(cat, "ALTER TABLE t ADD COLUMN c INTEGER");
    run("DROP TABLE t");
    run("CREATE TABLE t (a INTEGER, b TEXT)");
    const Catalog before = cat;
    st.resetCounters();
    EXPECT_INTERNAL_WITH(runBound(cat, st, *stmt), "engine:");
    EXPECT_TRUE(cat == before);
    EXPECT_EQ(st.writes(), 0u);
}

TEST_F(Ddl, StaleCreateIndexAfterDropAndRecreateIsInternalAndChangesNothing) {
    auto stmt = bindSql(cat, "CREATE INDEX ia ON t(a) USING HASH");
    run("DROP TABLE t");
    run("CREATE TABLE t (a INTEGER, b TEXT)");
    const Catalog before = cat;
    st.resetCounters();
    EXPECT_INTERNAL_WITH(runBound(cat, st, *stmt), "engine:");
    EXPECT_TRUE(cat == before);
    EXPECT_EQ(st.writes(), 0u);
}

TEST_F(Ddl, StaleUpdateAfterAddColumnIsInternalWidthAndMakesZeroMutations) {
    auto stmt = bindSql(cat, "UPDATE t SET a = 9");
    run("ALTER TABLE t ADD COLUMN c INTEGER");
    const auto rowsBefore = allRows(st, tid);
    st.resetCounters();
    EXPECT_INTERNAL_WITH(runBound(cat, st, *stmt), "stale schema");
    EXPECT_EQ(st.writes(), 0u);
    EXPECT_EQ(allRows(st, tid), rowsBefore);
}

// ---- isDdl / executeDdl ----

TEST_F(Ddl, IsDdlForAllEightKinds) {
    using K = bound::BoundStmtKind;
    EXPECT_TRUE(engine::isDdl(K::CreateTable));
    EXPECT_TRUE(engine::isDdl(K::DropTable));
    EXPECT_TRUE(engine::isDdl(K::AlterAddColumn));
    EXPECT_TRUE(engine::isDdl(K::CreateIndex));
    EXPECT_FALSE(engine::isDdl(K::Insert));
    EXPECT_FALSE(engine::isDdl(K::Update));
    EXPECT_FALSE(engine::isDdl(K::Delete));
    EXPECT_FALSE(engine::isDdl(K::Select));
}

TEST_F(Ddl, ExecuteDdlWithNonDdlStatementIsInternal) {
    for (const char* sql : {"SELECT * FROM t", "INSERT INTO t VALUES (9, 'q')",
                            "UPDATE t SET a = 1", "DELETE FROM t"}) {
        auto stmt = bindSql(cat, sql);
        st.resetCounters();
        EXPECT_INTERNAL_WITH(engine::executeDdl(*stmt, cat, st), "engine:");
        EXPECT_EQ(st.total(), 0u) << sql;
    }
}

} // namespace

// Engine ne kešira planove (PLAN 8.6): isti tekst naredbe nakon DDL-a daje rezultat nad novom
// shemom. Zatvara otvorenu stavku iz LOG.md faze 9. E-N5 ide mimo Enginea (Binder + executeDdl).

#include <gtest/gtest.h>

#include <string>
#include <variant>
#include <vector>

#include "engine_test_util.h"
#include "pipeline_test_util.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

using Rows = std::vector<std::string>;

TEST(EngineNoCache, SameSelectSeesAddedColumn) {
    Engine e = Engine::inMemory();
    ASSERT_EQ(e.execute("CREATE TABLE t (a INTEGER)"), Result{Ok{}});
    ASSERT_EQ(e.execute("INSERT INTO t VALUES (1)"), Result{Affected{1}});
    const char* q = "SELECT * FROM t";
    const RowSet before = rowsOk(e.execute(q));
    EXPECT_EQ(before.columns.size(), 1u);
    EXPECT_EQ(rowTexts(before), (Rows{"1"}));
    ASSERT_EQ(e.execute("ALTER TABLE t ADD COLUMN b TEXT"), Result{Ok{}});
    const RowSet after = rowsOk(e.execute(q));
    EXPECT_EQ(after.columns, (std::vector<ResultColumn>{{"a", Type::Integer}, {"b", Type::Text}}));
    EXPECT_EQ(rowTexts(after), (Rows{"1|NULL"}));
}

TEST(EngineNoCache, SameInsertFailsAfterAlter) {
    Engine e = Engine::inMemory();
    ASSERT_EQ(e.execute("CREATE TABLE t (a INTEGER)"), Result{Ok{}});
    const char* ins = "INSERT INTO t VALUES (1)";
    ASSERT_EQ(e.execute(ins), Result{Affected{1}});
    ASSERT_EQ(e.execute("ALTER TABLE t ADD COLUMN b TEXT"), Result{Ok{}});
    const Error err = errOf(e.execute(ins));
    EXPECT_EQ(err.kind, ErrorKind::ValueCount);
    EXPECT_EQ(err.message, "wrong number of values: expected 2, got 1");
    EXPECT_EQ(select(e, "SELECT * FROM t"), (Rows{"1|NULL"}));
}

TEST(EngineNoCache, DropAndRecreateSameNameGivesFreshTable) {
    Engine e = Engine::inMemory();
    ASSERT_EQ(e.execute("CREATE TABLE t (a INTEGER)"), Result{Ok{}});
    ASSERT_EQ(e.execute("INSERT INTO t VALUES (1)"), Result{Affected{1}});
    const char* q = "SELECT * FROM t";
    ASSERT_EQ(select(e, q), (Rows{"1"}));
    ASSERT_EQ(e.execute("DROP TABLE t"), Result{Ok{}});
    ASSERT_EQ(e.execute("CREATE TABLE t (a INTEGER, b TEXT)"), Result{Ok{}});
    ASSERT_EQ(e.execute("INSERT INTO t VALUES (2,'x')"), Result{Affected{1}});
    const RowSet rs = rowsOk(e.execute(q));
    EXPECT_EQ(rs.columns.size(), 2u);
    EXPECT_EQ(rowTexts(rs), (Rows{"2|'x'"}));
    ASSERT_EQ(e.execute("DROP TABLE t"), Result{Ok{}});
    const Error err = errOf(e.execute(q));
    EXPECT_EQ(err.kind, ErrorKind::UnknownTable);
    EXPECT_EQ(err.message, "no such table: t");
}

TEST(EngineNoCache, ExplainSeesIndexCreatedLater) {
    Engine e = makeFixtureEngineWithoutIndexes();
    const char* q = "SELECT * FROM users WHERE id = 1000";
    EXPECT_EQ(textOf(e.explain(q)), "SeqScan(users) + Filter\n");
    ASSERT_EQ(e.execute("CREATE INDEX idx_users_id ON users(id) USING HASH"), Result{Ok{}});
    EXPECT_EQ(textOf(e.explain(q)), "IndexScan(users, idx_users_id, id = 1000)\n");
}

// ---- E-N5: zastarjeli bound DROP (obrana u dubinu u executeDdl) ----

TEST(StaleBoundDrop, DoesNotDropRecreatedTable) {
    Catalog cat;
    InMemoryStorage st;
    runSql(cat, st, "CREATE TABLE t (a INTEGER)");
    runSql(cat, st, "INSERT INTO t VALUES (1)");
    const bound::BoundStmtPtr stale = bindSql(cat, "DROP TABLE t");
    const TableId oldId = cat.getTable("t").id;

    runSql(cat, st, "DROP TABLE t");
    runSql(cat, st, "CREATE TABLE t (a INTEGER)");
    runSql(cat, st, "INSERT INTO t VALUES (2)");
    const TableId newId = cat.getTable("t").id;
    ASSERT_NE(oldId, newId);
    const Catalog before = cat;

    try {
        engine::executeDdl(*stale, cat, st);
        FAIL() << "očekivan InternalError";
    } catch (const LusqlError& err) {
        EXPECT_EQ(err.kind(), ErrorKind::Internal);
        EXPECT_EQ(std::string(err.what()),
                  "internal error: engine: table t changed between bind and execute");
    }
    // Nova tablica ostaje i u Catalogu i u storageu, s podacima.
    EXPECT_TRUE(cat == before);
    ASSERT_TRUE(cat.hasTable("t"));
    EXPECT_EQ(cat.getTable("t").id, newId);
    EXPECT_TRUE(st.hasTable(newId));
    EXPECT_EQ(st.rowCount(newId), 1u);
    EXPECT_EQ(rowsOf(cat, st, "SELECT a FROM t"), (Rows{"2"}));
}

TEST(StaleBoundDrop, MatchingBoundDropStillWorks) {
    Catalog cat;
    InMemoryStorage st;
    runSql(cat, st, "CREATE TABLE t (a INTEGER)");
    const TableId id = cat.getTable("t").id;
    const bound::BoundStmtPtr fresh = bindSql(cat, "DROP TABLE t");
    engine::executeDdl(*fresh, cat, st);
    EXPECT_FALSE(cat.hasTable("t"));
    EXPECT_FALSE(st.hasTable(id));
}

TEST(StaleBoundDrop, DropOfAlreadyDroppedTableIsRejectedNotSilent) {
    Catalog cat;
    InMemoryStorage st;
    runSql(cat, st, "CREATE TABLE t (a INTEGER)");
    const bound::BoundStmtPtr stale = bindSql(cat, "DROP TABLE t");
    runSql(cat, st, "DROP TABLE t");
    EXPECT_THROW(engine::executeDdl(*stale, cat, st), LusqlError);
    EXPECT_FALSE(cat.hasTable("t"));
}

} // namespace

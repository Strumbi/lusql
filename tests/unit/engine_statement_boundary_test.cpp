// Granica naredbe u Engine::execute (korak 11c.2): begin/commit/rollback prema StorageEngine-u.
// Testni dvojnik broji pozive i može baciti iz svakog od njih.
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "lusql/engine.h"
#include "lusql/error.h"
#include "storage/in_memory_storage.h"
#include "storage/storage_engine.h"

using namespace lusql;

namespace {

struct Shared {
    int begin = 0;
    int commit = 0;
    int rollback = 0;
    std::vector<std::string> events; // begin/commit/rollback i operacije, redom

    // Što baciti: prazno = ništa; inače ime operacije ("begin", "commit", "insert", "scan", ...).
    std::string throwIn;
    bool throwBadAlloc = false;

    void reset() {
        begin = commit = rollback = 0;
        events.clear();
    }
    void maybeThrow(std::string_view op) const {
        if (throwIn != op)
            return;
        if (throwBadAlloc)
            throw std::bad_alloc();
        throw errors::internal("injected failure in " + std::string(op));
    }
    std::string eventsText() const {
        std::string s;
        for (const std::string& e : events)
            s += (s.empty() ? "" : ",") + e;
        return s;
    }
};

class BoundaryStorage final : public StorageEngine {
  public:
    explicit BoundaryStorage(std::shared_ptr<Shared> sh) : sh_(std::move(sh)) {}

    void createTable(TableId id, std::vector<Type> types) override {
        note("createTable");
        inner_.createTable(id, std::move(types));
    }
    void dropTable(TableId id) override {
        note("dropTable");
        inner_.dropTable(id);
    }
    void addColumn(TableId id, Type type) override {
        note("addColumn");
        inner_.addColumn(id, type);
    }
    RID insert(TableId id, const Row& row) override {
        note("insert");
        return inner_.insert(id, row);
    }
    Row get(TableId id, RID rid) override { return inner_.get(id, rid); }
    void update(TableId id, RID rid, const Row& row) override {
        note("update");
        inner_.update(id, rid, row);
    }
    void remove(TableId id, RID rid) override {
        note("remove");
        inner_.remove(id, rid);
    }
    std::unique_ptr<RowIterator> scan(TableId id) override {
        note("scan");
        return inner_.scan(id);
    }
    std::size_t rowCount(TableId id) override { return inner_.rowCount(id); }
    void createIndex(TableId id, std::string name, std::size_t column, IndexKind kind) override {
        note("createIndex");
        inner_.createIndex(id, std::move(name), column, kind);
    }
    void dropIndex(TableId id, std::string_view name) override { inner_.dropIndex(id, name); }
    const Index& index(TableId id, std::string_view name) override {
        return inner_.index(id, name);
    }

    void beginStatement() override {
        ++sh_->begin;
        sh_->events.push_back("begin");
        sh_->maybeThrow("begin");
    }
    void commitStatement() override {
        ++sh_->commit;
        sh_->events.push_back("commit");
        sh_->maybeThrow("commit");
    }
    void rollbackStatement() noexcept override {
        ++sh_->rollback;
        sh_->events.push_back("rollback");
    }
    void persistCatalog(const std::vector<std::uint8_t>& bytes) override {
        (void)bytes;
        note("persistCatalog");
    }

  private:
    void note(std::string_view op) {
        sh_->events.emplace_back(op);
        sh_->maybeThrow(op);
    }

    InMemoryStorage inner_;
    std::shared_ptr<Shared> sh_;
};

struct Fixture {
    std::shared_ptr<Shared> sh = std::make_shared<Shared>();
    Engine engine{std::make_unique<BoundaryStorage>(sh)};

    Result run(const std::string& sql) {
        sh->reset();
        return engine.execute(sql);
    }
    void setup() {
        ASSERT_FALSE(
            std::holds_alternative<Error>(engine.execute("CREATE TABLE t (id INTEGER, n TEXT);")));
        ASSERT_FALSE(
            std::holds_alternative<Error>(engine.execute("INSERT INTO t VALUES (1,'a'),(2,'b');")));
    }
};

#define EXPECT_COUNTS(f, b, c, r)                                                                  \
    do {                                                                                           \
        EXPECT_EQ((f).sh->begin, b) << (f).sh->eventsText();                                       \
        EXPECT_EQ((f).sh->commit, c) << (f).sh->eventsText();                                      \
        EXPECT_EQ((f).sh->rollback, r) << (f).sh->eventsText();                                    \
    } while (0)

TEST(EngineStatementBoundary, SuccessfulStatementsBeginOnceCommitOnce) {
    Fixture f;
    f.setup();
    for (const char* sql : {"CREATE TABLE u (a INTEGER);", "INSERT INTO t VALUES (3,'c');",
                            "UPDATE t SET n='z' WHERE id=1;", "DELETE FROM t WHERE id=2;",
                            "SELECT * FROM t;", "CREATE INDEX ix ON t(id) USING HASH;",
                            "ALTER TABLE t ADD COLUMN extra INTEGER;", "DROP TABLE u;"}) {
        SCOPED_TRACE(sql);
        const Result r = f.run(sql);
        EXPECT_FALSE(std::holds_alternative<Error>(r));
        EXPECT_COUNTS(f, 1, 1, 0);
    }
}

TEST(EngineStatementBoundary, EventOrderIsBeginOperationsCommit) {
    Fixture f;
    f.setup();
    const Result r = f.run("INSERT INTO t VALUES (3,'c');");
    ASSERT_FALSE(std::holds_alternative<Error>(r));
    EXPECT_EQ(f.sh->eventsText(), "begin,insert,commit");
}

TEST(EngineStatementBoundary, SelectIsAlsoBracketed) {
    Fixture f;
    f.setup();
    const Result r = f.run("SELECT * FROM t;");
    ASSERT_TRUE(std::holds_alternative<RowSet>(r));
    EXPECT_EQ(f.sh->eventsText().substr(0, 6), "begin,");
    EXPECT_EQ(f.sh->events.back(), "commit");
}

TEST(EngineStatementBoundary, ExecutionFailureRollsBackAndReturnsError) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "insert";
    const Result r = f.run("INSERT INTO t VALUES (3,'c');");
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_EQ(std::get<Error>(r).kind, ErrorKind::Internal);
    EXPECT_COUNTS(f, 1, 0, 1);
    EXPECT_EQ(f.sh->eventsText(), "begin,insert,rollback");
}

TEST(EngineStatementBoundary, SelectExecutionFailureRollsBack) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "scan";
    const Result r = f.run("SELECT * FROM t;");
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_COUNTS(f, 1, 0, 1);
}

TEST(EngineStatementBoundary, CommitFailureRollsBackAndReturnsErrorWithoutThrowing) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "commit";
    Result r;
    EXPECT_NO_THROW(r = f.run("INSERT INTO t VALUES (3,'c');"));
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_EQ(std::get<Error>(r).kind, ErrorKind::Internal);
    EXPECT_NE(std::get<Error>(r).message.find("injected failure in commit"), std::string::npos);
    EXPECT_COUNTS(f, 1, 1, 1);
    EXPECT_EQ(f.sh->eventsText(), "begin,insert,commit,rollback");
}

TEST(EngineStatementBoundary, CommitBadAllocAlsoBecomesErrorAndRollsBack) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "commit";
    f.sh->throwBadAlloc = true;
    Result r;
    EXPECT_NO_THROW(r = f.run("INSERT INTO t VALUES (3,'c');"));
    EXPECT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_COUNTS(f, 1, 1, 1);
}

TEST(EngineStatementBoundary, BeginFailureRollsBackAndNeverCommits) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "begin";
    Result r;
    EXPECT_NO_THROW(r = f.run("INSERT INTO t VALUES (3,'c');"));
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_COUNTS(f, 1, 0, 1);
    EXPECT_EQ(f.sh->eventsText(), "begin,rollback"); // naredba se uopće nije izvršila
}

TEST(EngineStatementBoundary, BeginBadAllocBecomesError) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "begin";
    f.sh->throwBadAlloc = true;
    Result r;
    EXPECT_NO_THROW(r = f.run("SELECT * FROM t;"));
    EXPECT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_COUNTS(f, 1, 0, 1);
}

TEST(EngineStatementBoundary, SemanticErrorNeverTouchesStorage) {
    Fixture f;
    f.setup();
    for (const char* sql :
         {"SELECT * FROM nope;", "SELECT nocol FROM t;", "INSERT INTO t VALUES (1,2,3);",
          "CREATE TABLE t (x INTEGER);", "DROP TABLE nope;", "UPDATE t SET nocol=1;"}) {
        SCOPED_TRACE(sql);
        const Result r = f.run(sql);
        EXPECT_TRUE(std::holds_alternative<Error>(r));
        EXPECT_COUNTS(f, 0, 0, 0);
        EXPECT_TRUE(f.sh->events.empty());
    }
}

TEST(EngineStatementBoundary, ParseErrorNeverTouchesStorage) {
    Fixture f;
    f.setup();
    for (const char* sql :
         {"SELEC * FROM t;", "SELECT FROM;", "INSERT INTO;", "", "CREATE TABLE ("}) {
        SCOPED_TRACE(sql);
        const Result r = f.run(sql);
        EXPECT_TRUE(std::holds_alternative<Error>(r));
        EXPECT_COUNTS(f, 0, 0, 0);
    }
}

TEST(EngineStatementBoundary, ExplainNeverTouchesBoundaries) {
    Fixture f;
    f.setup();
    f.sh->reset();
    const auto plan = f.engine.explain("SELECT * FROM t WHERE id = 1;");
    EXPECT_TRUE(std::holds_alternative<std::string>(plan));
    const auto dml = f.engine.explain("DELETE FROM t WHERE id = 1;");
    EXPECT_FALSE(std::holds_alternative<Error>(dml));
    const auto bad = f.engine.explain("SELECT * FROM nope;");
    EXPECT_TRUE(std::holds_alternative<Error>(bad));
    EXPECT_COUNTS(f, 0, 0, 0);
}

TEST(EngineStatementBoundary, FailedStatementDoesNotBreakNextStatement) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "commit";
    EXPECT_TRUE(std::holds_alternative<Error>(f.run("INSERT INTO t VALUES (3,'c');")));
    f.sh->throwIn.clear();
    const Result r = f.run("SELECT * FROM t;");
    EXPECT_TRUE(std::holds_alternative<RowSet>(r));
    EXPECT_COUNTS(f, 1, 1, 0);
}

TEST(EngineStatementBoundary, FailureInMiddleOfMultiRowDmlRollsBackOnce) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "update";
    const Result r = f.run("UPDATE t SET n='q';");
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_COUNTS(f, 1, 0, 1);
}

// ---- DDL commit točka (korak 11c.3): begin, <operacija>, persistCatalog, commit ----

TEST(EngineStatementBoundary, DdlEventSequenceIsBeginOpPersistCatalogCommit) {
    Fixture f;
    f.setup();
    struct Case {
        const char* sql;
        const char* events;
    };
    for (const Case& c :
         {Case{"CREATE TABLE u (a INTEGER);", "begin,createTable,persistCatalog,commit"},
          Case{"ALTER TABLE t ADD COLUMN extra INTEGER;", "begin,addColumn,persistCatalog,commit"},
          Case{"CREATE INDEX ix ON t(id) USING HASH;", "begin,createIndex,persistCatalog,commit"},
          Case{"DROP TABLE t;", "begin,dropTable,persistCatalog,commit"}}) {
        SCOPED_TRACE(c.sql);
        const Result r = f.run(c.sql);
        EXPECT_FALSE(std::holds_alternative<Error>(r));
        EXPECT_EQ(f.sh->eventsText(), c.events);
    }
}

TEST(EngineStatementBoundary, DropIfExistsOnMissingTableNeverCallsStorageOrPersistCatalog) {
    Fixture f;
    f.setup();
    const Result r = f.run("DROP TABLE IF EXISTS nope;");
    EXPECT_FALSE(std::holds_alternative<Error>(r));
    EXPECT_EQ(f.sh->eventsText(), "begin,commit");
}

TEST(EngineStatementBoundary, DropIfExistsOnExistingTablePersistsCatalog) {
    Fixture f;
    f.setup();
    const Result r = f.run("DROP TABLE IF EXISTS t;");
    EXPECT_FALSE(std::holds_alternative<Error>(r));
    EXPECT_EQ(f.sh->eventsText(), "begin,dropTable,persistCatalog,commit");
}

TEST(EngineStatementBoundary, SemanticDdlErrorsProduceNoEventsAtAll) {
    Fixture f;
    f.setup();
    for (const char* sql :
         {"CREATE TABLE t (x INTEGER);", "DROP TABLE nope;", "ALTER TABLE nope ADD COLUMN c TEXT;",
          "ALTER TABLE t ADD COLUMN id TEXT;", "CREATE INDEX ix ON nope(id) USING HASH;",
          "CREATE INDEX ix ON t(nocol) USING HASH;"}) {
        SCOPED_TRACE(sql);
        EXPECT_TRUE(std::holds_alternative<Error>(f.run(sql)));
        EXPECT_TRUE(f.sh->events.empty()) << f.sh->eventsText();
    }
}

TEST(EngineStatementBoundary, DmlNeverCallsPersistCatalog) {
    Fixture f;
    f.setup();
    for (const char* sql : {"INSERT INTO t VALUES (3,'c');", "UPDATE t SET n='z' WHERE id=1;",
                            "DELETE FROM t WHERE id=2;", "SELECT * FROM t;"}) {
        SCOPED_TRACE(sql);
        EXPECT_FALSE(std::holds_alternative<Error>(f.run(sql)));
        EXPECT_EQ(f.sh->eventsText().find("persistCatalog"), std::string::npos)
            << f.sh->eventsText();
    }
}

// Zamjena za raniji nalaz F2: pad persistCatalog-a (commit točke) ostavlja Catalog netaknut.
TEST(EngineStatementBoundary, CreateTableWithFailedPersistCatalogLeavesNoTableInCatalog) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "persistCatalog";
    const Result r = f.run("CREATE TABLE u (a INTEGER);");
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_EQ(std::get<Error>(r).kind, ErrorKind::Internal);
    EXPECT_EQ(f.sh->eventsText(), "begin,createTable,persistCatalog,rollback");
    EXPECT_EQ(f.engine.tables(), std::vector<std::string>{"t"});
    EXPECT_TRUE(std::holds_alternative<Error>(f.engine.describe("u")));
    f.sh->throwIn.clear();
    EXPECT_TRUE(std::holds_alternative<Error>(f.run("SELECT * FROM u;")));
}

TEST(EngineStatementBoundary, DropTableWithFailedPersistCatalogKeepsTableInCatalog) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "persistCatalog";
    const Result r = f.run("DROP TABLE t;");
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_EQ(f.sh->eventsText(), "begin,dropTable,persistCatalog,rollback");
    EXPECT_EQ(f.engine.tables(), std::vector<std::string>{"t"});
    EXPECT_TRUE(std::holds_alternative<TableInfo>(f.engine.describe("t")));
}

TEST(EngineStatementBoundary, AlterWithFailedPersistCatalogKeepsOldColumns) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "persistCatalog";
    const Result r = f.run("ALTER TABLE t ADD COLUMN extra INTEGER;");
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_EQ(f.sh->eventsText(), "begin,addColumn,persistCatalog,rollback");
    const auto info = f.engine.describe("t");
    ASSERT_TRUE(std::holds_alternative<TableInfo>(info));
    const std::vector<ColumnInfo> expected{{"id", Type::Integer}, {"n", Type::Text}};
    EXPECT_EQ(std::get<TableInfo>(info).columns, expected);
}

TEST(EngineStatementBoundary, CreateIndexWithFailedPersistCatalogLeavesNoIndexInCatalog) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "persistCatalog";
    const Result r = f.run("CREATE INDEX ix ON t(id) USING HASH;");
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_EQ(f.sh->eventsText(), "begin,createIndex,persistCatalog,rollback");
    const auto info = f.engine.describe("t");
    ASSERT_TRUE(std::holds_alternative<TableInfo>(info));
    EXPECT_TRUE(std::get<TableInfo>(info).indexes.empty());
}

TEST(EngineStatementBoundary, PersistCatalogBadAllocAlsoBecomesErrorAndKeepsCatalog) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "persistCatalog";
    f.sh->throwBadAlloc = true;
    Result r;
    EXPECT_NO_THROW(r = f.run("CREATE TABLE u (a INTEGER);"));
    EXPECT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_EQ(f.sh->eventsText(), "begin,createTable,persistCatalog,rollback");
    EXPECT_EQ(f.engine.tables(), std::vector<std::string>{"t"});
}

// Zaključava da se Catalog NE vraća nakon commit točke: commitStatement() poslije uspješnog
// persistCatalog-a može pasti (npr. fsync), ali je DDL na disku, pa memorija mora s njim
// ostati usklađena. Povrat bi razišao Catalog u memoriji i catalog.bin.
TEST(EngineStatementBoundary, CommitFailureAfterCatalogPersistKeepsCommittedCatalog) {
    Fixture f;
    f.setup();
    f.sh->throwIn = "commit";
    const Result r = f.run("CREATE TABLE u (a INTEGER);");
    ASSERT_TRUE(std::holds_alternative<Error>(r));
    EXPECT_EQ(f.sh->eventsText(), "begin,createTable,persistCatalog,commit,rollback");
    const std::vector<std::string> expected{"t", "u"};
    EXPECT_EQ(f.engine.tables(), expected);

    // Isto za DROP: commit pada nakon persista, tablice nema.
    f.sh->throwIn = "commit";
    ASSERT_TRUE(std::holds_alternative<Error>(f.run("DROP TABLE t;")));
    EXPECT_EQ(f.engine.tables(), std::vector<std::string>{"u"});
}

} // namespace

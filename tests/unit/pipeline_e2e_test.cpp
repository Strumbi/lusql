// Prijenos iz faze 8 (faza 9, korak 9c): nema keša planova.
//
// VAŽNO: ovo je dokaz NA RAZINI KOMPONENTI. Svaki poziv runSql/planSql ponovno prolazi
// parse -> bind -> plan nad trenutnim Catalogom. Pravi dokaz kroz Engine::execute dolazi u fazi 10.

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "pipeline_test_util.h"
#include "planner_test_util.h"
#include "storage_doubles.h"
#include "storage_factory.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

using Rows = std::vector<std::string>;

// Korak 11c.6: nad InMemoryStorage i PersistentStorage (pool 16), oba omotana CountingStorage.
class PipelineE2e : public ::testing::TestWithParam<StorageKind> {
  protected:
    void SetUp() override { loadFixture14(cat, st); }
    Rows rows(std::string_view sql) { return rowsOf(cat, st, sql); }

    TempDir dir_; // prvi član: uništava se zadnji
    Catalog cat;
    CountingStorage st{makeStorage(GetParam(), dir_)};
};
INSTANTIATE_TEST_SUITE_P(Storages, PipelineE2e,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

TEST_P(PipelineE2e, SameSqlTextGetsIndexScanAfterCreateIndexWithSameRows) {
    const char* sql = "SELECT * FROM users WHERE name = 'Ada'";
    const Planned before = planSql(cat, sql);
    EXPECT_NE(before.print().find("SeqScan"), std::string::npos) << before.print();
    EXPECT_NE(before.print().find("Filter"), std::string::npos) << before.print();
    EXPECT_EQ(before.print().find("IndexScan"), std::string::npos) << before.print();
    const Rows rowsBefore = rows(sql);
    ASSERT_EQ(rowsBefore, (Rows{"1|'Ada'|30|10"}));

    runSql(cat, st, "CREATE INDEX idx_users_name ON users(name) USING HASH");

    const Planned after = planSql(cat, sql);
    EXPECT_NE(after.print().find("IndexScan"), std::string::npos) << after.print();
    EXPECT_EQ(rows(sql), rowsBefore);
}

TEST_P(PipelineE2e, SameSqlTextSeesNewColumnAfterAlter) {
    const auto first = selectOf(runSql(cat, st, "SELECT * FROM users"));
    EXPECT_EQ(first.columns.size(), 4u);
    runSql(cat, st, "ALTER TABLE users ADD COLUMN email TEXT");
    const auto second = selectOf(runSql(cat, st, "SELECT * FROM users"));
    ASSERT_EQ(second.columns.size(), 5u);
    EXPECT_EQ(second.columns[4], "email");
    ASSERT_EQ(second.rows.size(), 4u);
    for (const Row& r : second.rows) {
        ASSERT_EQ(r.size(), 5u);
        EXPECT_TRUE(isNull(r[4]));
    }
}

TEST_P(PipelineE2e, SameSqlTextFailsAfterDropAndRecreateWithoutColumn) {
    EXPECT_EQ(rows("SELECT name FROM users").size(), 4u);
    runSql(cat, st, "DROP TABLE users");
    runSql(cat, st, "CREATE TABLE users (id INTEGER)");
    ErrorKind k = ErrorKind::Parse;
    const std::string msg = errorOf(cat, st, "SELECT name FROM users", &k);
    EXPECT_EQ(k, ErrorKind::UnknownColumn);
    EXPECT_EQ(msg, "no such column: name");
}

// Neuspjela naredba ne pročita nijedan red i ne promijeni nijedan redak (detalji: dml_atomicity).
TEST_P(PipelineE2e, FailedStatementReadsAndChangesNothing) {
    const Rows before = rows("SELECT * FROM users");
    st.resetCounters();
    ErrorKind k = ErrorKind::Parse;
    EXPECT_FALSE(errorOf(cat, st, "UPDATE users SET age = 'x' WHERE id = 1", &k).empty());
    EXPECT_EQ(k, ErrorKind::TypeMismatch);
    EXPECT_EQ(st.total(), 0u);
    EXPECT_EQ(rows("SELECT * FROM users"), before);
}

TEST_P(PipelineE2e, Fixture14BasicQueriesAfterPipelineLoad) {
    EXPECT_EQ(rows("SELECT * FROM users WHERE age <> 30"), (Rows{"3|'Cy'|40|20"}));
    EXPECT_EQ(rows("SELECT id FROM users WHERE age = NULL").size(), 0u);
    EXPECT_EQ(rows("SELECT id FROM users WHERE age IS NULL"), (Rows{"2"}));
}

} // namespace

#include <gtest/gtest.h>

#include <string>

#include "binder_test_util.h"

using namespace lusql;
using lusql::testutil::bindSql;
using lusql::testutil::makeFixtureCatalog;

namespace {

class BinderDdl : public ::testing::Test {
  protected:
    Catalog cat = makeFixtureCatalog();

    BinderDdl() { cat.createIndex("idx_users_id", "users", "id", IndexKind::Hash); }

    std::string print(const std::string& sql) { return bound::toString(*bindSql(cat, sql)); }

    // Provjerava ErrorKind i doslovan tekst, te da bind nije promijenio Catalog.
    void err(const std::string& sql, ErrorKind k, const std::string& msg) {
        const Catalog before = cat;
        testutil::expectErr(cat, sql, k, msg);
        EXPECT_EQ(cat, before) << sql;
    }
};

} // namespace

// ---- CREATE TABLE ----

TEST_F(BinderDdl, CreateTableCanonicalTypes) {
    const Catalog before = cat;
    EXPECT_EQ(print("CREATE TABLE t (a INTEGER, b varchar, c BOOLEAN, d bigint, e DOUBLE)"),
              "(CREATE TABLE t (a INTEGER) (b TEXT) (c BOOLEAN) (d INTEGER) (e DOUBLE))");
    EXPECT_EQ(cat, before);
    EXPECT_FALSE(cat.hasTable("t"));
}

TEST_F(BinderDdl, CreateTableExists) {
    err("CREATE TABLE users (x INTEGER)", ErrorKind::TableExists, "table already exists: users");
}

TEST_F(BinderDdl, CreateTableExistsIsCaseInsensitiveAndPrecedesTypeCheck) {
    err("CREATE TABLE USERS (x FOO)", ErrorKind::TableExists, "table already exists: USERS");
}

TEST_F(BinderDdl, CreateTableDuplicateColumnCaseInsensitive) {
    err("CREATE TABLE t (a INTEGER, A TEXT)", ErrorKind::DuplicateColumn, "duplicate column: A");
}

TEST_F(BinderDdl, CreateTableUnknownType) {
    err("CREATE TABLE t (a FOO)", ErrorKind::UnknownType, "unknown type: FOO");
}

TEST_F(BinderDdl, CreateTableErrorsAreReportedLeftToRight) {
    // Ponovljeno ime na stupcu 2 pobjeđuje njegov nepoznati tip.
    err("CREATE TABLE t (a INTEGER, a FOO)", ErrorKind::DuplicateColumn, "duplicate column: a");
    // Nepoznati tip na stupcu 1 pobjeđuje kasnije ponavljanje imena.
    err("CREATE TABLE t (a FOO, a INTEGER)", ErrorKind::UnknownType, "unknown type: FOO");
}

// ---- DROP TABLE ----

TEST_F(BinderDdl, DropTable) {
    const Catalog before = cat;
    EXPECT_EQ(print("DROP TABLE users"), "(DROP TABLE users)");
    EXPECT_EQ(cat, before);
    EXPECT_TRUE(cat.hasTable("users"));
}

TEST_F(BinderDdl, DropTableUsesSchemaSpelling) {
    EXPECT_EQ(print("DROP TABLE USERS"), "(DROP TABLE users)");
}

TEST_F(BinderDdl, DropTableMissing) {
    err("DROP TABLE nope", ErrorKind::UnknownTable, "no such table: nope");
}

TEST_F(BinderDdl, DropTableIfExistsMissingIsNoop) {
    auto stmt = bindSql(cat, "DROP TABLE IF EXISTS nope");
    EXPECT_EQ(bound::toString(*stmt), "(DROP TABLE nope NOOP)");
    ASSERT_EQ(stmt->kind(), bound::BoundStmtKind::DropTable);
    EXPECT_FALSE(stmt->as<bound::BoundDropTable>().exists);
}

TEST_F(BinderDdl, DropTableIfExistsPresent) {
    auto stmt = bindSql(cat, "DROP TABLE IF EXISTS users");
    EXPECT_EQ(bound::toString(*stmt), "(DROP TABLE users)");
    ASSERT_EQ(stmt->kind(), bound::BoundStmtKind::DropTable);
    EXPECT_TRUE(stmt->as<bound::BoundDropTable>().exists);
}

TEST_F(BinderDdl, DropTableIfExistsMissingHasInvalidId) {
    auto stmt = bindSql(cat, "DROP TABLE IF EXISTS nope");
    ASSERT_EQ(stmt->kind(), bound::BoundStmtKind::DropTable);
    EXPECT_EQ(stmt->as<bound::BoundDropTable>().id, kInvalidTableId);
}

TEST_F(BinderDdl, DropTablePresentCarriesCatalogId) {
    const TableId usersId = cat.getTable("users").id;
    ASSERT_NE(usersId, kInvalidTableId);
    for (const char* sql : {"DROP TABLE users", "DROP TABLE IF EXISTS users", "DROP TABLE USERS"}) {
        auto stmt = bindSql(cat, sql);
        ASSERT_EQ(stmt->kind(), bound::BoundStmtKind::DropTable) << sql;
        EXPECT_EQ(stmt->as<bound::BoundDropTable>().id, usersId) << sql;
    }
    EXPECT_NE(bindSql(cat, "DROP TABLE cities")->as<bound::BoundDropTable>().id, usersId);
}

TEST_F(BinderDdl, DropTablePresentHasExistsTrue) {
    auto stmt = bindSql(cat, "DROP TABLE users");
    EXPECT_TRUE(stmt->as<bound::BoundDropTable>().exists);
}

// ---- ALTER TABLE ADD COLUMN ----

TEST_F(BinderDdl, AlterAddColumn) {
    const Catalog before = cat;
    EXPECT_EQ(print("ALTER TABLE users ADD COLUMN email TEXT"),
              "(ALTER TABLE users ADD COLUMN (email TEXT))");
    EXPECT_EQ(cat, before);
    EXPECT_EQ(cat.findTable("users")->columns.size(), 4u);
}

TEST_F(BinderDdl, AlterTableMissingPrecedesTypeCheck) {
    err("ALTER TABLE nope ADD COLUMN x FOO", ErrorKind::UnknownTable, "no such table: nope");
}

TEST_F(BinderDdl, AlterDuplicateColumnPrecedesTypeCheck) {
    err("ALTER TABLE users ADD COLUMN AGE FOO", ErrorKind::DuplicateColumn,
        "duplicate column: AGE");
}

TEST_F(BinderDdl, AlterUnknownType) {
    err("ALTER TABLE users ADD COLUMN x FOO", ErrorKind::UnknownType, "unknown type: FOO");
}

// ---- CREATE INDEX ----

TEST_F(BinderDdl, CreateIndexBindsColumnPosition) {
    EXPECT_EQ(print("CREATE INDEX i ON users(age) USING BTREE"),
              "(CREATE INDEX i ON users (#0.2) USING BTREE)");
    auto stmt = bindSql(cat, "CREATE INDEX i ON users(age) USING BTREE");
    ASSERT_EQ(stmt->kind(), bound::BoundStmtKind::CreateIndex);
    const auto& ci = stmt->as<bound::BoundCreateIndex>();
    EXPECT_EQ(ci.column, 2u);
    EXPECT_EQ(ci.indexKind, IndexKind::BTree);
    EXPECT_EQ(ci.index, "i");
}

TEST_F(BinderDdl, CreateIndexColumnCaseInsensitiveOnOtherTable) {
    EXPECT_EQ(print("CREATE INDEX i ON cities(NAME) USING hash"),
              "(CREATE INDEX i ON cities (#0.1) USING HASH)");
    auto stmt = bindSql(cat, "CREATE INDEX i ON cities(NAME) USING hash");
    const auto& ci = stmt->as<bound::BoundCreateIndex>();
    EXPECT_EQ(ci.column, 1u);
    EXPECT_EQ(ci.indexKind, IndexKind::Hash);
}

TEST_F(BinderDdl, CreateIndexMissingTable) {
    err("CREATE INDEX i ON nope(foo) USING HASH", ErrorKind::UnknownTable, "no such table: nope");
}

TEST_F(BinderDdl, CreateIndexMissingColumnPrecedesNameCheck) {
    err("CREATE INDEX idx_users_id ON users(foo) USING HASH", ErrorKind::UnknownColumn,
        "no such column: foo");
}

TEST_F(BinderDdl, CreateIndexNameIsGlobalAndCaseInsensitive) {
    err("CREATE INDEX IDX_USERS_ID ON cities(id) USING HASH", ErrorKind::IndexExists,
        "index already exists: IDX_USERS_ID");
}

TEST_F(BinderDdl, CreateIndexSameNameDifferentMethodStillExists) {
    err("CREATE INDEX idx_users_id ON users(id) USING BTREE", ErrorKind::IndexExists,
        "index already exists: idx_users_id");
}

// ---- Binder ne mijenja Catalog ----

TEST_F(BinderDdl, SuccessfulDdlBindsDoNotMutateCatalog) {
    const Catalog before = cat;
    for (const char* sql :
         {"CREATE TABLE t (a INTEGER)", "DROP TABLE users", "DROP TABLE IF EXISTS nope",
          "ALTER TABLE users ADD COLUMN e TEXT", "CREATE INDEX i ON users(age) USING BTREE"}) {
        EXPECT_NO_THROW(bindSql(cat, sql)) << sql;
        EXPECT_EQ(cat, before) << sql;
    }
}

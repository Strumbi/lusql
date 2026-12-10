// Engine::persistent (korak 11c.5): puni ciklus pokretanja nad pravim direktorijem baze.
// Redoslijed: PersistentStorage::open -> deserialize ili početni persistCatalog -> removeOrphans ->
// attachTable -> createIndex. Svaka instanca se uništava prije sljedećeg otvaranja (flock).
#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "catalog/catalog.h"
#include "engine_test_util.h"
#include "lusql/engine.h"
#include "lusql/error.h"
#include "storage/db_dir.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

namespace fs = std::filesystem;

std::unique_ptr<Engine> openDb(const fs::path& dir, std::size_t pool = 256) {
    PersistentOptions o;
    o.poolPages = pool;
    return std::make_unique<Engine>(Engine::persistent(dir.string(), o));
}

template <class F> std::string errorOf(F&& f) {
    try {
        f();
    } catch (const LusqlError& e) {
        return e.what();
    }
    return "<no error>";
}

TableInfo describe(const Engine& e, std::string_view table) {
    auto r = e.describe(table);
    if (const auto* t = std::get_if<TableInfo>(&r))
        return *t;
    ADD_FAILURE() << "describe(" << table << "): " << std::get<Error>(r).message;
    return {};
}

void exec(Engine& e, const std::string& sql) {
    const Result r = e.execute(sql);
    ASSERT_FALSE(std::holds_alternative<Error>(r)) << sql << " -> " << describeResult(r);
}

class EnginePersistentOpen : public ::testing::Test {
  protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        std::string name = info->name();
        for (char& c : name) {
            if (c == '/')
                c = '_';
        }
        dir_ = fs::temp_directory_path() / ("lusql_epo_" + std::to_string(::getpid()) + "_" + name);
        std::error_code ec;
        fs::remove_all(dir_, ec);
        fs::create_directories(dir_);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }
    fs::path dir_;
};

TEST_F(EnginePersistentOpen, NewDatabaseWritesCatalogAndReopensEmpty) {
    {
        auto e = openDb(dir_);
        EXPECT_TRUE(fs::exists(dir_ / dbdir::kCatalogFile));
        EXPECT_TRUE(e->tables().empty());
    }
    auto e = openDb(dir_);
    EXPECT_TRUE(e->tables().empty());
    EXPECT_TRUE(e->storageStats().pool.has_value());
}

TEST_F(EnginePersistentOpen, NewDatabaseInMissingNestedDirectory) {
    const fs::path nested = dir_ / "x" / "y";
    auto e = openDb(nested);
    EXPECT_TRUE(fs::exists(nested / dbdir::kCatalogFile));
}

TEST_F(EnginePersistentOpen, TablesRowsAndIndexesSurviveReopen) {
    {
        auto e = openDb(dir_);
        loadFixture(*e);
    }
    auto e = openDb(dir_);
    EXPECT_EQ(e->tables(), (std::vector<std::string>{"cities", "orders", "users"}));
    const auto info = describe(*e, "users");
    ASSERT_EQ(info.indexes.size(), 2u);
    EXPECT_EQ(info.indexes[0], (IndexInfo{"idx_users_id", "id", "HASH"}));
    EXPECT_EQ(info.indexes[1], (IndexInfo{"idx_users_age", "age", "BTREE"}));

    // Zahtjev §15: indeksirani upit nakon restarta daje isti rezultat kao puni scan.
    Engine ref = makeFixtureEngineWithoutIndexes(); // isti podaci, bez indeksa => SeqScan
    for (const char* q :
         {"SELECT * FROM users WHERE id = 1000", "SELECT * FROM users WHERE id = 1",
          "SELECT * FROM users WHERE id = 999", "SELECT * FROM users WHERE age = 30",
          "SELECT * FROM users WHERE age > 30", "SELECT * FROM users WHERE age <= 30",
          "SELECT * FROM users WHERE age <> 30", "SELECT * FROM users WHERE age = NULL",
          "SELECT * FROM users",
          "SELECT u.name, o.total FROM users u JOIN orders o ON u.id = o.user_id"}) {
        SCOPED_TRACE(q);
        EXPECT_EQ(sorted(select(*e, q)), sorted(select(ref, q)));
    }
    EXPECT_EQ(textOf(e->explain("SELECT * FROM users WHERE id = 1000")),
              "IndexScan(users, idx_users_id, id = 1000)\n");
    EXPECT_EQ(textOf(ref.explain("SELECT * FROM users WHERE id = 1000")),
              "SeqScan(users) + Filter\n");
    EXPECT_EQ(select(*e, "SELECT name FROM users WHERE id = 1000"),
              (std::vector<std::string>{"'Zoe'"}));
    // NULL nije u indeksu: age <> 30 ne vraća NULL redak (Ben).
    EXPECT_EQ(select(*e, "SELECT name FROM users WHERE age <> 30"),
              (std::vector<std::string>{"'Cy'"}));
}

TEST_F(EnginePersistentOpen, MutationsAfterReopenKeepIndexesInSyncAcrossAnotherReopen) {
    {
        auto e = openDb(dir_);
        loadFixture(*e);
    }
    {
        auto e = openDb(dir_);
        exec(*e, "INSERT INTO users VALUES (5,'Eve',50,10);");
        exec(*e, "DELETE FROM users WHERE id = 2;");
        exec(*e, "UPDATE users SET age = 31 WHERE id = 1;");
    }
    auto e = openDb(dir_);
    EXPECT_EQ(select(*e, "SELECT name FROM users WHERE id = 5"),
              (std::vector<std::string>{"'Eve'"}));
    EXPECT_TRUE(select(*e, "SELECT name FROM users WHERE id = 2").empty());
    EXPECT_EQ(select(*e, "SELECT name FROM users WHERE age = 31"),
              (std::vector<std::string>{"'Ada'"}));
    EXPECT_TRUE(select(*e, "SELECT name FROM users WHERE age = 30 AND id = 1").empty());
    EXPECT_EQ(select(*e, "SELECT id FROM users").size(), 4u); // 4 - 1 + 1
}

TEST_F(EnginePersistentOpen, FailedStatementLeavesNothingAfterReopen) {
    {
        auto e = openDb(dir_);
        exec(*e, "CREATE TABLE t (a INTEGER, b TEXT);");
        exec(*e, "INSERT INTO t VALUES (1,'x'),(2,'y');");
        const Result r = e->execute("INSERT INTO t VALUES (3,'z'),('bad','w');");
        EXPECT_TRUE(std::holds_alternative<Error>(r));
    }
    auto e = openDb(dir_);
    EXPECT_EQ(sorted(select(*e, "SELECT a FROM t")), (std::vector<std::string>{"1", "2"}));
}

TEST_F(EnginePersistentOpen, PoolOfSevenPagesIsRejectedAndEightWorks) {
    const std::string msg = errorOf([&] { (void)openDb(dir_, 7); });
    EXPECT_NE(msg.find("at least 8"), std::string::npos) << msg;
    // Neuspjelo otvaranje ne ostavlja zaključanu bazu.
    EXPECT_NO_THROW({ auto e = openDb(dir_, 8); });
}

TEST_F(EnginePersistentOpen, OrphanTableFileIsRemovedAtOpen) {
    {
        auto e = openDb(dir_);
        exec(*e, "CREATE TABLE t (a INTEGER);");
        exec(*e, "INSERT INTO t VALUES (1);");
    }
    {
        std::ofstream(dir_ / "99.tbl") << "junk";
        std::ofstream(dir_ / "7.tbl") << "junk";
    }
    auto e = openDb(dir_);
    EXPECT_FALSE(fs::exists(dir_ / "99.tbl"));
    EXPECT_FALSE(fs::exists(dir_ / "7.tbl"));
    EXPECT_TRUE(fs::exists(dir_ / "1.tbl"));
    EXPECT_EQ(select(*e, "SELECT a FROM t"), (std::vector<std::string>{"1"}));
}

TEST_F(EnginePersistentOpen, DroppedTableStaysDroppedAfterReopen) {
    {
        auto e = openDb(dir_);
        exec(*e, "CREATE TABLE t (a INTEGER);");
        exec(*e, "INSERT INTO t VALUES (1);");
        exec(*e, "DROP TABLE t;");
    }
    auto e = openDb(dir_);
    EXPECT_TRUE(e->tables().empty());
    EXPECT_TRUE(dbdir::listTableFiles(dir_).empty());
}

TEST_F(EnginePersistentOpen, CorruptCatalogIsReportedAsCorrupt) {
    {
        auto e = openDb(dir_);
        exec(*e, "CREATE TABLE t (a INTEGER);");
    }
    const fs::path cat = dir_ / dbdir::kCatalogFile;
    const auto bytes = *dbdir::readFile(cat);
    ASSERT_GT(bytes.size(), 4u);

    {
        std::ofstream f(cat, std::ios::binary | std::ios::trunc);
        f << "this is not a catalog";
    }
    EXPECT_THROW((void)openDb(dir_), CorruptError);

    {
        std::ofstream f(cat, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size() / 2));
    }
    EXPECT_THROW((void)openDb(dir_), CorruptError);

    {
        std::ofstream f(cat, std::ios::binary | std::ios::trunc); // prazan catalog.bin
    }
    EXPECT_THROW((void)openDb(dir_), CorruptError);

    // Oštećen catalog ne smije ostaviti zaključanu bazu.
    {
        std::ofstream f(cat, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
    }
    auto e = openDb(dir_);
    EXPECT_EQ(e->tables(), std::vector<std::string>{"t"});
}

TEST_F(EnginePersistentOpen, TableFilesWithoutCatalogAreCorrupt) {
    std::ofstream(dir_ / "1.tbl") << "";
    EXPECT_THROW((void)openDb(dir_), CorruptError);
}

TEST_F(EnginePersistentOpen, AddColumnSurvivesReopenOldRowsReadAsNull) {
    {
        auto e = openDb(dir_);
        exec(*e, "CREATE TABLE t (a INTEGER);");
        exec(*e, "INSERT INTO t VALUES (1),(2);");
        exec(*e, "ALTER TABLE t ADD COLUMN extra TEXT;");
        exec(*e, "INSERT INTO t VALUES (3,'new');");
    }
    auto e = openDb(dir_);
    EXPECT_EQ(describe(*e, "t").columns.size(), 2u);
    EXPECT_EQ(sorted(select(*e, "SELECT a, extra FROM t")),
              (std::vector<std::string>{"1|NULL", "2|NULL", "3|'new'"}));
    EXPECT_EQ(select(*e, "SELECT a FROM t WHERE extra = 'new'"), (std::vector<std::string>{"3"}));
    EXPECT_TRUE(select(*e, "SELECT a FROM t WHERE extra = NULL").empty());
}

TEST_F(EnginePersistentOpen, SecondOpenWhileFirstIsAliveIsLockedThenSucceeds) {
    auto first = openDb(dir_);
    exec(*first, "CREATE TABLE t (a INTEGER);");
    const std::string msg = errorOf([&] { (void)openDb(dir_); });
    EXPECT_NE(msg.find("is locked by another process"), std::string::npos) << msg;
    // Prvi nastavlja raditi netaknut.
    exec(*first, "INSERT INTO t VALUES (1);");
    first.reset();
    auto second = openDb(dir_);
    EXPECT_EQ(select(*second, "SELECT a FROM t"), (std::vector<std::string>{"1"}));
}

TEST_F(EnginePersistentOpen, MovedEngineKeepsTheLockAndDestroyingItReleasesIt) {
    std::unique_ptr<Engine> holder;
    {
        Engine e = Engine::persistent(dir_.string());
        holder = std::make_unique<Engine>(std::move(e));
    }
    EXPECT_NE(errorOf([&] { (void)openDb(dir_); }).find("locked"), std::string::npos);
    holder.reset();
    EXPECT_NO_THROW({ auto e = openDb(dir_); });
}

// Pool nikad ne prelazi kapacitet, a podaci su desetak puta veći od njega.
TEST_F(EnginePersistentOpen, SmallPoolWithDataMuchLargerThanPoolAfterReopen) {
    constexpr std::size_t kPool = 8;
    const std::string pad(500, 'p');
    {
        auto e = openDb(dir_, kPool);
        exec(*e, "CREATE TABLE big (id INTEGER, v TEXT);");
        exec(*e, "CREATE INDEX ix_big ON big(id) USING BTREE;");
        for (int batch = 0; batch < 20; ++batch) {
            std::string sql = "INSERT INTO big VALUES ";
            for (int i = 0; i < 50; ++i) {
                const int id = batch * 50 + i;
                sql += std::string(i ? "," : "") + "(" + std::to_string(id) + ",'" + pad + "')";
            }
            exec(*e, sql + ";");
        }
    }
    EXPECT_GE(fs::file_size(dir_ / "1.tbl") / 4096, 10 * kPool);
    auto e = openDb(dir_, kPool);
    EXPECT_EQ(select(*e, "SELECT id FROM big").size(), 1000u);
    EXPECT_EQ(select(*e, "SELECT id FROM big WHERE id = 777"), (std::vector<std::string>{"777"}));
    EXPECT_EQ(sorted(select(*e, "SELECT id FROM big WHERE id >= 995")).size(), 5u);
    const auto stats = e->storageStats();
    ASSERT_TRUE(stats.pool.has_value());
    EXPECT_EQ(stats.pool->capacity, kPool);
    EXPECT_LE(stats.pool->maxResident, kPool);
    EXPECT_GT(stats.pool->evictions, 0u);
}

} // namespace

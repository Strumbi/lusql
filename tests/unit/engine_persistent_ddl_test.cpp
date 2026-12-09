// DDL kroz Engine nad pravim PersistentStorage-om (korak 11c.3): commit točka je atomaran zapis
// cataloga, a neuspjeli zapis ne smije ostaviti "sablasnu" tablicu, stupac ni indeks u storageu.
// Bez pada procesa (to je tests/persistence/crash_test.cpp); kvar se ubacuje s LUSQL_FAIL_AT.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include <unistd.h>

#include "catalog/catalog.h"
#include "index/index.h"
#include "lusql/engine.h"
#include "lusql/error.h"
#include "storage/db_dir.h"
#include "storage/fault.h"
#include "storage/persistent_storage.h"

using namespace lusql;

namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

bool isError(const Result& r) {
    return std::holds_alternative<Error>(r);
}

std::string errorText(const Result& r) {
    return isError(r) ? std::get<Error>(r).message : std::string("<ok>");
}

class FailAt {
  public:
    explicit FailAt(const char* point) { ::setenv("LUSQL_FAIL_AT", point, 1); }
    ~FailAt() {
        ::unsetenv("LUSQL_FAIL_AT");
        // Poziv s nepostavljenom varijablom resetira brojač pogodaka (ugovor fault.h).
        try {
            fault::failPoint("reset");
        } catch (...) {
        }
    }
    FailAt(const FailAt&) = delete;
    FailAt& operator=(const FailAt&) = delete;
};

class EngineDdlPersistTest : public ::testing::Test {
  protected:
    void SetUp() override {
        ::unsetenv("LUSQL_FAIL_AT");
        ::unsetenv("LUSQL_CRASH_AT");
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        std::string name = std::string(info->test_suite_name()) + "_" + info->name();
        for (char& c : name) {
            if (c == '/')
                c = '_';
        }
        dir_ =
            fs::temp_directory_path() / ("lusql_engddl_" + std::to_string(::getpid()) + "_" + name);
        std::error_code ec;
        fs::remove_all(dir_, ec);
        fs::create_directories(dir_);
        auto storage = std::make_unique<PersistentStorage>(dir_);
        storage->recoverFromJournal();
        raw_ = storage.get();
        engine_ = std::make_unique<Engine>(std::move(storage));
    }
    void TearDown() override {
        ::unsetenv("LUSQL_FAIL_AT");
        engine_.reset();
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    Result run(const std::string& sql) { return engine_->execute(sql); }
    void exec(const std::string& sql) {
        const Result r = run(sql);
        ASSERT_FALSE(isError(r)) << sql << " -> " << errorText(r);
    }
    std::vector<Row> rows(const std::string& sql) {
        const Result r = run(sql);
        EXPECT_TRUE(std::holds_alternative<RowSet>(r)) << sql << " -> " << errorText(r);
        if (const auto* rs = std::get_if<RowSet>(&r))
            return rs->rows;
        return {};
    }

    fs::path catalogPath() const { return dir_ / dbdir::kCatalogFile; }
    Bytes catalogBytes() const {
        const auto b = dbdir::readFile(catalogPath());
        EXPECT_TRUE(b.has_value()) << "catalog.bin missing";
        return b.value_or(Bytes{});
    }
    TableId idOf(const std::string& name) const {
        const TableSchema* t = engine_->catalog().findTable(name);
        EXPECT_NE(t, nullptr) << name;
        return t != nullptr ? t->id : kInvalidTableId;
    }
    fs::path tblPath(const std::string& name) const {
        return dir_ / dbdir::tableFileName(idOf(name));
    }
    static std::string slurp(const fs::path& p) {
        std::ifstream f(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    }

    // Catalog na disku mora biti točno Catalog u memoriji.
    void expectDiskMatchesMemory() {
        const Bytes b = catalogBytes();
        EXPECT_EQ(Catalog::deserialize(b), engine_->catalog());
        EXPECT_EQ(b, engine_->catalog().serialize());
        EXPECT_FALSE(fs::exists(dir_ / dbdir::kCatalogTmpFile));
    }

    void seedTable() {
        exec("CREATE TABLE t (id INTEGER, n TEXT);");
        exec("INSERT INTO t VALUES (1,'a'),(2,'b'),(3,NULL);");
    }

    fs::path dir_;
    PersistentStorage* raw_ = nullptr; // vlasnik je engine_
    std::unique_ptr<Engine> engine_;
};

TEST_F(EngineDdlPersistTest, CatalogOnDiskEqualsMemoryAfterEverySuccessfulDdl) {
    exec("CREATE TABLE t (id INTEGER, n TEXT);");
    expectDiskMatchesMemory();
    exec("CREATE TABLE u (a INTEGER);");
    expectDiskMatchesMemory();
    exec("INSERT INTO t VALUES (1,'a'),(2,'b');");
    exec("ALTER TABLE t ADD COLUMN extra DOUBLE;");
    expectDiskMatchesMemory();
    exec("CREATE INDEX ix_id ON t(id) USING BTREE;");
    expectDiskMatchesMemory();
    exec("CREATE INDEX ix_n ON t(n) USING HASH;");
    expectDiskMatchesMemory();
    exec("DROP TABLE u;");
    expectDiskMatchesMemory();
    EXPECT_EQ(engine_->tables(), std::vector<std::string>{"t"});
    exec("DROP TABLE t;");
    expectDiskMatchesMemory();
    EXPECT_TRUE(engine_->tables().empty());
}

TEST_F(EngineDdlPersistTest, DropIfExistsOnMissingTableLeavesCatalogFileUntouched) {
    seedTable();
    const Bytes before = catalogBytes();
    exec("DROP TABLE IF EXISTS nope;");
    EXPECT_EQ(catalogBytes(), before);
}

TEST_F(EngineDdlPersistTest, FailedSemanticDdlLeavesCatalogFileUntouched) {
    seedTable();
    const Bytes before = catalogBytes();
    for (const char* sql :
         {"CREATE TABLE t (x INTEGER);", "DROP TABLE nope;", "ALTER TABLE t ADD COLUMN id TEXT;",
          "CREATE INDEX ix ON t(nocol) USING HASH;"}) {
        SCOPED_TRACE(sql);
        EXPECT_TRUE(isError(run(sql)));
        EXPECT_EQ(catalogBytes(), before);
    }
}

TEST_F(EngineDdlPersistTest, DmlDoesNotRewriteCatalog) {
    seedTable();
    const Bytes before = catalogBytes();
    exec("INSERT INTO t VALUES (4,'d');");
    exec("UPDATE t SET n='z' WHERE id=1;");
    exec("DELETE FROM t WHERE id=2;");
    EXPECT_EQ(catalogBytes(), before);
}

struct FailCase {
    const char* name;
    const char* sql;
};

class EngineDdlCatalogWriteFailure : public EngineDdlPersistTest,
                                     public ::testing::WithParamInterface<FailCase> {};

// Srž nalaza F1: kad zapis cataloga padne, ni storage ni Catalog ne smiju zadržati DDL, pa
// ponovljena ista naredba (bez kvara) mora uspjeti. Prije 11c.3 CREATE TABLE je ostavljao
// "sablasnu" tablicu pod istim id-em i ponovljena naredba je pucala.
TEST_P(EngineDdlCatalogWriteFailure, FailedCatalogWriteChangesNothingAndStatementCanBeRepeated) {
    seedTable();
    exec("CREATE INDEX ix_id ON t(id) USING BTREE;");
    const std::string sql = GetParam().sql;

    const Bytes diskBefore = catalogBytes();
    const Catalog memBefore = engine_->catalog();
    const auto tablesBefore = engine_->tables();
    const auto rowsBefore = rows("SELECT * FROM t;");
    const std::string tblBefore = slurp(tblPath("t"));
    ASSERT_EQ(rowsBefore.size(), 3u);

    {
        FailAt fail("catalog_write");
        const Result r = run(sql);
        ASSERT_TRUE(isError(r)) << sql;
        EXPECT_EQ(std::get<Error>(r).kind, ErrorKind::Internal);
    }

    EXPECT_EQ(catalogBytes(), diskBefore);
    EXPECT_EQ(engine_->catalog(), memBefore);
    EXPECT_EQ(engine_->tables(), tablesBefore);
    EXPECT_EQ(rows("SELECT * FROM t;"), rowsBefore); // podaci netaknuti (i širina redaka)
    EXPECT_EQ(slurp(tblPath("t")), tblBefore);
    EXPECT_FALSE(raw_->poisoned());
    EXPECT_FALSE(fs::exists(dir_ / dbdir::kJournalFile));
    EXPECT_FALSE(fs::exists(dir_ / dbdir::kCatalogTmpFile));
    // Nijedna nova datoteka tablice (CREATE TABLE ne stvara .tbl).
    EXPECT_EQ(dbdir::listTableFiles(dir_), std::vector<TableId>{idOf("t")});

    // Ponavljanje iste naredbe bez kvara mora uspjeti, a disk i memorija ostaju jednaki.
    const Result again = run(sql);
    EXPECT_FALSE(isError(again)) << sql << " -> " << errorText(again);
    expectDiskMatchesMemory();
    EXPECT_NE(catalogBytes(), diskBefore);
}

INSTANTIATE_TEST_SUITE_P(
    Ddl, EngineDdlCatalogWriteFailure,
    ::testing::Values(FailCase{"CreateTable", "CREATE TABLE u (a INTEGER);"},
                      FailCase{"DropTable", "DROP TABLE t;"},
                      FailCase{"AddColumn", "ALTER TABLE t ADD COLUMN extra TEXT;"},
                      FailCase{"CreateIndex", "CREATE INDEX ix_n ON t(n) USING HASH;"}),
    [](const ::testing::TestParamInfo<FailCase>& i) { return i.param.name; });

TEST_F(EngineDdlPersistTest, RepeatedCreateTableAfterFailedWriteIsUsableForInserts) {
    seedTable();
    {
        FailAt fail("catalog_write");
        EXPECT_TRUE(isError(run("CREATE TABLE u (a INTEGER, b TEXT);")));
    }
    EXPECT_EQ(engine_->describe("u").index(), 1u); // Error alternativa: tablice nema
    exec("CREATE TABLE u (a INTEGER, b TEXT);");
    exec("INSERT INTO u VALUES (1,'x'),(2,'y');");
    EXPECT_EQ(rows("SELECT * FROM u;").size(), 2u);
    EXPECT_EQ(idOf("u"), idOf("t") + 1); // id nije potrošen neuspjelim pokušajem
    expectDiskMatchesMemory();
}

TEST_F(EngineDdlPersistTest, FailedAddColumnKeepsOldWidthForInserts) {
    seedTable();
    {
        FailAt fail("catalog_write");
        EXPECT_TRUE(isError(run("ALTER TABLE t ADD COLUMN extra TEXT;")));
    }
    // Stara širina u storageu: INSERT s 2 vrijednosti prolazi, s 3 ne.
    exec("INSERT INTO t VALUES (9,'q');");
    EXPECT_TRUE(isError(run("INSERT INTO t VALUES (10,'r','s');")));
    EXPECT_EQ(rows("SELECT * FROM t;").front().size(), 2u);
}

TEST_F(EngineDdlPersistTest, FailedCreateIndexLeavesNameFreeAndIndexesInSync) {
    seedTable();
    {
        FailAt fail("catalog_write");
        EXPECT_TRUE(isError(run("CREATE INDEX ix ON t(id) USING HASH;")));
    }
    EXPECT_THROW(raw_->index(idOf("t"), "ix"), InternalError);
    exec("CREATE INDEX ix ON t(id) USING HASH;");
    const Index& ix = raw_->index(idOf("t"), "ix");
    EXPECT_EQ(ix.entryCount(), 3u);
    EXPECT_EQ(ix.lookup(makeInt(2)).size(), 1u);
}

TEST_F(EngineDdlPersistTest, FailedDropKeepsFileRowsAndIndexes) {
    seedTable();
    exec("CREATE INDEX ix_id ON t(id) USING BTREE;");
    const auto before = rows("SELECT * FROM t;");
    {
        FailAt fail("catalog_write");
        EXPECT_TRUE(isError(run("DROP TABLE t;")));
    }
    EXPECT_TRUE(fs::exists(tblPath("t")));
    EXPECT_EQ(rows("SELECT * FROM t;"), before);
    EXPECT_EQ(raw_->index(idOf("t"), "ix_id").entryCount(), 3u);
    exec("INSERT INTO t VALUES (4,'d');");
    EXPECT_EQ(raw_->index(idOf("t"), "ix_id").entryCount(), 4u);
}

TEST_F(EngineDdlPersistTest, CreateTableDoesNotCreateTblFileButFirstInsertDoes) {
    exec("CREATE TABLE t (id INTEGER, n TEXT);");
    EXPECT_FALSE(fs::exists(tblPath("t")));
    EXPECT_TRUE(dbdir::listTableFiles(dir_).empty());
    exec("INSERT INTO t VALUES (1,'a');");
    EXPECT_TRUE(fs::exists(tblPath("t")));
}

TEST_F(EngineDdlPersistTest, AddColumnAndCreateIndexDoNotChangeTblBytesAndDropRemovesFile) {
    seedTable();
    const std::string original = slurp(tblPath("t"));
    ASSERT_FALSE(original.empty());
    exec("ALTER TABLE t ADD COLUMN extra TEXT;");
    EXPECT_EQ(slurp(tblPath("t")), original);
    exec("CREATE INDEX ix_id ON t(id) USING BTREE;");
    EXPECT_EQ(slurp(tblPath("t")), original);
    // Stari retci su dopunjeni NULL-om bez prepisivanja datoteke.
    const auto all = rows("SELECT * FROM t;");
    ASSERT_EQ(all.size(), 3u);
    for (const Row& r : all) {
        ASSERT_EQ(r.size(), 3u);
        EXPECT_TRUE(isNull(r[2]));
    }
    const fs::path file = tblPath("t");
    exec("DROP TABLE t;");
    EXPECT_FALSE(fs::exists(file));
    EXPECT_TRUE(dbdir::listTableFiles(dir_).empty());
    EXPECT_FALSE(fs::exists(dir_ / dbdir::kJournalFile));
}

TEST_F(EngineDdlPersistTest, DropEmptyTableWithoutFileSucceeds) {
    exec("CREATE TABLE t (id INTEGER);");
    ASSERT_FALSE(fs::exists(tblPath("t")));
    exec("DROP TABLE t;");
    expectDiskMatchesMemory();
    EXPECT_TRUE(engine_->tables().empty());
}

} // namespace

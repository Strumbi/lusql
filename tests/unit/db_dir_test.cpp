// Testovi direktorija baze (korak 11a.1).
#include "storage/db_dir.h"

#include "lusql/error.h"

#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace lusql {
namespace {

namespace fs = std::filesystem;

class DbDirTest : public ::testing::Test {
  protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        root_ = fs::temp_directory_path() /
                ("lusql_dbdir_" + std::to_string(::getpid()) + "_" + info->name());
        fs::remove_all(root_);
        fs::create_directories(root_);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(root_, ec);
    }
    void touch(const std::string& name, const std::string& content = "") {
        std::ofstream f(root_ / name, std::ios::binary);
        f << content;
    }
    fs::path root_;
};

TEST_F(DbDirTest, CreatesMissingDirectoryIncludingParents) {
    const fs::path d = root_ / "a" / "b" / "db";
    EXPECT_FALSE(fs::exists(d));
    EXPECT_EQ(dbdir::openOrCreate(d), d);
    EXPECT_TRUE(fs::is_directory(d));
}

TEST_F(DbDirTest, ExistingDirectoryIsAccepted) {
    EXPECT_EQ(dbdir::openOrCreate(root_), root_);
    EXPECT_TRUE(fs::is_directory(root_));
}

TEST_F(DbDirTest, PathThatIsAFileIsInternalError) {
    touch("plain");
    try {
        dbdir::openOrCreate(root_ / "plain");
        FAIL() << "očekivana iznimka";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
    }
}

TEST(DbDirNames, Constants) {
    EXPECT_EQ(dbdir::kCatalogFile, "catalog.bin");
    EXPECT_EQ(dbdir::kCatalogTmpFile, "catalog.tmp");
    EXPECT_EQ(dbdir::kJournalFile, "journal");
    EXPECT_EQ(dbdir::kLockFile, "lock");
    EXPECT_EQ(dbdir::kTableSuffix, ".tbl");
}

TEST(DbDirNames, TableFileName) {
    EXPECT_EQ(dbdir::tableFileName(1), "1.tbl");
    EXPECT_EQ(dbdir::tableFileName(42), "42.tbl");
    EXPECT_EQ(dbdir::tableFileName(4294967295u), "4294967295.tbl");
}

TEST(DbDirNames, TableIdFromFileNameAccepts) {
    EXPECT_EQ(dbdir::tableIdFromFileName("1.tbl"), std::optional<TableId>(1));
    EXPECT_EQ(dbdir::tableIdFromFileName("10.tbl"), std::optional<TableId>(10));
    EXPECT_EQ(dbdir::tableIdFromFileName("4294967295.tbl"), std::optional<TableId>(4294967295u));
}

TEST(DbDirNames, TableIdFromFileNameRejects) {
    for (const char* bad : {"0.tbl", "01.tbl", "x.tbl", "1.tbl.tmp", "4294967296.tbl", ".tbl",
                            "tbl", "", "1", "1.TBL", "-1.tbl", "+1.tbl", "1 .tbl", "1x.tbl",
                            "99999999999.tbl", "catalog.bin", "journal"}) {
        EXPECT_EQ(dbdir::tableIdFromFileName(bad), std::nullopt) << bad;
    }
}

TEST(DbDirNames, RoundTripWithFileName) {
    for (TableId id : {1u, 2u, 9u, 10u, 255u, 65536u, 4294967295u})
        EXPECT_EQ(dbdir::tableIdFromFileName(dbdir::tableFileName(id)), std::optional<TableId>(id));
}

TEST_F(DbDirTest, ListTableFilesIgnoresOthersAndIsAscending) {
    touch("10.tbl");
    touch("2.tbl");
    touch("1.tbl");
    touch("catalog.bin");
    touch("catalog.tmp");
    touch("journal");
    touch("lock");
    touch("0.tbl");
    touch("01.tbl");
    touch("x.tbl");
    touch("3.tbl.tmp");
    fs::create_directory(root_ / "sub");
    const std::vector<TableId> expect = {1, 2, 10};
    EXPECT_EQ(dbdir::listTableFiles(root_), expect);
}

TEST_F(DbDirTest, ListTableFilesEmptyDirectory) {
    EXPECT_TRUE(dbdir::listTableFiles(root_).empty());
}

TEST_F(DbDirTest, ListTableFilesMissingDirectoryIsInternal) {
    try {
        dbdir::listTableFiles(root_ / "nope");
        FAIL() << "očekivana iznimka";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
    }
}

TEST_F(DbDirTest, ReadFileMissingIsNullopt) {
    EXPECT_EQ(dbdir::readFile(root_ / "missing"), std::nullopt);
}

TEST_F(DbDirTest, ReadFileReturnsExactBytes) {
    const std::string content("a\0b\xff\n", 5);
    touch("f", content);
    const auto got = dbdir::readFile(root_ / "f");
    ASSERT_TRUE(got.has_value());
    EXPECT_EQ(std::string(got->begin(), got->end()), content);
}

TEST_F(DbDirTest, ReadFileEmptyAndLarge) {
    touch("empty");
    const auto e = dbdir::readFile(root_ / "empty");
    ASSERT_TRUE(e.has_value());
    EXPECT_TRUE(e->empty());
    // Veće od internog međuspremnika čitanja.
    touch("big", std::string(100000, 'z'));
    const auto b = dbdir::readFile(root_ / "big");
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(b->size(), 100000u);
}

TEST_F(DbDirTest, ReadFileOnDirectoryIsInternal) {
    // Čitanje direktorija nije "ne postoji" pa ne smije vratiti nullopt.
    try {
        const auto r = dbdir::readFile(root_);
        EXPECT_TRUE(false) << "očekivana iznimka, dobiveno " << (r ? "bajtovi" : "nullopt");
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
    }
}

TEST_F(DbDirTest, SyncDirSucceedsOnDirectoryAndThrowsOnMissing) {
    EXPECT_NO_THROW(dbdir::syncDir(root_));
    try {
        dbdir::syncDir(root_ / "nope");
        FAIL() << "očekivana iznimka";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
    }
}

} // namespace
} // namespace lusql

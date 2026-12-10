// PersistentStorage::open (korak 11c.5), storage razina, bez parsera i Enginea: flock, redoslijed
// otvaranja (openOrCreate -> flock -> removeStaleTmp -> catalog.bin -> replay), catalogBytes(),
// removeOrphans(). Torn-extension s pravim journalom je u tests/persistence/crash_test.cpp.
#include "storage/persistent_storage.h"

#include "lusql/error.h"
#include "storage/db_dir.h"

#include <gtest/gtest.h>

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

extern char** environ;

namespace lusql {
namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

void touchFile(const fs::path& p, const std::string& content = "x") {
    std::ofstream f(p, std::ios::binary);
    f << content;
}

template <class F> std::string errorOf(F&& f) {
    try {
        f();
    } catch (const LusqlError& e) {
        return e.what();
    }
    return "<no error>";
}

class PersistentOpenTest : public ::testing::Test {
  protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        std::string name = info->name();
        for (char& c : name) {
            if (c == '/')
                c = '_';
        }
        dir_ =
            fs::temp_directory_path() / ("lusql_popen_" + std::to_string(::getpid()) + "_" + name);
        std::error_code ec;
        fs::remove_all(dir_, ec);
        fs::create_directories(dir_);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    void writeCatalog(const Bytes& b = Bytes{1, 2, 3}) {
        dbdir::replaceFileAtomic(dir_, dbdir::kCatalogFile, b);
    }

    fs::path dir_;
};

TEST_F(PersistentOpenTest, SecondOpenOfSameDirectoryIsLockedAndSucceedsAfterFirstIsDestroyed) {
    auto first = PersistentStorage::open(dir_);
    const std::string msg = errorOf([&] { (void)PersistentStorage::open(dir_); });
    EXPECT_EQ(msg, "internal error: storage: database " + dir_.string() +
                       " is locked by another process")
        << msg;
    // Neuspjelo drugo otvaranje ne smije oslobođati tuđe zaključavanje.
    EXPECT_NE(errorOf([&] { (void)PersistentStorage::open(dir_); }), "<no error>");
    first.reset();
    EXPECT_NO_THROW((void)PersistentStorage::open(dir_));
}

TEST_F(PersistentOpenTest, LockIsPerDirectoryNotGlobal) {
    const fs::path other = dir_ / "other";
    auto a = PersistentStorage::open(dir_);
    EXPECT_NO_THROW({ auto b = PersistentStorage::open(other); });
}

TEST_F(PersistentOpenTest, LockFileIsCreatedAndNeverRemoved) {
    {
        auto s = PersistentStorage::open(dir_);
        EXPECT_TRUE(fs::exists(dir_ / dbdir::kLockFile));
    }
    EXPECT_TRUE(fs::exists(dir_ / dbdir::kLockFile));
}

TEST_F(PersistentOpenTest, TableFileWithoutCatalogIsCorrupt) {
    touchFile(dir_ / dbdir::tableFileName(1));
    EXPECT_THROW((void)PersistentStorage::open(dir_), CorruptError);
    EXPECT_NE(errorOf([&] { (void)PersistentStorage::open(dir_); }).find("catalog.bin missing"),
              std::string::npos);
}

TEST_F(PersistentOpenTest, JournalWithoutCatalogIsCorrupt) {
    touchFile(dir_ / dbdir::kJournalFile);
    EXPECT_THROW((void)PersistentStorage::open(dir_), CorruptError);
    // Journal se nije dirao (replay se ne pokreće bez cataloga).
    EXPECT_TRUE(fs::exists(dir_ / dbdir::kJournalFile));
}

TEST_F(PersistentOpenTest, FailedOpenReleasesTheLock) {
    touchFile(dir_ / dbdir::tableFileName(1));
    EXPECT_THROW((void)PersistentStorage::open(dir_), CorruptError);
    // Greška pri otvaranju ne smije ostaviti zaključanu bazu: nakon popravka otvaranje prolazi.
    writeCatalog();
    EXPECT_NO_THROW((void)PersistentStorage::open(dir_));
}

TEST_F(PersistentOpenTest, TooSmallPoolIsRejectedAndLockReleased) {
    EXPECT_NE(errorOf([&] {
                  (void)PersistentStorage::open(dir_, 7);
              }).find("buffer pool capacity must be at least 8"),
              std::string::npos);
    EXPECT_NO_THROW((void)PersistentStorage::open(dir_, 8));
}

TEST_F(PersistentOpenTest, EmptyDirectoryHasNoCatalogBytesAndWritesNone) {
    auto s = PersistentStorage::open(dir_);
    EXPECT_FALSE(s->catalogBytes().has_value());
    EXPECT_FALSE(fs::exists(dir_ / dbdir::kCatalogFile)); // početni catalog zapisuje Engine
}

TEST_F(PersistentOpenTest, MissingDirectoryIsCreated) {
    const fs::path nested = dir_ / "a" / "b";
    auto s = PersistentStorage::open(nested);
    EXPECT_TRUE(fs::is_directory(nested));
    EXPECT_FALSE(s->catalogBytes().has_value());
}

TEST_F(PersistentOpenTest, CatalogBytesAreExposedVerbatim) {
    const Bytes want{9, 8, 7, 0, 255, 1};
    writeCatalog(want);
    auto s = PersistentStorage::open(dir_);
    ASSERT_TRUE(s->catalogBytes().has_value());
    EXPECT_EQ(*s->catalogBytes(), want);
}

TEST_F(PersistentOpenTest, StaleTmpFilesAreRemovedAndRealFilesKept) {
    writeCatalog();
    touchFile(dir_ / dbdir::tableFileName(1), "");
    touchFile(dir_ / "catalog.tmp", "half");
    touchFile(dir_ / "1.tmp", "half");
    auto s = PersistentStorage::open(dir_);
    EXPECT_FALSE(fs::exists(dir_ / "catalog.tmp"));
    EXPECT_FALSE(fs::exists(dir_ / "1.tmp"));
    EXPECT_TRUE(fs::exists(dir_ / dbdir::kCatalogFile));
    EXPECT_TRUE(fs::exists(dir_ / dbdir::tableFileName(1)));
    ASSERT_TRUE(s->catalogBytes().has_value());
    EXPECT_EQ(*s->catalogBytes(), (Bytes{1, 2, 3})); // tmp nikad nije commit točka
}

TEST_F(PersistentOpenTest, StaleCatalogTmpDoesNotCountAsCatalog) {
    touchFile(dir_ / "catalog.tmp", "complete-looking");
    auto s = PersistentStorage::open(dir_);
    EXPECT_FALSE(s->catalogBytes().has_value());
    EXPECT_FALSE(fs::exists(dir_ / "catalog.tmp"));
}

TEST_F(PersistentOpenTest, RemoveOrphansDeletesOnlyTableFilesNotInKeep) {
    writeCatalog();
    for (TableId id : {1u, 2u, 3u})
        touchFile(dir_ / dbdir::tableFileName(id), "");
    touchFile(dir_ / "x.tbl", "");  // nekanonsko ime
    touchFile(dir_ / "01.tbl", ""); // nekanonsko ime
    auto s = PersistentStorage::open(dir_);
    s->removeOrphans({2});
    EXPECT_FALSE(fs::exists(dir_ / "1.tbl"));
    EXPECT_TRUE(fs::exists(dir_ / "2.tbl"));
    EXPECT_FALSE(fs::exists(dir_ / "3.tbl"));
    EXPECT_TRUE(fs::exists(dir_ / "x.tbl"));
    EXPECT_TRUE(fs::exists(dir_ / "01.tbl"));
    EXPECT_TRUE(fs::exists(dir_ / dbdir::kCatalogFile));
    EXPECT_TRUE(fs::exists(dir_ / dbdir::kLockFile));
}

TEST_F(PersistentOpenTest, RemoveOrphansWithEmptyKeepRemovesEveryTableFile) {
    writeCatalog();
    touchFile(dir_ / "1.tbl", "");
    touchFile(dir_ / "7.tbl", "");
    auto s = PersistentStorage::open(dir_);
    s->removeOrphans({});
    EXPECT_TRUE(dbdir::listTableFiles(dir_).empty());
}

TEST_F(PersistentOpenTest, RemoveOrphansIsNoOpWhenNothingIsOrphaned) {
    writeCatalog();
    touchFile(dir_ / "1.tbl", "");
    auto s = PersistentStorage::open(dir_);
    s->removeOrphans({1, 2}); // 2 nema datoteke: nije greška
    EXPECT_EQ(dbdir::listTableFiles(dir_), std::vector<TableId>{1});
}

TEST_F(PersistentOpenTest, TruncatedTableFileWithoutJournalMakesAttachThrowCorrupt) {
    // Dokaz da je replay u open() PRIJE attachTable nužan: nepotpuna stranica baca corrupt.
    writeCatalog();
    touchFile(dir_ / "1.tbl", std::string(4096 + 100, 'z'));
    auto s = PersistentStorage::open(dir_); // bez journala open uspijeva
    EXPECT_THROW(s->attachTable(1, {Type::Integer}), CorruptError);
}

// Lock ne smije prelaziti execve: dijete koje nastavi živjeti ne smije držati bazu zaključanom.
TEST_F(PersistentOpenTest, LockDoesNotSurviveExecveOfAChildProcess) {
    int pipefd[2];
    ASSERT_EQ(::pipe(pipefd), 0);
    ASSERT_NE(::fcntl(pipefd[1], F_SETFD, FD_CLOEXEC), -1);

    std::string sleepBin = "/bin/sleep";
    if (!fs::exists(sleepBin))
        sleepBin = "/usr/bin/sleep";
    ASSERT_TRUE(fs::exists(sleepBin));
    std::string arg0 = "sleep";
    std::string arg1 = "30";
    char* argv[] = {arg0.data(), arg1.data(), nullptr};

    pid_t pid = -1;
    {
        auto s = PersistentStorage::open(dir_);
        std::fflush(nullptr);
        pid = ::fork();
        ASSERT_GE(pid, 0);
        if (pid == 0) {
            ::execve(sleepBin.c_str(), argv, environ);
            ::_exit(127);
        }
        // EOF na čitajućem kraju znači da je dijete izvršilo execve (kraj pisanja je CLOEXEC).
        ::close(pipefd[1]);
        char c;
        EXPECT_EQ(::read(pipefd[0], &c, 1), 0);
        ::close(pipefd[0]);
        ASSERT_EQ(::kill(pid, 0), 0) << "child exited early (exec failed?)";
        // Roditelj gasi storage dok dijete još živi.
    }
    std::string err;
    try {
        auto again = PersistentStorage::open(dir_);
    } catch (const LusqlError& e) {
        err = e.what();
    }
    ::kill(pid, SIGKILL);
    int st = 0;
    ::waitpid(pid, &st, 0);
    EXPECT_EQ(err, "") << "descriptor of the lock leaked into the exec'd child";
}

} // namespace
} // namespace lusql

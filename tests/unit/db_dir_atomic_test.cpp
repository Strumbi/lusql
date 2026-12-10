// Testovi atomarne zamjene cataloga i ubacivanja padova (korak 11c.1).
// B1: bez fork(). B2: dijete izvrši replaceFileAtomic i bude ubijeno SIGKILL-om na točki.
#include "storage/db_dir.h"

#include "lusql/error.h"
#include "storage/fault.h"

#include <gtest/gtest.h>

#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

extern char** environ;

namespace lusql {
namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

Bytes bytesOf(const std::string& s) {
    return Bytes(s.begin(), s.end());
}

std::string selfExe() {
#ifdef __APPLE__
    char buf[4096];
    std::uint32_t n = sizeof buf;
    if (_NSGetExecutablePath(buf, &n) == 0)
        return std::string(buf);
    return std::string();
#else
    return "/proc/self/exe";
#endif
}

// Tijelo djeteta (novi proces preko execve). Posao: LUSQL_ATOMIC_JOB = dir|ime|sadržaj1|sadržaj2...
// Marker "<dir>.started" znači da kod djeteta stvarno radi. Izlazi s _exit (nikad natrag u gtest).
// Bez varijable (normalan prolaz) test je DISABLED_ i preskače se.
TEST(AtomicChild, DISABLED_Job) {
    const char* job = std::getenv("LUSQL_ATOMIC_JOB");
    if (job == nullptr)
        GTEST_SKIP() << "only meant to be exec'd by AtomicTest::runChild";
    std::vector<std::string> p;
    std::string cur;
    for (const char* c = job; *c != '\0'; ++c) {
        if (*c == '|') {
            p.push_back(cur);
            cur.clear();
        } else {
            cur += *c;
        }
    }
    p.push_back(cur);
    if (p.size() < 2)
        ::_exit(5);
    const fs::path dir = p[0];
    {
        std::ofstream(dir.string() + ".started") << "1";
    }
    try {
        for (std::size_t i = 2; i < p.size(); ++i)
            dbdir::replaceFileAtomic(dir, p[1], bytesOf(p[i]));
    } catch (...) {
        ::_exit(2);
    }
    ::_exit(0);
}

class AtomicTest : public ::testing::Test {
  protected:
    void SetUp() override {
        ::unsetenv("LUSQL_CRASH_AT");
        ::unsetenv("LUSQL_FAIL_AT");
        resetCounters();
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        root_ = fs::temp_directory_path() /
                ("lusql_atomic_" + std::to_string(::getpid()) + "_" + info->name());
        fs::remove_all(root_);
        fs::create_directories(root_);
        std::error_code ec;
        fs::remove(startedMarker(), ec);
    }
    void TearDown() override {
        ::unsetenv("LUSQL_CRASH_AT");
        ::unsetenv("LUSQL_FAIL_AT");
        resetCounters();
        std::error_code ec;
        fs::remove_all(root_, ec);
        fs::remove(startedMarker(), ec);
    }
    // Poziv s nepostavljenom varijablom resetira brojače (dio ugovora).
    static void resetCounters() {
        fault::crashPoint("reset");
        try {
            fault::failPoint("reset");
        } catch (...) {
        }
    }
    static void setFail(const char* v) { ::setenv("LUSQL_FAIL_AT", v, 1); }
    static void unsetFail() { ::unsetenv("LUSQL_FAIL_AT"); }

    std::string slurp(const std::string& name) const {
        std::ifstream f(root_ / name, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    }
    bool exists(const std::string& name) const { return fs::exists(root_ / name); }
    // Nijedna zaostala *.tmp datoteka u direktoriju (neovisno o točnom imenu tmp-a).
    bool noTmp() const {
        for (const auto& e : fs::directory_iterator(root_))
            if (e.path().extension() == ".tmp")
                return false;
        return true;
    }
    void put(const std::string& name, const std::string& content) {
        std::ofstream f(root_ / name, std::ios::binary);
        f << content;
    }

    // Marker koji dijete stvara tek kad njegov kod doista krene (izvan root_, da ne smeta
    // provjerama sadržaja direktorija).
    fs::path startedMarker() const { return fs::path(root_.string() + ".started"); }

    // fork() + execve() istog test binarija; posao i LUSQL_CRASH_AT idu samo u okolinu djeteta.
    // Zašto exec, a ne goli fork: pod ASan-om na macOS-u dijete forkano iz većeg procesa može
    // umrijeti pri prvom malloc-u (_os_unfair_lock_corruption_abort), a ta smrt izgleda točno kao
    // SIGKILL iz crashPoint-a, pa bi test lažno prošao. Svježi proces nema naslijeđenih lockova.
    // Okolina se sastavlja u roditelju (dijete nakon fork() samo zove execve); roditeljeva ostaje
    // čista. Vraća wait status (-1 ako fork/waitpid ne uspije). Roditelj ne drži resurse baze.
    int runChild(const std::string& crashAt, const std::vector<std::string>& contents,
                 const std::string& name = "catalog.bin") {
        std::string job = root_.string() + "|" + name;
        for (const auto& c : contents)
            job += "|" + c;
        const std::string exe = selfExe();
        std::vector<std::string> env;
        for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
            const std::string kv = *e;
            if (kv.rfind("LUSQL_CRASH_AT=", 0) == 0 || kv.rfind("LUSQL_FAIL_AT=", 0) == 0 ||
                kv.rfind("LUSQL_ATOMIC_JOB=", 0) == 0)
                continue;
            env.push_back(kv);
        }
        env.push_back("LUSQL_CRASH_AT=" + crashAt);
        env.push_back("LUSQL_ATOMIC_JOB=" + job);
        std::vector<char*> envp;
        for (auto& s : env)
            envp.push_back(s.data());
        envp.push_back(nullptr);
        std::string a1 = "--gtest_also_run_disabled_tests";
        std::string a2 = "--gtest_filter=AtomicChild.DISABLED_Job";
        std::string a3 = "--gtest_brief=1";
        std::string a4 = "--gtest_color=no";
        std::vector<char*> argv{
            const_cast<char*>(exe.c_str()), a1.data(), a2.data(), a3.data(), a4.data(), nullptr};
        std::fflush(nullptr);
        const pid_t pid = ::fork();
        if (pid < 0)
            return -1;
        if (pid == 0) {
            ::execve(exe.c_str(), argv.data(), envp.data());
            ::_exit(127); // exec nije uspio
        }
        int status = 0;
        if (::waitpid(pid, &status, 0) < 0)
            return -1;
        return status;
    }
    // Smrt od SIGKILL-a, a dijete je prije toga stvarno izvršilo svoj kod (marker postoji).
    // Ostatak dokaza da je SIGKILL došao baš iz crashPoint-a daju provjere stanja datoteka u
    // svakom testu (npr. tmp s novim sadržajem postoji samo ako je dijete stiglo do točke).
    ::testing::AssertionResult killed(int status) const {
        if (status < 0)
            return ::testing::AssertionFailure() << "fork/waitpid failed";
        if (!WIFSIGNALED(status))
            return ::testing::AssertionFailure()
                   << "child was NOT killed (status " << status << "): crash point did not fire";
        if (WTERMSIG(status) != SIGKILL)
            return ::testing::AssertionFailure() << "child died from signal " << WTERMSIG(status);
        if (!fs::exists(startedMarker()))
            return ::testing::AssertionFailure()
                   << "SIGKILL, but child never started its job (died before the crash point)";
        return ::testing::AssertionSuccess();
    }

    fs::path root_;
};

// ---------------------------------------------------------------- B1

TEST_F(AtomicTest, WritesNewFileAndLeavesNoTmp) {
    dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("novo"));
    EXPECT_EQ(slurp("catalog.bin"), "novo");
    EXPECT_TRUE(noTmp());
}

TEST_F(AtomicTest, ReplacesExistingFileCompletely) {
    put("catalog.bin", "staro i dulje od novog");
    dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("n"));
    EXPECT_EQ(slurp("catalog.bin"), "n");
    EXPECT_TRUE(noTmp());
}

TEST_F(AtomicTest, EmptyVectorGivesEmptyFile) {
    put("catalog.bin", "staro");
    dbdir::replaceFileAtomic(root_, "catalog.bin", Bytes{});
    ASSERT_TRUE(exists("catalog.bin"));
    EXPECT_EQ(fs::file_size(root_ / "catalog.bin"), 0u);
}

TEST_F(AtomicTest, OneMiBRoundTripsThroughReadFile) {
    Bytes big(1u << 20);
    for (std::size_t i = 0; i < big.size(); ++i)
        big[i] = static_cast<std::uint8_t>((i * 31 + 7) & 0xFF);
    dbdir::replaceFileAtomic(root_, "catalog.bin", big);
    const auto back = dbdir::readFile(root_ / "catalog.bin");
    ASSERT_TRUE(back.has_value());
    EXPECT_EQ(*back, big);
}

TEST_F(AtomicTest, MissingDirectoryThrowsInternalOpen) {
    try {
        dbdir::replaceFileAtomic(root_ / "nema", "catalog.bin", bytesOf("x"));
        FAIL() << "očekivan izuzetak";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
        EXPECT_NE(std::string(e.what()).find("storage: I/O error: open"), std::string::npos)
            << e.what();
    }
}

TEST_F(AtomicTest, RemoveStaleTmpDeletesTmp) {
    put("catalog.tmp", "smece");
    dbdir::removeStaleTmp(root_);
    EXPECT_TRUE(noTmp());
}

TEST_F(AtomicTest, RemoveStaleTmpWithoutTmpDoesNotThrow) {
    EXPECT_NO_THROW(dbdir::removeStaleTmp(root_));
}

TEST_F(AtomicTest, RemoveStaleTmpLeavesCatalogAndTables) {
    put("catalog.bin", "cat");
    put("1.tbl", "t1");
    put("2.tbl", "t2");
    put("catalog.tmp", "smece");
    dbdir::removeStaleTmp(root_);
    EXPECT_EQ(slurp("catalog.bin"), "cat");
    EXPECT_EQ(slurp("1.tbl"), "t1");
    EXPECT_EQ(slurp("2.tbl"), "t2");
    EXPECT_TRUE(noTmp());
}

TEST_F(AtomicTest, RemoveStaleTmpDeletesEveryTmpAndOnlyTmp) {
    put("catalog.tmp", "a");
    put("1.tmp", "b");
    put("9.tmp", "c");
    put("catalog.bin", "cat");
    put("1.tbl", "t1");
    put("journal", "j");
    put("lock", "l");
    dbdir::removeStaleTmp(root_);
    EXPECT_FALSE(exists("catalog.tmp"));
    EXPECT_FALSE(exists("1.tmp"));
    EXPECT_FALSE(exists("9.tmp"));
    EXPECT_EQ(slurp("catalog.bin"), "cat");
    EXPECT_EQ(slurp("1.tbl"), "t1");
    EXPECT_EQ(slurp("journal"), "j");
    EXPECT_EQ(slurp("lock"), "l");
}

TEST_F(AtomicTest, RemoveStaleTmpKeepsFilesWithTmpOnlyInsideName) {
    put("foo.tmp.bak", "x");
    put("tmp", "y");
    put("a.tmpx", "z");
    put("1.tmp", "stvarni tmp");
    dbdir::removeStaleTmp(root_);
    EXPECT_FALSE(exists("1.tmp"));
    EXPECT_EQ(slurp("foo.tmp.bak"), "x");
    EXPECT_EQ(slurp("tmp"), "y");
    EXPECT_EQ(slurp("a.tmpx"), "z");
}

TEST_F(AtomicTest, RemoveStaleTmpOnMissingDirectoryDoesNotThrow) {
    EXPECT_NO_THROW(dbdir::removeStaleTmp(root_ / "nema"));
}

// Ime tmp-a izvodi se zamjenom nastavka. Vidimo ga bez fork()-a: ako je na mjestu očekivanog
// tmp imena direktorij, open(tmp) mora pasti. Da je ime npr. "1.tbl.tmp", poziv bi uspio.
TEST_F(AtomicTest, TmpNameIsDerivedByReplacingSuffix) {
    struct Case {
        std::string target;
        std::string tmp;
    };
    for (const Case& c :
         {Case{"1.tbl", "1.tmp"}, Case{"catalog.bin", std::string(dbdir::kCatalogTmpFile)},
          Case{"journal", "journal.tmp"}}) {
        fs::create_directory(root_ / c.tmp);
        EXPECT_THROW(dbdir::replaceFileAtomic(root_, c.target, bytesOf("x")), LusqlError)
            << c.target << " -> " << c.tmp;
        EXPECT_FALSE(fs::exists(root_ / c.target)) << c.target;
        fs::remove_all(root_ / c.tmp);
        // Bez prepreke poziv uspije i ne ostavlja tmp.
        EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, c.target, bytesOf("x"))) << c.target;
        EXPECT_TRUE(noTmp()) << c.target;
    }
}

TEST_F(AtomicTest, SuccessfulTableReplaceLeavesNoTmp) {
    setFail("catalog_write"); // ne okida za 1.tbl
    dbdir::replaceFileAtomic(root_, "1.tbl", bytesOf("tablica"));
    EXPECT_EQ(slurp("1.tbl"), "tablica");
    EXPECT_FALSE(exists("1.tmp"));
    EXPECT_TRUE(noTmp());
}

TEST_F(AtomicTest, FailAtCatalogWriteThrowsExactTextAndTouchesNothing) {
    put("catalog.bin", "staro");
    setFail("catalog_write");
    try {
        dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("novo"));
        FAIL() << "očekivan izuzetak";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
        // what() nosi prefiks "internal error: " (errors::internal); tekst poruke je točan.
        EXPECT_EQ(std::string(e.what()),
                  "internal error: storage: injected failure at catalog_write");
    }
    EXPECT_EQ(slurp("catalog.bin"), "staro");
    EXPECT_TRUE(noTmp());
}

TEST_F(AtomicTest, FailAtNthHitFiresOnlyOnceOnSecondCall) {
    setFail("catalog_write:2");
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("1")));
    EXPECT_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("2")), LusqlError);
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("3")));
    EXPECT_EQ(slurp("catalog.bin"), "3");
    // I četvrti poziv: i dalje samo jednom.
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("4")));
}

TEST_F(AtomicTest, ChangingValueResetsCounter) {
    setFail("catalog_write:2");
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("1")));
    // Promjena vrijednosti: brojač kreće od nule, pa je ponovno potreban drugi pogodak.
    setFail("catalog_write:2 ");
    // Ime s razmakom ne odgovara točki: ne okida (i ne troši brojač točke).
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("2")));
    setFail("catalog_write:2");
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("3")));
    EXPECT_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("4")), LusqlError);
}

TEST_F(AtomicTest, UnsettingVariableResetsCounter) {
    setFail("catalog_write:2");
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("1")));
    unsetFail();
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("2")));
    setFail("catalog_write:2");
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("3")));
    EXPECT_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("4")), LusqlError);
}

TEST_F(AtomicTest, NonMatchingNameDoesNotFire) {
    setFail("other_point");
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("x")));
    EXPECT_NO_THROW(fault::failPoint("catalog_writ"));
    EXPECT_NO_THROW(fault::failPoint("catalog_write2"));
}

TEST_F(AtomicTest, InvalidSuffixMeansWholeStringIsName) {
    for (const char* v : {"catalog_write:0", "catalog_write:x", "catalog_write:"}) {
        setFail(v);
        EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("x"))) << v;
        EXPECT_NO_THROW(fault::failPoint("catalog_write")) << v;
        // Cijeli string je ime: točka s točno tim imenom okida.
        EXPECT_THROW(fault::failPoint(v), LusqlError) << v;
    }
}

TEST_F(AtomicTest, UnsetVariablesMakeBothFunctionsNoOp) {
    EXPECT_NO_THROW(fault::failPoint("catalog_write"));
    EXPECT_NO_THROW(fault::crashPoint("catalog_tmp_written"));
    EXPECT_NO_THROW(fault::crashPoint("catalog_renamed"));
}

TEST_F(AtomicTest, NonCatalogFileDoesNotHitCatalogPoints) {
    setFail("catalog_write");
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "1.tbl", bytesOf("tablica")));
    EXPECT_EQ(slurp("1.tbl"), "tablica");
    EXPECT_TRUE(noTmp());
    // Točka nije potrošena: sljedeći catalog zapis i dalje okida.
    EXPECT_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("x")), LusqlError);
}

// ---------------------------------------------------------------- B2 (fork)

TEST_F(AtomicTest, CrashBeforeRenameKeepsOldCatalogAndTmpHoldsNew) {
    put("catalog.bin", "STARO");
    const int st = runChild("catalog_tmp_written", {"NOVO"});
    ASSERT_TRUE(killed(st)) << "status=" << st;
    // Dokaz atomarnosti: catalog.bin je cijel i star, novi sadržaj čeka u tmp-u.
    EXPECT_EQ(slurp("catalog.bin"), "STARO");
    // Točno ime iz plana (11c.1), ne catalog.bin.tmp.
    const std::string tmpName(dbdir::kCatalogTmpFile);
    ASSERT_TRUE(exists(tmpName));
    EXPECT_FALSE(exists("catalog.bin.tmp"));
    EXPECT_EQ(slurp(tmpName), "NOVO");
    // Jedina zaostala datoteka osim catalog.bin je tmp s točnim imenom.
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(root_))
        names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());
    EXPECT_EQ(names, (std::vector<std::string>{"catalog.bin", tmpName}));
    // Oporavak: removeStaleTmp briše tmp, catalog.bin ostaje star.
    dbdir::removeStaleTmp(root_);
    EXPECT_TRUE(noTmp());
    EXPECT_EQ(slurp("catalog.bin"), "STARO");
}

TEST_F(AtomicTest, CrashAfterRenameHasNewCatalogAndNoTmp) {
    put("catalog.bin", "STARO");
    const int st = runChild("catalog_renamed", {"NOVO"});
    ASSERT_TRUE(killed(st)) << "status=" << st;
    EXPECT_EQ(slurp("catalog.bin"), "NOVO");
    EXPECT_TRUE(noTmp());
}

TEST_F(AtomicTest, FirstWriteCrashBeforeRenameLeavesNoCatalog) {
    const int st = runChild("catalog_tmp_written", {"PRVI"});
    ASSERT_TRUE(killed(st)) << "status=" << st;
    EXPECT_FALSE(exists("catalog.bin"));
    ASSERT_TRUE(exists("catalog.tmp"));
    EXPECT_EQ(slurp("catalog.tmp"), "PRVI");
    dbdir::removeStaleTmp(root_);
    EXPECT_TRUE(noTmp());
    EXPECT_FALSE(exists("catalog.bin"));
}

TEST_F(AtomicTest, FirstWriteCrashAfterRenameHasCatalog) {
    const int st = runChild("catalog_renamed", {"PRVI"});
    ASSERT_TRUE(killed(st)) << "status=" << st;
    EXPECT_EQ(slurp("catalog.bin"), "PRVI");
    EXPECT_TRUE(noTmp());
}

TEST_F(AtomicTest, CrashAtSecondHitKillsOnlySecondCall) {
    const int st = runChild("catalog_tmp_written:2", {"JEDAN", "DVA"});
    ASSERT_TRUE(killed(st)) << "status=" << st;
    // Prvi poziv je prošao do kraja, drugi je umro prije rename-a.
    EXPECT_EQ(slurp("catalog.bin"), "JEDAN");
    ASSERT_TRUE(exists("catalog.tmp"));
    EXPECT_EQ(slurp("catalog.tmp"), "DVA");
}

TEST_F(AtomicTest, ChildSurvivesWhenCrashPointNotReached) {
    // Nekatalog datoteka ne dira catalog točke: dijete izlazi normalno s 0.
    const int st = runChild("catalog_tmp_written", {"T"}, "1.tbl");
    ASSERT_TRUE(WIFEXITED(st)) << "status=" << st;
    EXPECT_EQ(WEXITSTATUS(st), 0);
    EXPECT_EQ(slurp("1.tbl"), "T");
}

TEST_F(AtomicTest, ParentEnvironmentIsUntouchedByChild) {
    put("catalog.bin", "STARO");
    ASSERT_TRUE(killed(runChild("catalog_renamed", {"NOVO"})));
    // Dijete je doista stiglo do točke (rename obavljen), ne samo umrlo.
    EXPECT_EQ(slurp("catalog.bin"), "NOVO");
    EXPECT_EQ(std::getenv("LUSQL_CRASH_AT"), nullptr);
    // Roditelj i dalje piše normalno.
    EXPECT_NO_THROW(dbdir::replaceFileAtomic(root_, "catalog.bin", bytesOf("R")));
    EXPECT_EQ(slurp("catalog.bin"), "R");
}

// ---------------------------------------------------------------- removeOrphanTableFiles (11c.3)

std::vector<std::string> namesIn(const fs::path& dir) {
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(dir))
        names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());
    return names;
}

TEST_F(AtomicTest, RemoveOrphanTableFilesDeletesOnlyUnreferencedCanonicalTables) {
    for (const char* n : {"1.tbl", "2.tbl", "5.tbl"})
        put(n, "t");
    const auto removed = dbdir::removeOrphanTableFiles(root_, {1, 5});
    EXPECT_EQ(removed, std::vector<TableId>{2});
    EXPECT_EQ(namesIn(root_), (std::vector<std::string>{"1.tbl", "5.tbl"}));
}

TEST_F(AtomicTest, RemoveOrphanTableFilesLeavesEverythingElseAlone) {
    for (const char* n : {"01.tbl", "x.tbl", "0.tbl", "catalog.bin", "catalog.tmp", "journal",
                          "lock", "7.tmp", "3.tbl.tmp", "notes.txt"})
        put(n, "keep me");
    put("4.tbl", "orphan");
    const auto removed = dbdir::removeOrphanTableFiles(root_, {});
    EXPECT_EQ(removed, std::vector<TableId>{4});
    EXPECT_EQ(namesIn(root_),
              (std::vector<std::string>{"0.tbl", "01.tbl", "3.tbl.tmp", "7.tmp", "catalog.bin",
                                        "catalog.tmp", "journal", "lock", "notes.txt", "x.tbl"}));
    EXPECT_EQ(slurp("01.tbl"), "keep me");
}

TEST_F(AtomicTest, RemoveOrphanTableFilesReturnsIdsAscending) {
    for (const char* n : {"10.tbl", "2.tbl", "33.tbl", "4.tbl"})
        put(n, "t");
    const auto removed = dbdir::removeOrphanTableFiles(root_, {4});
    EXPECT_EQ(removed, (std::vector<TableId>{2, 10, 33}));
    EXPECT_EQ(namesIn(root_), std::vector<std::string>{"4.tbl"});
}

TEST_F(AtomicTest, RemoveOrphanTableFilesEmptyDirAndKeepWithoutFileAreFine) {
    EXPECT_TRUE(dbdir::removeOrphanTableFiles(root_, {}).empty());
    EXPECT_TRUE(dbdir::removeOrphanTableFiles(root_, {1, 2, 3}).empty()); // id-evi bez datoteka
    put("9.tbl", "t");
    EXPECT_TRUE(dbdir::removeOrphanTableFiles(root_, {9, 100}).empty());
    EXPECT_TRUE(exists("9.tbl"));
    // Idempotentno: drugi poziv nema što brisati.
    EXPECT_EQ(dbdir::removeOrphanTableFiles(root_, {}), std::vector<TableId>{9});
    EXPECT_TRUE(dbdir::removeOrphanTableFiles(root_, {}).empty());
}

} // namespace
} // namespace lusql

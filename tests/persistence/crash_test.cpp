// Crash testovi trajne pohrane (§15, korak 11c.2, DIO 2): stvarni pad procesa.
//
// Obrazac: dijete nakon fork() otvara PersistentStorage, postavlja LUSQL_CRASH_AT i izvršava
// naredbu, pa pogine od SIGKILL-a (raise u fault::crashPoint) ili završi s _exit(). Roditelj ne
// drži otvorenu bazu dok dijete radi, provjerava waitpid status, pa otvara NOVI storage nad istim
// direktorijem: recoverFromJournal() -> attachTable() -> createIndex(), i uspoređuje stanje s
// referencom. Referenca "prije" i "poslije" dobiva se istom naredbom u drugom direktoriju bez
// pada, pa očekivano stanje nije napisano ručno, nego izvedeno iz deterministične iste naredbe.
//
// Stanje se čita isključivo s diska (SIGKILL ne radi flush stdio-a).
#include "storage/persistent_storage.h"

#include "catalog/catalog.h"
#include "index/index.h"
#include "lusql/engine.h"
#include "lusql/error.h"
#include "storage/db_dir.h"

#include <gtest/gtest.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

extern char** environ;

namespace lusql {
namespace {

namespace fs = std::filesystem;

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

constexpr TableId kT = 1;
constexpr TableId kT2 = 2;
constexpr std::size_t kCap = 8;
constexpr std::uint64_t kPageBytes = 4096;
const std::vector<Type> kTypes{Type::Integer, Type::Text, Type::Integer};

Row mkRow(std::int64_t i, std::size_t pad) {
    return Row{makeInt(i), makeText("n" + std::to_string(i) + std::string(pad, 'x')),
               (i % 7 == 0) ? Value{kNull} : makeInt(i % 13)};
}

std::vector<ScanItem> drain(StorageEngine& s, TableId id) {
    std::vector<ScanItem> out;
    auto it = s.scan(id);
    while (auto item = it->next())
        out.push_back(*item);
    return out;
}

std::string ridStr(RID r) {
    return "(" + std::to_string(r.page) + "," + std::to_string(r.slot) + ")";
}

// ---- stanje baze s diska ----

struct Snapshot {
    std::vector<std::string> rows;  // "rid col0 hash(reda)" po redoslijedu scana
    std::vector<std::string> files; // "ime:veličina" svih datoteka u direktoriju (sortirano)
    std::uint64_t tblBytes = 0;     // veličina .tbl od kT
};

std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v)
        s += x + " ";
    return s;
}

// Prazan string = jednako.
std::string diff(const Snapshot& got, const Snapshot& want) {
    std::ostringstream o;
    if (got.files != want.files)
        o << "files differ\n  got : " << join(got.files) << "\n  want: " << join(want.files)
          << "\n";
    if (got.rows != want.rows) {
        o << "rows differ: got " << got.rows.size() << " want " << want.rows.size();
        const std::size_t n = std::min(got.rows.size(), want.rows.size());
        for (std::size_t i = 0; i < n; ++i) {
            if (got.rows[i] != want.rows[i]) {
                o << "; first mismatch at #" << i << " got [" << got.rows[i] << "] want ["
                  << want.rows[i] << "]";
                break;
            }
        }
        o << "\n";
    }
    return o.str();
}

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

std::vector<std::string> listDir(const fs::path& dir) {
    std::vector<std::string> out;
    for (const auto& e : fs::directory_iterator(dir)) {
        std::error_code ec;
        const auto sz = e.is_regular_file() ? fs::file_size(e.path(), ec) : 0;
        out.push_back(e.path().filename().string() + ":" + std::to_string(sz));
    }
    std::sort(out.begin(), out.end());
    return out;
}

void addIndexes(StorageEngine& s) {
    s.createIndex(kT, "ix_id", 0, IndexKind::Hash);
    s.createIndex(kT, "ix_name", 1, IndexKind::BTree);
    s.createIndex(kT, "ix_k", 2, IndexKind::BTree);
}

// Redoslijed pokretanja iz §9: oporavak PRIJE attachTable.
std::unique_ptr<PersistentStorage> openDb(const fs::path& dir, std::size_t cap) {
    auto s = std::make_unique<PersistentStorage>(dir, cap);
    s->recoverFromJournal();
    s->attachTable(kT, kTypes);
    addIndexes(*s);
    return s;
}

// Upit preko indeksa i preko punog scana moraju dati iste retke.
void expectIndexMatchesScan(StorageEngine& s, const std::string& idx, std::size_t col) {
    const auto rows = drain(s, kT);
    std::map<std::string, std::vector<RID>> byKey;
    std::map<std::string, Value> keyValue;
    std::size_t nonNull = 0;
    for (const auto& [rid, row] : rows) {
        if (isNull(row[col]))
            continue;
        const std::string k = toString(row[col]);
        byKey[k].push_back(rid);
        keyValue.emplace(k, row[col]);
        ++nonNull;
    }
    const Index& ix = s.index(kT, idx);
    EXPECT_EQ(ix.entryCount(), nonNull) << idx;
    EXPECT_EQ(ix.keyCount(), byKey.size()) << idx;
    for (const auto& [k, rids] : byKey) {
        if (ix.lookup(keyValue.at(k)) != rids) {
            ADD_FAILURE() << "index " << idx << " and scan disagree for key " << k;
            return; // jedan izvještaj po indeksu
        }
    }
}

// Otvara bazu (oporavak, attach, indeksi), čita stanje i provjerava unutarnju konzistentnost:
// indeksi naspram scana, get(rid) naspram scana, rowCount, maxResident <= kapacitet.
Snapshot snapshotOf(const fs::path& dir, std::size_t cap = kCap) {
    Snapshot snap;
    {
        auto s = openDb(dir, cap);
        const auto rows = drain(*s, kT);
        for (const auto& [rid, row] : rows) {
            std::string all;
            for (const Value& v : row)
                all += toString(v) + "\x1f";
            snap.rows.push_back(ridStr(rid) + " " + toString(row[0]) + " " +
                                std::to_string(std::hash<std::string>{}(all)));
            if (s->get(kT, rid) != row)
                ADD_FAILURE() << "get(" << ridStr(rid) << ") differs from scan";
        }
        EXPECT_EQ(s->rowCount(kT), rows.size());
        expectIndexMatchesScan(*s, "ix_id", 0);
        expectIndexMatchesScan(*s, "ix_name", 1);
        expectIndexMatchesScan(*s, "ix_k", 2);
        const auto stats = s->poolStats();
        EXPECT_TRUE(stats.has_value());
        if (stats) {
            EXPECT_LE(stats->maxResident, cap) << "pool exceeded its capacity";
            EXPECT_LE(stats->resident, cap);
        }
    }
    snap.files = listDir(dir);
    std::error_code ec;
    snap.tblBytes = fs::file_size(dir / dbdir::tableFileName(kT), ec);
    return snap;
}

// ---- scenariji ----

struct Scenario {
    std::string name;
    std::string spec; // opis iz kojeg dijete (novi proces nakon exec) ponovno gradi scenarij
    std::function<void(StorageEngine&)> seed; // unutar jedne potvrđene naredbe
    std::function<void(StorageEngine&)> op;   // naredba koja se ubija
};

Scenario insertScenario(std::string name, int seedRows, int newRows, std::size_t pad) {
    return Scenario{std::move(name),
                    "insert:" + std::to_string(seedRows) + ":" + std::to_string(newRows) + ":" +
                        std::to_string(pad),
                    [=](StorageEngine& s) {
                        for (int i = 0; i < seedRows; ++i)
                            s.insert(kT, mkRow(i, pad));
                    },
                    [=](StorageEngine& s) {
                        for (int i = 0; i < newRows; ++i)
                            s.insert(kT, mkRow(100000 + i, pad));
                    }};
}

// Retci rastu s ~140 B na ~1.6 KB: ne staju u svoju stranicu, pa se sele (forward pointer).
Scenario updateMoveScenario(int seedRows, std::size_t pad, std::size_t grow, int every) {
    return Scenario{"updateMove",
                    "update:" + std::to_string(seedRows) + ":" + std::to_string(pad) + ":" +
                        std::to_string(grow) + ":" + std::to_string(every),
                    [=](StorageEngine& s) {
                        for (int i = 0; i < seedRows; ++i)
                            s.insert(kT, mkRow(i, pad));
                    },
                    [=](StorageEngine& s) {
                        const auto rows = drain(s, kT);
                        for (std::size_t k = 0; k < rows.size(); ++k) {
                            if (static_cast<int>(k) % every != 0)
                                continue;
                            Row r = rows[k].second;
                            r[1] = makeText(std::string(grow, 'U') + std::to_string(k));
                            r[2] = makeInt(static_cast<std::int64_t>(k % 5));
                            s.update(kT, rows[k].first, r);
                        }
                    }};
}

Scenario deleteMiddleScenario() {
    return Scenario{"deleteMiddle", "delete",
                    [](StorageEngine& s) {
                        for (int i = 0; i < 300; ++i)
                            s.insert(kT, mkRow(i, 100));
                    },
                    [](StorageEngine& s) {
                        const auto rows = drain(s, kT);
                        for (std::size_t k = 100; k < 200 && k < rows.size(); ++k)
                            s.remove(kT, rows[k].first);
                    }};
}

Scenario mixedScenario() {
    return Scenario{"mixed", "mixed",
                    [](StorageEngine& s) {
                        for (int i = 0; i < 300; ++i)
                            s.insert(kT, mkRow(i, 100));
                    },
                    [](StorageEngine& s) {
                        const auto rows = drain(s, kT);
                        for (std::size_t k = 0; k < rows.size(); ++k) {
                            Row r = rows[k].second;
                            if (k % 5 == 0) {
                                s.remove(kT, rows[k].first);
                            } else if (k % 3 == 0) {
                                r[1] = makeText(std::string(1500, 'M') + std::to_string(k));
                                s.update(kT, rows[k].first, r);
                            } else if (k % 7 == 1) {
                                r[2] = kNull;
                                s.update(kT, rows[k].first, r);
                            }
                        }
                        for (int i = 0; i < 200; ++i)
                            s.insert(kT, mkRow(100000 + i, 100));
                    }};
}

// Naredba koja stvara novu tablicu (prvu stranicu) i dodaje retke i u postojeću.
Scenario newTableScenario(std::string name, int newRows) {
    return Scenario{std::move(name), "newtable:" + std::to_string(newRows),
                    [](StorageEngine& s) {
                        for (int i = 0; i < 50; ++i)
                            s.insert(kT, mkRow(i, 100));
                    },
                    [=](StorageEngine& s) {
                        s.createTable(kT2, kTypes);
                        for (int i = 0; i < newRows; ++i)
                            s.insert(kT2, mkRow(i, 100));
                        for (int i = 0; i < 10; ++i)
                            s.insert(kT, mkRow(100000 + i, 100));
                    }};
}

std::vector<std::string> splitOn(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.push_back(cur);
    return out;
}

// Obrnuto od spec polja: dijete gradi isti scenarij iz opisa.
Scenario scenarioFromSpec(const std::string& spec) {
    const auto p = splitOn(spec, ':');
    const auto num = [&](std::size_t i) { return std::stoll(p.at(i)); };
    if (p[0] == "insert")
        return insertScenario("insert", static_cast<int>(num(1)), static_cast<int>(num(2)),
                              static_cast<std::size_t>(num(3)));
    if (p[0] == "update")
        return updateMoveScenario(static_cast<int>(num(1)), static_cast<std::size_t>(num(2)),
                                  static_cast<std::size_t>(num(3)), static_cast<int>(num(4)));
    if (p[0] == "delete")
        return deleteMiddleScenario();
    if (p[0] == "mixed")
        return mixedScenario();
    if (p[0] == "newtable")
        return newTableScenario("newtable", static_cast<int>(num(1)));
    throw std::runtime_error("unknown scenario spec: " + spec);
}

// ---- DDL scenariji (korak 11c.3): Engine nad PersistentStorage-om u djetetu ----

struct DdlScenario {
    std::vector<std::string> seed; // izvršava se bez pada
    std::string op;                // izvršava se s LUSQL_CRASH_AT postavljenim tik prije
};

const char* const kSeedA[] = {"CREATE TABLE a (id INTEGER, n TEXT);",
                              "INSERT INTO a VALUES (1,'x'),(2,'y'),(3,NULL);"};

DdlScenario ddlScenarioFromName(const std::string& name) {
    DdlScenario sc;
    sc.seed.assign(std::begin(kSeedA), std::end(kSeedA));
    if (name == "create") {
        sc.op = "CREATE TABLE u (x INTEGER);";
    } else if (name == "drop") {
        sc.seed.push_back("CREATE TABLE b (k INTEGER);");
        sc.seed.push_back("INSERT INTO b VALUES (10),(20);");
        sc.op = "DROP TABLE a;";
    } else if (name == "alter") {
        sc.op = "ALTER TABLE a ADD COLUMN extra TEXT;";
    } else if (name == "index") {
        sc.seed.push_back("CREATE INDEX ix_old ON a(n) USING BTREE;");
        sc.op = "CREATE INDEX ix ON a(id) USING HASH;";
    } else {
        throw std::runtime_error("unknown ddl scenario: " + name);
    }
    return sc;
}

// Dijete: Engine nad svježim PersistentStorage-om; seed bez pada, pa LUSQL_CRASH_AT tik prije
// naredbe koja se ubija (točka "-" = bez pada, kontrola). Brojač pogodaka počinje od 1 jer se
// vrijednost varijable mijenja iz "nepostavljeno" u točku.
int runDdlJob(const fs::path& dir, std::size_t cap, const std::string& scenario,
              const std::string& point) {
    const DdlScenario sc = ddlScenarioFromName(scenario);
    auto storage = std::make_unique<PersistentStorage>(dir, cap);
    storage->recoverFromJournal();
    Engine engine(std::move(storage));
    for (const std::string& sql : sc.seed) {
        if (std::holds_alternative<Error>(engine.execute(sql))) {
            std::fprintf(stderr, "ddl child: seed failed: %s\n", sql.c_str());
            return 5;
        }
    }
    if (point != "-")
        ::setenv("LUSQL_CRASH_AT", point.c_str(), 1);
    const Result r = engine.execute(sc.op);
    if (const auto* e = std::get_if<Error>(&r)) {
        std::fprintf(stderr, "ddl child: op failed: %s\n", e->message.c_str());
        return 6;
    }
    return 0;
}

// Tijelo djeteta, izvršava se u NOVOM procesu (fork + execve, vidi CrashTest::runJob).
//   op|<dir>|<cap>|<spec>   otvori bazu i izvrši naredbu scenarija u jednoj naredbi
//   ddl|<dir>|<cap>|<ime>|<točka>  Engine: seed pa DDL naredba s padom na točki
//   recover|<dir>|<cap>|-   samo recoverFromJournal()
// Izlazi s _exit (nikad povratkom u gtest). Pad dolazi iz LUSQL_CRASH_AT u okolini procesa.
void runJobBody(const std::string& job) {
    const auto p = splitOn(job, '|');
    int code = 0;
    try {
        const fs::path dir = p.at(1);
        const auto cap = static_cast<std::size_t>(std::stoull(p.at(2)));
        if (p.at(0) == "op") {
            const Scenario sc = scenarioFromSpec(p.at(3));
            auto s = openDb(dir, cap);
            s->beginStatement();
            sc.op(*s);
            s->commitStatement();
        } else if (p.at(0) == "ddl") {
            code = runDdlJob(dir, cap, p.at(3), p.at(4));
        } else if (p.at(0) == "recover") {
            PersistentStorage s(dir, cap);
            s.recoverFromJournal();
        } else {
            throw std::runtime_error("unknown job kind");
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "crash child: exception: %s\n", e.what());
        code = 3;
    } catch (...) {
        code = 4;
    }
    ::_exit(code);
}

// Ulazna točka za izvršene procese-djecu. Bez LUSQL_CRASH_JOB (normalan ctest/gtest prolaz) test
// se ne izvršava jer je DISABLED_; roditelj ga pokreće s --gtest_also_run_disabled_tests.
TEST(CrashChild, DISABLED_Job) {
    const char* job = std::getenv("LUSQL_CRASH_JOB");
    if (job == nullptr)
        GTEST_SKIP() << "only meant to be exec'd by CrashTest::runJob";
    runJobBody(job);
}

struct Refs {
    Snapshot before, after;
};

// ---- fixture ----

class CrashTest : public ::testing::Test {
  protected:
    void SetUp() override {
        ::unsetenv("LUSQL_CRASH_AT");
        ::unsetenv("LUSQL_FAIL_AT");
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        std::string name = std::string(info->test_suite_name()) + "_" + info->name();
        for (char& c : name) {
            if (c == '/')
                c = '_';
        }
        root_ =
            fs::temp_directory_path() / ("lusql_crash_" + std::to_string(::getpid()) + "_" + name);
        std::error_code ec;
        fs::remove_all(root_, ec);
        fs::create_directories(root_);
        db_ = root_ / "db";
        fs::create_directories(db_);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(root_, ec);
    }

    // Potvrđena naredba u roditelju (storage je zatvoren prije povratka).
    static void seedInto(const fs::path& dir, const Scenario& sc) {
        auto s = std::make_unique<PersistentStorage>(dir, kCap);
        s->recoverFromJournal();
        s->createTable(kT, kTypes);
        s->beginStatement();
        sc.seed(*s);
        s->commitStatement();
    }

    // Referentno stanje "prije" i "poslije" bez pada; usput provjerava da pool ne prelazi
    // kapacitet tijekom naredbe i da je naredba doista nešto promijenila.
    Refs makeRefs(const Scenario& sc) {
        const fs::path ref = root_ / "ref";
        fs::create_directories(ref);
        seedInto(ref, sc);
        Refs r;
        r.before = snapshotOf(ref);
        {
            auto s = openDb(ref, kCap);
            s->beginStatement();
            sc.op(*s);
            s->commitStatement();
            const auto stats = s->poolStats();
            EXPECT_TRUE(stats.has_value());
            if (stats)
                EXPECT_LE(stats->maxResident, kCap) << "pool exceeded capacity during the op";
        }
        r.after = snapshotOf(ref);
        std::error_code ec;
        fs::remove_all(ref, ec);
        EXPECT_NE(r.before.rows, r.after.rows) << "scenario " << sc.name << " changes nothing";
        return r;
    }

    // Svježa baza u db_ = seedirano stanje (kopija netaknutog seeda).
    void seedPristine(const Scenario& sc) {
        pristine_ = root_ / "pristine";
        fs::create_directories(pristine_);
        seedInto(pristine_, sc);
        resetDb();
    }
    void resetDb() {
        std::error_code ec;
        fs::remove_all(db_, ec);
        fs::copy(pristine_, db_, fs::copy_options::recursive);
    }

    // fork() + execve() istog test binarija s okolinom koja nosi LUSQL_CRASH_AT i opis posla.
    // Zašto exec, a ne goli fork: pod ASan-om na macOS-u dijete forkano iz većeg procesa može
    // umrijeti pri prvom malloc-u (_os_unfair_lock_corruption_abort u sanitizerovom StackStore),
    // a ta smrt izgleda točno kao SIGKILL iz crashPoint-a (signal 9), pa bi test lažno prošao.
    // Svježi proces nema naslijeđenih sanitizerovih lockova. Okolina se sastavlja u roditelju
    // (dijete nakon fork() samo zove execve, bez alokacije); roditeljeva okolina ostaje čista.
    // Vraća waitpid status (-1 ako fork/exec ne uspije).
    static int runJob(const std::string& crashAt, const std::string& job) {
        const std::string exe = selfExe();
        std::vector<std::string> env;
        for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
            const std::string kv = *e;
            if (kv.rfind("LUSQL_CRASH_AT=", 0) == 0 || kv.rfind("LUSQL_FAIL_AT=", 0) == 0 ||
                kv.rfind("LUSQL_CRASH_JOB=", 0) == 0)
                continue;
            env.push_back(kv);
        }
        if (!crashAt.empty())
            env.push_back("LUSQL_CRASH_AT=" + crashAt);
        env.push_back("LUSQL_CRASH_JOB=" + job);
        std::vector<char*> envp;
        for (auto& s : env)
            envp.push_back(s.data());
        envp.push_back(nullptr);
        std::string a1 = "--gtest_also_run_disabled_tests";
        std::string a2 = "--gtest_filter=CrashChild.DISABLED_Job";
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

    // Dijete izvršava naredbu sc.op u jednoj naredbi (begin/commit).
    int runOp(const Scenario& sc, const std::string& crashAt, std::size_t cap = kCap) {
        return runJob(crashAt, "op|" + db_.string() + "|" + std::to_string(cap) + "|" + sc.spec);
    }

    // Dijete samo oporavlja (bez attachTable): za pad usred oporavka.
    int runRecovery(const std::string& crashAt) {
        return runJob(crashAt, "recover|" + db_.string() + "|" + std::to_string(kCap) + "|-");
    }

    static ::testing::AssertionResult killed(int status) {
        if (status < 0)
            return ::testing::AssertionFailure() << "fork/waitpid failed";
        if (!WIFSIGNALED(status))
            return ::testing::AssertionFailure() << "child was NOT killed (exit status "
                                                 << (WIFEXITED(status) ? WEXITSTATUS(status) : -1)
                                                 << "): the crash point did not fire";
        if (WTERMSIG(status) != SIGKILL)
            return ::testing::AssertionFailure() << "child died from signal " << WTERMSIG(status);
        return ::testing::AssertionSuccess();
    }
    static ::testing::AssertionResult exitedClean(int status) {
        if (status >= 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0)
            return ::testing::AssertionSuccess();
        return ::testing::AssertionFailure()
               << "child did not exit with 0 (status " << status << ")";
    }

    fs::path journalPath() const { return db_ / dbdir::kJournalFile; }

    // Pad na `point`, oporavak, usporedba sa očekivanim stanjem.
    void crashAndVerify(const Scenario& sc, const Refs& refs, const std::string& point,
                        bool expectAfter) {
        SCOPED_TRACE(sc.name + " @ " + point);
        resetDb();
        ASSERT_TRUE(killed(runOp(sc, point)));
        const Snapshot got = snapshotOf(db_);
        const Snapshot& want = expectAfter ? refs.after : refs.before;
        EXPECT_EQ(diff(got, want), "")
            << (expectAfter ? "expected state AFTER" : "expected state BEFORE");
        EXPECT_FALSE(fs::exists(journalPath()));
    }

    fs::path root_, db_, pristine_;
};

// =====================================================================================
// Kontrola: bez pada dijete potvrđuje naredbu (referenca "poslije" je doista ono što commit daje)
// =====================================================================================

TEST_F(CrashTest, ControlNoCrashChildCommitsEverything) {
    for (const Scenario& sc :
         {insertScenario("insertBig", 100, 600, 100), updateMoveScenario(300, 100, 1500, 2),
          deleteMiddleScenario(), mixedScenario(), newTableScenario("newTable", 400)}) {
        SCOPED_TRACE(sc.name);
        const Refs refs = makeRefs(sc);
        seedPristine(sc);
        ASSERT_TRUE(exitedClean(runOp(sc, "")));
        EXPECT_TRUE(fs::exists(db_ / dbdir::tableFileName(kT)));
        EXPECT_FALSE(fs::exists(journalPath())); // commit je obrisao journal
        EXPECT_EQ(diff(snapshotOf(db_), refs.after), "");
        // Točka koja se ne pogodi nema učinka (n veći od broja pogodaka): naredba je potvrđena.
        resetDb();
        ASSERT_TRUE(exitedClean(runOp(sc, "evict_write:100000")));
        EXPECT_EQ(diff(snapshotOf(db_), refs.after), "");
        std::error_code ec;
        fs::remove_all(root_ / "pristine", ec);
    }
}

// =====================================================================================
// C1. INSERT s poolom od 8 stranica: sve ili ništa
// =====================================================================================

struct PointCase {
    const char* point;
    bool after;
};

class CrashInsertPoint : public CrashTest, public ::testing::WithParamInterface<PointCase> {};

TEST_P(CrashInsertPoint, BigInsertIsAllOrNothing) {
    const Scenario sc = insertScenario("insertBig", 100, 600, 100);
    const Refs refs = makeRefs(sc);
    // Naredba stvarno izbacuje stranice (inače evict_write ne bi bio dosegnut).
    ASSERT_GT(refs.after.tblBytes / kPageBytes, 2 * kCap);
    seedPristine(sc);
    crashAndVerify(sc, refs, GetParam().point, GetParam().after);
    // Tablica nije narasla: bez viška stranica nakon vraćanja.
    if (!GetParam().after)
        EXPECT_EQ(snapshotOf(db_).tblBytes, refs.before.tblBytes);
}

INSTANTIATE_TEST_SUITE_P(
    Points, CrashInsertPoint,
    ::testing::Values(PointCase{"journal_synced", false}, PointCase{"mid_flush", false},
                      PointCase{"after_rows", false}, PointCase{"evict_write", false},
                      PointCase{"evict_write:3", false}, PointCase{"after_commit", true}),
    [](const ::testing::TestParamInfo<PointCase>& i) {
        std::string n = i.param.point;
        std::replace(n.begin(), n.end(), ':', '_');
        return n;
    });

// Mala naredba (bez izbacivanja): iste točke, uključujući nulte promjene.
TEST_F(CrashTest, SmallInsertAllOrNothingAtEveryCommitPoint) {
    const Scenario sc = insertScenario("insertSmall", 60, 20, 100);
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    for (const char* p : {"journal_synced", "mid_flush", "after_rows"})
        crashAndVerify(sc, refs, p, false);
    crashAndVerify(sc, refs, "after_commit", true);
}

// Nakon oporavka baza je uporabljiva: nova naredba prolazi, trajna je i indeksi se slažu.
TEST_F(CrashTest, DatabaseIsUsableAfterRecovery) {
    const Scenario sc = insertScenario("insertBig", 100, 600, 100);
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    ASSERT_TRUE(killed(runOp(sc, "evict_write:2")));
    {
        auto s = openDb(db_, kCap);
        s->beginStatement();
        s->insert(kT, mkRow(777777, 100));
        s->commitStatement();
    }
    const Snapshot got = snapshotOf(db_); // ponovno otvaranje + provjera indeksa
    EXPECT_EQ(got.rows.size(), refs.before.rows.size() + 1);
    EXPECT_FALSE(fs::exists(journalPath()));
}

// =====================================================================================
// C2. UPDATE (seljenje retka) i DELETE iz sredine: RID-ovi stabilni, stanje staro ili novo
// =====================================================================================

TEST_F(CrashTest, UpdateThatMovesRowsKeepsRidsStableAndIsAllOrNothing) {
    const Scenario sc = updateMoveScenario(300, 100, 1500, 2);
    const Refs refs = makeRefs(sc);
    // RID-ovi su stabilni i u referenci: isti skup RID-ova prije i poslije (redak se seli
    // iza forward pointera, a scan ga i dalje vraća pod izvornim RID-om).
    std::vector<std::string> ridsBefore, ridsAfter;
    for (const auto& r : refs.before.rows)
        ridsBefore.push_back(r.substr(0, r.find(' ')));
    for (const auto& r : refs.after.rows)
        ridsAfter.push_back(r.substr(0, r.find(' ')));
    ASSERT_EQ(ridsBefore, ridsAfter) << "UPDATE changed the RIDs of rows (reference run)";
    ASSERT_GT(refs.after.tblBytes, refs.before.tblBytes) << "rows did not move to new pages";
    seedPristine(sc);
    for (const char* p : {"journal_synced", "mid_flush", "after_rows"})
        crashAndVerify(sc, refs, p, false);
    crashAndVerify(sc, refs, "after_commit", true);
}

TEST_F(CrashTest, DeleteFromTheMiddleKeepsOtherRidsAndIsAllOrNothing) {
    const Scenario sc = deleteMiddleScenario();
    const Refs refs = makeRefs(sc);
    ASSERT_EQ(refs.before.rows.size() - refs.after.rows.size(), 100u);
    // Preostali RID-ovi su podskup izvornih (nitko se nije pomaknuo), obrisani se ne vraćaju.
    for (const auto& r : refs.after.rows) {
        EXPECT_NE(std::find(refs.before.rows.begin(), refs.before.rows.end(), r),
                  refs.before.rows.end())
            << "row changed RID or content: " << r;
    }
    seedPristine(sc);
    for (const char* p : {"journal_synced", "mid_flush", "after_rows"})
        crashAndVerify(sc, refs, p, false);
    crashAndVerify(sc, refs, "after_commit", true);
}

TEST_F(CrashTest, MixedStatementIsAllOrNothingAtEveryPoint) {
    const Scenario sc = mixedScenario();
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    for (const char* p : {"journal_synced", "mid_flush", "after_rows", "evict_write"})
        crashAndVerify(sc, refs, p, false);
    crashAndVerify(sc, refs, "after_commit", true);
}

// =====================================================================================
// C3. Pad usred oporavka (idempotentnost kroz stvarni proces)
// =====================================================================================

TEST_F(CrashTest, CrashDuringRecoveryThenFinishRecovery) {
    const std::vector<Scenario> scenarios = {insertScenario("insertBig", 100, 600, 100),
                                             updateMoveScenario(300, 100, 1500, 2),
                                             deleteMiddleScenario(), mixedScenario()};
    for (const Scenario& sc : scenarios) {
        const Refs refs = makeRefs(sc);
        seedPristine(sc);
        for (const char* first : {"journal_synced", "mid_flush", "after_rows", "evict_write"}) {
            // DELETE iz sredine drži najviše ~5 prljavih stranica: nema izbacivanja, pa
            // evict_write nije dosežan (ostale naredbe ga dosežu).
            if (sc.name == "deleteMiddle" && std::string(first) == "evict_write")
                continue;
            // Journal::replay zove crashPoint("mid_recovery") samo nakon PRVE vraćene stranice,
            // pa n > 1 nikad ne okida (rupa u pokrivenosti, vidi izvještaj).
            for (const char* rec : {"mid_recovery"}) {
                SCOPED_TRACE(sc.name + " first=" + first + " recovery=" + rec);
                resetDb();
                ASSERT_TRUE(killed(runOp(sc, first)));
                ASSERT_TRUE(fs::exists(journalPath())) << "journal must exist after the crash";
                // Dijete koje oporavlja pogine usred oporavka: journal još mora postojati.
                ASSERT_TRUE(killed(runRecovery(rec)));
                ASSERT_TRUE(fs::exists(journalPath()))
                    << "journal must survive a crash in recovery";
                // Treće otvaranje dovršava oporavak: isto stanje kao da pada nije bilo.
                EXPECT_EQ(diff(snapshotOf(db_), refs.before), "");
                EXPECT_FALSE(fs::exists(journalPath()));
            }
        }
    }
}

TEST_F(CrashTest, RecoveryCrashedTwiceInARowStillRecovers) {
    const Scenario sc = mixedScenario();
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    ASSERT_TRUE(killed(runOp(sc, "after_rows")));
    ASSERT_TRUE(killed(runRecovery("mid_recovery")));
    ASSERT_TRUE(killed(runRecovery("mid_recovery")));
    ASSERT_TRUE(killed(runRecovery("mid_recovery")));
    ASSERT_TRUE(fs::exists(journalPath()));
    EXPECT_EQ(diff(snapshotOf(db_), refs.before), "");
    EXPECT_FALSE(fs::exists(journalPath()));
}

// Oporavak koji uspije (dijete izlazi s 0) i drugi oporavak odmah poslije: no-op, isto stanje.
TEST_F(CrashTest, RecoveryAfterRecoveryIsNoOp) {
    const Scenario sc = updateMoveScenario(300, 100, 1500, 2);
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    ASSERT_TRUE(killed(runOp(sc, "after_rows")));
    ASSERT_TRUE(exitedClean(runRecovery("")));
    EXPECT_FALSE(fs::exists(journalPath()));
    ASSERT_TRUE(exitedClean(runRecovery("")));
    EXPECT_EQ(diff(snapshotOf(db_), refs.before), "");
}

// =====================================================================================
// C4. Journal s djelomičnim zapisom
// =====================================================================================

// Kopija stanja odmah nakon pada na journal_synced: journal je cijel, a .tbl netaknut. Rezanje
// journala na proizvoljnu duljinu oponaša pad prije nego što je journal došao na disk, a .tbl
// tada nikad nije dirnut (pravilo "journal prije podataka"), pa je jedino ispravno stanje "prije".
TEST_F(CrashTest, TruncatedJournalAtAnyOffsetRecoversToBefore) {
    for (const Scenario& sc : {updateMoveScenario(300, 100, 1500, 2), mixedScenario(),
                               newTableScenario("newTableSmall", 3)}) {
        SCOPED_TRACE(sc.name);
        const Refs refs = makeRefs(sc);
        seedPristine(sc);
        // Pool veći od podataka: nijedno izbacivanje prije commita, pa je .tbl na
        // journal_synced doista netaknut (premisa testa, provjerena niže).
        ASSERT_TRUE(killed(runOp(sc, "journal_synced", 256)));
        ASSERT_TRUE(fs::exists(journalPath()));
        EXPECT_EQ(slurp(db_ / dbdir::tableFileName(kT)),
                  slurp(pristine_ / dbdir::tableFileName(kT)))
            << "premise broken: .tbl changed before journal_synced";
        const std::uint64_t jsz = fs::file_size(journalPath());
        ASSERT_GT(jsz, 16u + 24u + 4096u);
        const fs::path snap = root_ / "snap";
        fs::remove_all(snap);
        fs::copy(db_, snap, fs::copy_options::recursive);

        // header (16 B): "LUSQLJNL" + version + page_size + rezervirano.
        // FILE_SIZE zapis: 16 + 0 + 8 = 24 B; PAGE zapis: 16 + 4096 + 8 B.
        const std::vector<std::uint64_t> cuts = {0,
                                                 1,
                                                 7,
                                                 8,
                                                 15,
                                                 16,
                                                 16 + 5,
                                                 16 + 16,
                                                 16 + 23,
                                                 16 + 24,
                                                 16 + 24 + 10,
                                                 16 + 24 + 16,
                                                 16 + 24 + 16 + 2000,
                                                 16 + 24 + 16 + 4096,
                                                 16 + 24 + 16 + 4096 + 7,
                                                 jsz - 8,
                                                 jsz - 1};
        for (std::uint64_t cut : cuts) {
            if (cut >= jsz)
                continue;
            SCOPED_TRACE("cut=" + std::to_string(cut) + " of " + std::to_string(jsz));
            fs::remove_all(db_);
            fs::copy(snap, db_, fs::copy_options::recursive);
            fs::resize_file(journalPath(), cut);
            EXPECT_EQ(diff(snapshotOf(db_), refs.before), "");
            EXPECT_FALSE(fs::exists(journalPath()));
        }
    }
}

// Zadnji zapis s promijenjenim bajtom (loš checksum) je kraj journala, ne korupcija.
TEST_F(CrashTest, CorruptedChecksumOfLastRecordIsEndOfJournal) {
    const Scenario sc = updateMoveScenario(300, 100, 1500, 2);
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    ASSERT_TRUE(killed(runOp(sc, "journal_synced")));
    const std::uint64_t jsz = fs::file_size(journalPath());
    {
        std::fstream f(journalPath(), std::ios::in | std::ios::out | std::ios::binary);
        ASSERT_TRUE(f.good());
        f.seekp(static_cast<std::streamoff>(jsz) - 3);
        const char x = '\x5a';
        f.write(&x, 1);
    }
    EXPECT_EQ(diff(snapshotOf(db_), refs.before), "");
    EXPECT_FALSE(fs::exists(journalPath()));
}

// Pad već kod prvog izbacivanja stranice na vrlo velikoj naredbi (journal pun zapisa).
TEST_F(CrashTest, CrashAtFirstEvictionOfVeryLargeStatement) {
    const Scenario sc = insertScenario("hugeInsert", 200, 3000, 400);
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    crashAndVerify(sc, refs, "evict_write:1", false);
}

// Pad usred proširenja datoteke: .tbl nije višekratnik od 4096 pa Pager::pageCount baca corrupt.
// Oporavak mora to popraviti PRIJE nego itko pročita; zato je redoslijed recover -> attach.
TEST_F(CrashTest, TornFileExtensionIsRepairedByRecoveryBeforeAttach) {
    const Scenario sc = insertScenario("insertBig", 100, 600, 100);
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    ASSERT_TRUE(killed(runOp(sc, "journal_synced")));
    const fs::path tbl = db_ / dbdir::tableFileName(kT);
    {
        // Cijela višak stranica + polovica sljedeće (naredba je proširila datoteku, pa pala).
        std::ofstream f(tbl, std::ios::app | std::ios::binary);
        const std::string junk(static_cast<std::size_t>(kPageBytes + 1234), '\xab');
        f.write(junk.data(), static_cast<std::streamsize>(junk.size()));
    }
    ASSERT_NE(fs::file_size(tbl) % kPageBytes, 0u);
    {
        // Bez oporavka attach puca (to je razlog redoslijeda).
        PersistentStorage s(db_, kCap);
        EXPECT_THROW(s.attachTable(kT, kTypes), LusqlError);
    }
    EXPECT_EQ(diff(snapshotOf(db_), refs.before), "");
    EXPECT_EQ(fs::file_size(tbl), refs.before.tblBytes);
}

// Sve stranice su zapisane, ali zadnja je poderana (polovica bajtova).
TEST_F(CrashTest, TornLastPageAfterRowsWrittenRecoversToBefore) {
    const Scenario sc = insertScenario("insertBig", 100, 600, 100);
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    ASSERT_TRUE(killed(runOp(sc, "after_rows")));
    const fs::path tbl = db_ / dbdir::tableFileName(kT);
    ASSERT_GT(fs::file_size(tbl), refs.before.tblBytes);
    fs::resize_file(tbl, fs::file_size(tbl) - 1500);
    EXPECT_EQ(diff(snapshotOf(db_), refs.before), "");
    EXPECT_EQ(fs::file_size(tbl), refs.before.tblBytes);
}

// =====================================================================================
// C5. Podaci 10-50x veći od poola uz stvarni pad
// =====================================================================================

TEST_F(CrashTest, HugeInsertCrashAtVariousEvictionsRecoversToBefore) {
    const Scenario sc = insertScenario("hugeInsert", 200, 3000, 400);
    const Refs refs = makeRefs(sc);
    // naredba dira >= 10x više stranica od kapaciteta poola
    const std::uint64_t grown = (refs.after.tblBytes - refs.before.tblBytes) / kPageBytes;
    ASSERT_GE(grown, 10 * kCap);
    ASSERT_LE(grown, 50 * 8 * kCap); // razumna gornja granica da test ostane brz
    seedPristine(sc);
    for (const char* p : {"evict_write:1", "evict_write:2", "evict_write:17", "evict_write:64",
                          "evict_write:200", "mid_flush", "after_rows", "journal_synced"})
        crashAndVerify(sc, refs, p, false);
    crashAndVerify(sc, refs, "after_commit", true);
}

TEST_F(CrashTest, HugeUpdateTouchingManyPagesCrashAtVariousEvictions) {
    const Scenario sc = updateMoveScenario(1500, 300, 700, 1);
    const Refs refs = makeRefs(sc);
    ASSERT_GE(refs.before.tblBytes / kPageBytes, 10 * kCap); // već izvorno >= 10x pool
    seedPristine(sc);
    for (const char* p :
         {"evict_write:1", "evict_write:9", "evict_write:60", "mid_flush", "after_rows"})
        crashAndVerify(sc, refs, p, false);
    crashAndVerify(sc, refs, "after_commit", true);
}

// Kontrola za C5: nakon oporavka sa stvarnim limitom pool nikad ne prelazi kapacitet ni dok
// čita sve podatke (snapshotOf to provjerava), a nema zaostalih .tmp ni journala.
TEST_F(CrashTest, NoStrayFilesAfterHugeRecovery) {
    const Scenario sc = insertScenario("hugeInsert", 200, 3000, 400);
    const Refs refs = makeRefs(sc);
    seedPristine(sc);
    ASSERT_TRUE(killed(runOp(sc, "evict_write:33")));
    const Snapshot got = snapshotOf(db_);
    for (const std::string& f : got.files) {
        EXPECT_EQ(f.find(".tmp"), std::string::npos) << f;
        EXPECT_EQ(f.find("journal"), std::string::npos) << f;
    }
    EXPECT_EQ(diff(got, refs.before), "");
}

// =====================================================================================
// C6. Naredba koja stvara novu tablicu
// =====================================================================================

class CrashNewTable : public CrashTest, public ::testing::WithParamInterface<PointCase> {};

TEST_P(CrashNewTable, NewTableFileIsRemovedOrFullyPresent) {
    for (const auto& [name, rows] : {std::pair<const char*, int>{"newTableSmall", 3},
                                     std::pair<const char*, int>{"newTableBig", 400}}) {
        const std::string point = GetParam().point;
        // evict_write se u maloj naredbi ne doseže (nema izbacivanja)
        if (point.rfind("evict_write", 0) == 0 && rows < 100)
            continue;
        const Scenario sc = newTableScenario(name, rows);
        const Refs refs = makeRefs(sc);
        seedPristine(sc);
        crashAndVerify(sc, refs, point, GetParam().after);
        SCOPED_TRACE(std::string(name) + " @ " + point);
        // Stanje druge tablice nakon oporavka.
        PersistentStorage s(db_, kCap);
        s.recoverFromJournal();
        s.attachTable(kT, kTypes);
        s.attachTable(kT2, kTypes);
        if (GetParam().after) {
            EXPECT_EQ(s.rowCount(kT2), static_cast<std::size_t>(rows));
            EXPECT_EQ(drain(s, kT2).size(), static_cast<std::size_t>(rows));
        } else {
            EXPECT_EQ(s.rowCount(kT2), 0u);
            EXPECT_TRUE(drain(s, kT2).empty());
            EXPECT_FALSE(fs::exists(db_ / dbdir::tableFileName(kT2)))
                << "file of the new table survived";
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Points, CrashNewTable,
                         ::testing::Values(PointCase{"journal_synced", false},
                                           PointCase{"mid_flush", false},
                                           PointCase{"after_rows", false},
                                           PointCase{"evict_write", false},
                                           PointCase{"after_commit", true}),
                         [](const ::testing::TestParamInfo<PointCase>& i) {
                             std::string n = i.param.point;
                             std::replace(n.begin(), n.end(), ':', '_');
                             return n;
                         });

// =====================================================================================
// C5. DDL i commit točka cataloga (korak 11c.3): pad oko rename-a catalog.bin
//   catalog_tmp_written = novi catalog je u catalog.tmp, ali još nije preimenovan => staro stanje
//   catalog_renamed     = catalog.bin je zamijenjen, a storage naredba nije dovršena => novo stanje
// Dijete izvršava Engine nad PersistentStorage-om (seed bez pada, pa DDL s padom). Roditelj
// otvara bazu kao pri pokretanju: removeStaleTmp, catalog.bin, attachTable po cataloguu, indeksi.
// =====================================================================================

struct OpenedDisk {
    std::optional<Catalog> catalog;
    std::unique_ptr<PersistentStorage> storage;
};

// Redoslijed pokretanja iz §9 (bez Enginea, kojeg još nije moguće pokrenuti nad postojećom bazom).
OpenedDisk openFromCatalog(const fs::path& dir) {
    OpenedDisk o;
    dbdir::removeStaleTmp(dir);
    const auto bytes = dbdir::readFile(dir / dbdir::kCatalogFile);
    if (!bytes)
        return o;
    o.catalog = Catalog::deserialize(*bytes);
    o.storage = std::make_unique<PersistentStorage>(dir, kCap);
    o.storage->recoverFromJournal();
    for (const TableSchema* t : o.catalog->tables()) {
        std::vector<Type> types;
        for (const ColumnDef& c : t->columns)
            types.push_back(c.type);
        o.storage->attachTable(t->id, std::move(types));
        for (const IndexDef& d : t->indexes)
            o.storage->createIndex(t->id, d.name, *t->columnIndex(d.column), d.kind);
    }
    return o;
}

std::vector<std::string> tableNames(const Catalog& c) {
    std::vector<std::string> names;
    for (const TableSchema* t : c.tables())
        names.push_back(t->name);
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<Row> rowsOf(StorageEngine& s, TableId id) {
    std::vector<Row> out;
    for (auto& item : drain(s, id))
        out.push_back(item.second);
    return out;
}

std::vector<TableId> tblFiles(const fs::path& dir) {
    return dbdir::listTableFiles(dir);
}

const std::vector<Row> kRowsA{
    {makeInt(1), makeText("x")}, {makeInt(2), makeText("y")}, {makeInt(3), Value{kNull}}};

class CrashDdl : public CrashTest {
  protected:
    void fresh() {
        std::error_code ec;
        fs::remove_all(db_, ec);
        fs::create_directories(db_);
    }
    // point == "-" je kontrola bez pada. Vraća true ako je ishod očekivan.
    ::testing::AssertionResult run(const std::string& scenario, const std::string& point) {
        fresh();
        const int st = runJob("", "ddl|" + db_.string() + "|" + std::to_string(kCap) + "|" +
                                      scenario + "|" + point);
        return point == "-" ? exitedClean(st) : killed(st);
    }

    // ---- CREATE TABLE ----
    void verifyCreate(bool applied) {
        auto o = openFromCatalog(db_);
        ASSERT_TRUE(o.catalog.has_value());
        EXPECT_FALSE(fs::exists(db_ / dbdir::kCatalogTmpFile));
        const std::vector<std::string> wantNames =
            applied ? std::vector<std::string>{"a", "u"} : std::vector<std::string>{"a"};
        EXPECT_EQ(tableNames(*o.catalog), wantNames);
        const TableId idA = o.catalog->findTable("a")->id;
        EXPECT_EQ(rowsOf(*o.storage, idA), kRowsA);
        EXPECT_EQ(tblFiles(db_), std::vector<TableId>{idA}); // CREATE TABLE ne stvara .tbl
        if (applied) {
            const TableSchema* u = o.catalog->findTable("u");
            ASSERT_NE(u, nullptr);
            EXPECT_EQ(o.storage->rowCount(u->id), 0u);
            EXPECT_TRUE(drain(*o.storage, u->id).empty());
            EXPECT_FALSE(fs::exists(db_ / dbdir::tableFileName(u->id)));
            // Tablica je uporabljiva: prvi insert stvara datoteku.
            o.storage->beginStatement();
            o.storage->insert(u->id, Row{makeInt(5)});
            o.storage->commitStatement();
            EXPECT_TRUE(fs::exists(db_ / dbdir::tableFileName(u->id)));
        }
    }

    // ---- DROP TABLE ----
    // crashed: DDL je potvrđen, ali unlink nije stigao => datoteka je siroče (kontrola je briše).
    void verifyDrop(bool applied, bool crashed) {
        const std::vector<TableId> filesBefore = tblFiles(db_);
        auto o = openFromCatalog(db_);
        ASSERT_TRUE(o.catalog.has_value());
        EXPECT_FALSE(fs::exists(db_ / dbdir::kCatalogTmpFile));
        const std::vector<Row> rowsB{{makeInt(10)}, {makeInt(20)}};
        if (!applied) {
            EXPECT_EQ(tableNames(*o.catalog), (std::vector<std::string>{"a", "b"}));
            EXPECT_EQ(filesBefore, (std::vector<TableId>{1, 2}));
            EXPECT_EQ(rowsOf(*o.storage, o.catalog->findTable("a")->id), kRowsA);
            EXPECT_EQ(rowsOf(*o.storage, o.catalog->findTable("b")->id), rowsB);
            EXPECT_EQ(dbdir::removeOrphanTableFiles(db_, {1, 2}), std::vector<TableId>{});
            return;
        }
        EXPECT_EQ(tableNames(*o.catalog), std::vector<std::string>{"b"});
        const TableId idB = o.catalog->findTable("b")->id;
        EXPECT_EQ(idB, 2u);
        EXPECT_EQ(rowsOf(*o.storage, idB), rowsB);
        if (crashed) {
            EXPECT_EQ(filesBefore, (std::vector<TableId>{1, 2})); // 1.tbl je siroče
            EXPECT_EQ(dbdir::removeOrphanTableFiles(db_, {idB}), std::vector<TableId>{1});
        } else {
            EXPECT_EQ(filesBefore, std::vector<TableId>{2});
            EXPECT_TRUE(dbdir::removeOrphanTableFiles(db_, {idB}).empty());
        }
        EXPECT_EQ(tblFiles(db_), std::vector<TableId>{idB});
        EXPECT_EQ(rowsOf(*o.storage, idB), rowsB); // čišćenje nije taknulo živu tablicu
    }

    // ---- ADD COLUMN ----
    void verifyAlter(bool applied) {
        auto o = openFromCatalog(db_);
        ASSERT_TRUE(o.catalog.has_value());
        const TableSchema* a = o.catalog->findTable("a");
        ASSERT_NE(a, nullptr);
        EXPECT_EQ(a->columns.size(), applied ? 3u : 2u);
        const auto rows = rowsOf(*o.storage, a->id);
        ASSERT_EQ(rows.size(), 3u);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            ASSERT_EQ(rows[i].size(), applied ? 3u : 2u);
            EXPECT_EQ(rows[i][0], kRowsA[i][0]);
            EXPECT_EQ(rows[i][1], kRowsA[i][1]);
            if (applied)
                EXPECT_TRUE(isNull(rows[i][2])); // red kraći od sheme daje NULL
        }
        // .tbl se ne prepisuje: bajtovi su isti u sva tri ishoda (referenca u prvom pozivu).
        const std::string bytes = slurp(db_ / dbdir::tableFileName(a->id));
        if (alterTbl_.empty())
            alterTbl_ = bytes;
        EXPECT_EQ(bytes, alterTbl_);
    }

    // ---- CREATE INDEX ----
    void verifyIndex(bool applied) {
        auto o = openFromCatalog(db_); // indeksi se grade pri otvaranju
        ASSERT_TRUE(o.catalog.has_value());
        const TableSchema* a = o.catalog->findTable("a");
        ASSERT_NE(a, nullptr);
        EXPECT_EQ(a->indexes.size(), applied ? 2u : 1u);
        EXPECT_EQ(a->id, kT);
        EXPECT_EQ(rowsOf(*o.storage, kT), kRowsA);
        expectIndexMatchesScan(*o.storage, "ix_old", 1);
        if (applied) {
            expectIndexMatchesScan(*o.storage, "ix", 0);
            EXPECT_EQ(o.storage->index(kT, "ix").lookup(makeInt(2)).size(), 1u);
        } else {
            EXPECT_THROW(o.storage->index(kT, "ix"), InternalError);
        }
    }

    std::string alterTbl_;
};

TEST_F(CrashDdl, ControlWithoutCrashAppliesEveryDdl) {
    ASSERT_TRUE(run("create", "-"));
    verifyCreate(true);
    ASSERT_TRUE(run("drop", "-"));
    verifyDrop(true, false);
    ASSERT_TRUE(run("alter", "-"));
    verifyAlter(true);
    ASSERT_TRUE(run("index", "-"));
    verifyIndex(true);
}

TEST_F(CrashDdl, CreateTableCrashBeforeRenameLeavesNoTable) {
    ASSERT_TRUE(run("create", "catalog_tmp_written"));
    EXPECT_TRUE(fs::exists(db_ / dbdir::kCatalogTmpFile)); // dokaz da je pad na toj točki
    verifyCreate(false);
}

TEST_F(CrashDdl, CreateTableCrashAfterRenameHasTableWithoutFileAndZeroRows) {
    ASSERT_TRUE(run("create", "catalog_renamed"));
    EXPECT_FALSE(fs::exists(db_ / dbdir::kCatalogTmpFile));
    verifyCreate(true);
}

TEST_F(CrashDdl, DropTableCrashBeforeRenameKeepsEverything) {
    ASSERT_TRUE(run("drop", "catalog_tmp_written"));
    verifyDrop(false, true);
}

TEST_F(CrashDdl, DropTableCrashAfterRenameLeavesOrphanFileThatCleanupRemoves) {
    ASSERT_TRUE(run("drop", "catalog_renamed"));
    verifyDrop(true, true);
}

TEST_F(CrashDdl, AddColumnCrashAfterRenamePadsOldRowsWithNull) {
    ASSERT_TRUE(run("alter", "catalog_renamed"));
    verifyAlter(true);
}

TEST_F(CrashDdl, AddColumnCrashBeforeRenameKeepsOldWidth) {
    ASSERT_TRUE(run("alter", "catalog_tmp_written"));
    verifyAlter(false);
}

TEST_F(CrashDdl, AddColumnTblBytesIdenticalInAllOutcomes) {
    // Isti seed u svim ishodima => isti bajtovi .tbl (ADD COLUMN ga ne prepisuje).
    for (const char* point : {"catalog_tmp_written", "catalog_renamed", "-"}) {
        SCOPED_TRACE(point);
        ASSERT_TRUE(run("alter", point));
        verifyAlter(std::string(point) != "catalog_tmp_written");
    }
}

TEST_F(CrashDdl, CreateIndexCrashAfterRenameIsRebuiltOnReopenAndMatchesScan) {
    ASSERT_TRUE(run("index", "catalog_renamed"));
    verifyIndex(true);
}

TEST_F(CrashDdl, CreateIndexCrashBeforeRenameHasNoNewIndex) {
    ASSERT_TRUE(run("index", "catalog_tmp_written"));
    verifyIndex(false);
}

// Nakon oporavka baza je uporabljiva: sljedeći DDL i DML prolaze i spremaju se.
TEST_F(CrashDdl, DatabaseIsUsableAfterCrashBeforeRename) {
    ASSERT_TRUE(run("create", "catalog_tmp_written"));
    {
        auto o = openFromCatalog(db_);
        ASSERT_TRUE(o.catalog.has_value());
        // Zaostali tmp je obrisan pri otvaranju; novi zapis cataloga prolazi.
        Catalog next = *o.catalog;
        const TableId id = next.createTable("u", {ColumnDef{"x", Type::Integer}});
        o.storage->beginStatement();
        o.storage->createTable(id, {Type::Integer});
        o.storage->persistCatalog(next.serialize());
        o.storage->commitStatement();
    }
    verifyCreate(true);
}

} // namespace
} // namespace lusql

// Testovi PersistentStorage (korak 11c.2) bez pada procesa: ugovor naspram InMemoryStorage,
// trajnost kroz ponovno otvaranje, rollback (stranice, veličine datoteka, indeksi), odgođeni
// unlink, pool, otrovano stanje. Testovi s fork()/kill -9 su zasebno (DIO 2).
#include "storage/persistent_storage.h"

#include "index/index.h"
#include "lusql/error.h"
#include "storage/db_dir.h"
#include "storage/fault.h"
#include "storage/in_memory_storage.h"

#include <gtest/gtest.h>

#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <regex>
#include <string>
#include <utility>
#include <vector>

namespace lusql {
namespace {

namespace fs = std::filesystem;

constexpr TableId kT = 1;
const std::vector<Type> kTypes{Type::Integer, Type::Text, Type::Integer};

Row mkRow(std::int64_t i, std::size_t pad = 20) {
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

template <class F> std::string outcome(F&& f) {
    try {
        f();
        return "ok";
    } catch (const LusqlError& e) {
        return e.what();
    } catch (...) {
        return "non-lusql exception";
    }
}

std::string norm(const std::string& s) {
    return std::regex_replace(s, std::regex("\\(\\d+,\\d+\\)"), "(R)");
}

class Log {
  public:
    template <class F> void step(const std::string& label, F&& f) {
        text += label + " -> " + norm(outcome(std::forward<F>(f))) + "\n";
    }
    std::string text;
};

// Brisanje prava na pisanje u direktoriju (unlink/stvaranje datoteke tada ne uspijevaju); RAII
// vraća prava da bi se direktorij mogao pospremiti.
class DirReadOnly {
  public:
    explicit DirReadOnly(fs::path d) : d_(std::move(d)) {
        fs::permissions(d_, fs::perms::owner_write, fs::perm_options::remove);
    }
    ~DirReadOnly() { release(); }
    void release() {
        std::error_code ec;
        fs::permissions(d_, fs::perms::owner_write, fs::perm_options::add, ec);
    }
    DirReadOnly(const DirReadOnly&) = delete;
    DirReadOnly& operator=(const DirReadOnly&) = delete;

  private:
    fs::path d_;
};

class PersistentStorageTest : public ::testing::Test {
  protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        std::string name = info->name();
        for (char& c : name) {
            if (c == '/')
                c = '_';
        }
        dir_ =
            fs::temp_directory_path() / ("lusql_pstore_" + std::to_string(::getpid()) + "_" + name);
        std::error_code ec;
        fs::permissions(dir_, fs::perms::owner_all, fs::perm_options::add, ec);
        fs::remove_all(dir_, ec);
        fs::create_directories(dir_);
    }
    void TearDown() override {
        std::error_code ec;
        fs::permissions(dir_, fs::perms::owner_all, fs::perm_options::add, ec);
        fs::remove_all(dir_, ec);
    }

    fs::path jpath() const { return dir_ / dbdir::kJournalFile; }
    fs::path tbl(TableId t = kT) const { return dir_ / dbdir::tableFileName(t); }

    std::unique_ptr<PersistentStorage>
    open(std::size_t cap = PersistentStorage::kDefaultPoolCapacity) {
        auto s = std::make_unique<PersistentStorage>(dir_, cap);
        s->recoverFromJournal();
        return s;
    }

    // Ponovno otvaranje u redoslijedu pokretanja iz §9 (+ indeksi).
    std::unique_ptr<PersistentStorage>
    reopen(std::size_t cap = PersistentStorage::kDefaultPoolCapacity,
           std::vector<Type> types = kTypes) {
        auto s = open(cap);
        s->attachTable(kT, std::move(types));
        return s;
    }

    static void stmt(StorageEngine& s, const std::function<void()>& body) {
        s.beginStatement();
        body();
        s.commitStatement();
    }

    // Tablica 1 s n redaka, potvrđeno; vraća storage.
    std::unique_ptr<PersistentStorage> populated(int n, std::size_t cap, bool withIndexes = true,
                                                 std::size_t pad = 100) {
        auto s = open(cap);
        s->createTable(kT, kTypes);
        if (withIndexes) {
            s->createIndex(kT, "ix_id", 0, IndexKind::Hash);
            s->createIndex(kT, "ix_name", 1, IndexKind::BTree);
            s->createIndex(kT, "ix_k", 2, IndexKind::BTree);
        }
        stmt(*s, [&] {
            for (int i = 0; i < n; ++i)
                s->insert(kT, mkRow(i, pad));
        });
        return s;
    }

    // Upit preko indeksa i preko punog scana moraju dati iste retke (i iste RID-ove).
    static void expectIndexMatchesScan(StorageEngine& s, TableId id, const std::string& idx,
                                       std::size_t col) {
        const auto rows = drain(s, id);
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
        const Index& ix = s.index(id, idx);
        EXPECT_EQ(ix.entryCount(), nonNull) << idx;
        EXPECT_EQ(ix.keyCount(), byKey.size()) << idx;
        for (const auto& [k, rids] : byKey)
            EXPECT_EQ(ix.lookup(keyValue.at(k)), rids) << idx << " key " << k;
    }

    static void expectAllIndexesMatch(StorageEngine& s) {
        expectIndexMatchesScan(s, kT, "ix_id", 0);
        expectIndexMatchesScan(s, kT, "ix_name", 1);
        expectIndexMatchesScan(s, kT, "ix_k", 2);
    }

    // Teška naredba: briše, mijenja ključeve, produljuje retke (relokacija) i dodaje nove.
    static void mutateHeavily(StorageEngine& s) {
        const auto rows = drain(s, kT);
        for (std::size_t k = 0; k < rows.size(); ++k) {
            const RID rid = rows[k].first;
            Row r = rows[k].second;
            if (k % 5 == 0) {
                s.remove(kT, rid);
            } else if (k % 3 == 0) {
                r[0] = makeInt(100000 + static_cast<std::int64_t>(k));
                r[1] = makeText(std::string(1500, 'L') + std::to_string(k));
                s.update(kT, rid, r);
            } else if (k % 7 == 1) {
                r[2] = kNull;
                s.update(kT, rid, r);
            }
        }
        for (int i = 0; i < 400; ++i)
            s.insert(kT, mkRow(5000 + i, 200));
    }

    // Provjera ugovora: isti ishod za InMemoryStorage i PersistentStorage, i doslovno očekivano.
    void expectSameOutcome(const std::function<std::string(StorageEngine&)>& scenario,
                           const std::string& expected) {
        InMemoryStorage mem;
        const std::string a = scenario(mem);
        PersistentStorage ps(dir_);
        const std::string b = scenario(ps);
        EXPECT_EQ(a, expected) << "InMemoryStorage";
        EXPECT_EQ(b, expected) << "PersistentStorage";
    }

    fs::path dir_;
};

// =====================================================================================
// Ugovor: iste poruke grešaka kao InMemoryStorage
// =====================================================================================

TEST_F(PersistentStorageTest, ContractUnknownTableMessages) {
    const std::string m = "internal error: storage: unknown table id 99";
    std::string expected;
    for (const char* l : {"createIndex", "dropIndex", "index", "get", "update", "remove", "scan",
                          "rowCount", "insert", "addColumn", "dropTable"})
        expected += std::string(l) + " -> " + m + "\n";
    expectSameOutcome(
        [](StorageEngine& s) {
            Log l;
            l.step("createIndex", [&] { s.createIndex(99, "i", 0, IndexKind::Hash); });
            l.step("dropIndex", [&] { s.dropIndex(99, "i"); });
            l.step("index", [&] { s.index(99, "i"); });
            l.step("get", [&] { s.get(99, RID{1, 0}); });
            l.step("update", [&] { s.update(99, RID{1, 0}, Row{makeInt(1)}); });
            l.step("remove", [&] { s.remove(99, RID{1, 0}); });
            l.step("scan", [&] { s.scan(99); });
            l.step("rowCount", [&] { s.rowCount(99); });
            l.step("insert", [&] { s.insert(99, Row{makeInt(1)}); });
            l.step("addColumn", [&] { s.addColumn(99, Type::Text); });
            l.step("dropTable", [&] { s.dropTable(99); });
            return l.text;
        },
        expected);
}

TEST_F(PersistentStorageTest, ContractRowValidationMessages) {
    expectSameOutcome(
        [](StorageEngine& s) {
            Log l;
            s.createTable(1, {Type::Integer, Type::Text});
            const RID rid = s.insert(1, Row{makeInt(1), makeText("a")});
            l.step("short insert", [&] { s.insert(1, Row{makeInt(1)}); });
            l.step("long insert", [&] { s.insert(1, Row{makeInt(1), makeText("a"), makeInt(3)}); });
            l.step("type insert", [&] { s.insert(1, Row{makeText("a"), makeText("b")}); });
            l.step("null insert", [&] { s.insert(1, Row{kNull, kNull}); });
            l.step("short update", [&] { s.update(1, rid, Row{makeInt(1)}); });
            l.step("type update", [&] { s.update(1, rid, Row{makeInt(1), makeInt(2)}); });
            l.step("ok update", [&] { s.update(1, rid, Row{makeInt(2), makeText("b")}); });
            return l.text;
        },
        "short insert -> internal error: storage: row has 1 values, table 1 has 2 columns\n"
        "long insert -> internal error: storage: row has 3 values, table 1 has 2 columns\n"
        "type insert -> internal error: storage: type mismatch at column 0\n"
        "null insert -> ok\n"
        "short update -> internal error: storage: row has 1 values, table 1 has 2 columns\n"
        "type update -> internal error: storage: type mismatch at column 1\n"
        "ok update -> ok\n");
}

TEST_F(PersistentStorageTest, ContractRidMessagesAndErrorOrder) {
    expectSameOutcome(
        [](StorageEngine& s) {
            Log l;
            s.createTable(1, {Type::Integer});
            const RID gone = s.insert(1, Row{makeInt(1)});
            const RID live = s.insert(1, Row{makeInt(2)});
            const RID far{50, 0};
            l.step("get far", [&] { s.get(1, far); });
            l.step("update far", [&] { s.update(1, far, Row{makeInt(1)}); });
            l.step("remove far", [&] { s.remove(1, far); });
            l.step("get far slot", [&] { s.get(1, RID{gone.page + 1, 999}); });
            s.remove(1, gone);
            l.step("get deleted", [&] { s.get(1, gone); });
            l.step("update deleted", [&] { s.update(1, gone, Row{makeInt(1)}); });
            l.step("remove deleted", [&] { s.remove(1, gone); });
            // Redoslijed: greška RID-a prije greške reda.
            l.step("bad rid + bad width", [&] { s.update(1, far, Row{makeInt(1), makeInt(2)}); });
            l.step("bad rid + bad type", [&] { s.update(1, far, Row{makeText("x")}); });
            l.step("deleted rid + bad type", [&] { s.update(1, gone, Row{makeText("x")}); });
            l.step("live rid + bad type", [&] { s.update(1, live, Row{makeText("x")}); });
            // Nepostojeća tablica prije RID-a.
            l.step("unknown table + bad rid", [&] { s.get(77, far); });
            return l.text;
        },
        "get far -> internal error: storage: rid (R) out of range in table 1\n"
        "update far -> internal error: storage: rid (R) out of range in table 1\n"
        "remove far -> internal error: storage: rid (R) out of range in table 1\n"
        "get far slot -> internal error: storage: rid (R) out of range in table 1\n"
        "get deleted -> internal error: storage: rid (R) is deleted in table 1\n"
        "update deleted -> internal error: storage: rid (R) is deleted in table 1\n"
        "remove deleted -> internal error: storage: rid (R) is deleted in table 1\n"
        "bad rid + bad width -> internal error: storage: rid (R) out of range in table 1\n"
        "bad rid + bad type -> internal error: storage: rid (R) out of range in table 1\n"
        "deleted rid + bad type -> internal error: storage: rid (R) is deleted in table 1\n"
        "live rid + bad type -> internal error: storage: type mismatch at column 0\n"
        "unknown table + bad rid -> internal error: storage: unknown table id 77\n");
}

TEST_F(PersistentStorageTest, ContractCreateTableMessages) {
    expectSameOutcome(
        [](StorageEngine& s) {
            Log l;
            l.step("id 0", [&] { s.createTable(0, {Type::Integer}); });
            l.step("id 0 and no columns", [&] { s.createTable(0, {}); });
            l.step("no columns", [&] { s.createTable(1, {}); });
            l.step("ok", [&] { s.createTable(1, {Type::Integer}); });
            l.step("exists", [&] { s.createTable(1, {Type::Integer}); });
            l.step("exists and no columns", [&] { s.createTable(1, {}); });
            return l.text;
        },
        "id 0 -> internal error: storage: invalid table id 0\n"
        "id 0 and no columns -> internal error: storage: invalid table id 0\n"
        "no columns -> internal error: storage: table 1 has no columns\n"
        "ok -> ok\n"
        "exists -> internal error: storage: table id 1 already exists\n"
        "exists and no columns -> internal error: storage: table id 1 already exists\n");
}

TEST_F(PersistentStorageTest, ContractIndexMessages) {
    expectSameOutcome(
        [](StorageEngine& s) {
            Log l;
            s.createTable(1, {Type::Integer, Type::Text});
            s.insert(1, Row{makeInt(1), makeText("a")});
            l.step("create", [&] { s.createIndex(1, "i", 0, IndexKind::Hash); });
            l.step("duplicate", [&] { s.createIndex(1, "i", 0, IndexKind::Hash); });
            l.step("column range", [&] { s.createIndex(1, "j", 5, IndexKind::BTree); });
            l.step("duplicate + column range", [&] { s.createIndex(1, "i", 5, IndexKind::Hash); });
            l.step("dropIndex unknown", [&] { s.dropIndex(1, "zz"); });
            l.step("index unknown", [&] { s.index(1, "zz"); });
            l.step("index ok", [&] { s.index(1, "i"); });
            l.step("dropIndex ok", [&] { s.dropIndex(1, "i"); });
            l.step("index after drop", [&] { s.index(1, "i"); });
            return l.text;
        },
        "create -> ok\n"
        "duplicate -> internal error: storage: index i already exists in table 1\n"
        "column range -> internal error: storage: column 5 out of range in table 1\n"
        "duplicate + column range -> internal error: storage: index i already exists in table 1\n"
        "dropIndex unknown -> internal error: storage: unknown index zz in table 1\n"
        "index unknown -> internal error: storage: unknown index zz in table 1\n"
        "index ok -> ok\n"
        "dropIndex ok -> ok\n"
        "index after drop -> internal error: storage: unknown index i in table 1\n");
}

TEST_F(PersistentStorageTest, ContractDroppedDuringScanMessage) {
    expectSameOutcome(
        [](StorageEngine& s) {
            Log l;
            s.createTable(1, {Type::Integer});
            for (int i = 0; i < 3; ++i)
                s.insert(1, Row{makeInt(i)});
            auto it = s.scan(1);
            l.step("first next", [&] { it->next(); });
            s.dropTable(1);
            l.step("next after drop", [&] { it->next(); });
            s.createTable(1, {Type::Integer}); // isti id, nova generacija
            l.step("next after recreate", [&] { it->next(); });
            return l.text;
        },
        "first next -> ok\n"
        "next after drop -> internal error: storage: table 1 dropped during scan\n"
        "next after recreate -> internal error: storage: table 1 dropped during scan\n");
}

TEST_F(PersistentStorageTest, ContractAddColumnChangesRowWidth) {
    expectSameOutcome(
        [](StorageEngine& s) {
            Log l;
            s.createTable(1, {Type::Integer});
            const RID rid = s.insert(1, Row{makeInt(1)});
            s.addColumn(1, Type::Text);
            l.step("old width insert", [&] { s.insert(1, Row{makeInt(2)}); });
            l.step("new width insert", [&] { s.insert(1, Row{makeInt(2), makeText("a")}); });
            const Row r = s.get(1, rid);
            l.step("padded", [&] {
                if (r.size() != 2 || !isNull(r[1]))
                    throw errors::internal("not padded");
            });
            return l.text;
        },
        "old width insert -> internal error: storage: row has 1 values, table 1 has 2 columns\n"
        "new width insert -> ok\n"
        "padded -> ok\n");
}

// =====================================================================================
// Osnovne operacije
// =====================================================================================

TEST_F(PersistentStorageTest, BasicOperationsWork) {
    auto s = open();
    s->createTable(kT, kTypes);
    std::vector<RID> rids;
    for (int i = 0; i < 20; ++i)
        rids.push_back(s->insert(kT, mkRow(i)));
    EXPECT_EQ(s->rowCount(kT), 20u);
    EXPECT_EQ(s->get(kT, rids[3]), mkRow(3));
    s->update(kT, rids[3], mkRow(333));
    EXPECT_EQ(s->get(kT, rids[3]), mkRow(333));
    s->remove(kT, rids[4]);
    EXPECT_EQ(s->rowCount(kT), 19u);
    const auto rows = drain(*s, kT);
    ASSERT_EQ(rows.size(), 19u);
    // RID-ovi su stabilni i uzlazni; obrisani red nije u scanu.
    for (const auto& [rid, row] : rows)
        EXPECT_NE(rid, rids[4]);
    EXPECT_TRUE(std::is_sorted(rows.begin(), rows.end(),
                               [](const auto& a, const auto& b) { return a.first < b.first; }));
    EXPECT_THROW(s->get(kT, rids[4]), InternalError);
}

TEST_F(PersistentStorageTest, PoolCapacityBelowMinimumIsRejected) {
    try {
        PersistentStorage s(dir_, 7);
        FAIL() << "očekivan InternalError";
    } catch (const InternalError& e) {
        EXPECT_EQ(std::string(e.what()),
                  "internal error: storage: buffer pool capacity must be at least 8 pages");
    }
    EXPECT_NO_THROW(PersistentStorage(dir_, 8));
}

// =====================================================================================
// Trajnost bez pada
// =====================================================================================

TEST_F(PersistentStorageTest, CommittedRowsSurviveReopenInSameOrder) {
    std::vector<ScanItem> expected;
    {
        auto s = open();
        s->createTable(kT, kTypes);
        stmt(*s, [&] {
            for (int i = 0; i < 700; ++i)
                s->insert(kT, mkRow(i, 60));
        });
        expected = drain(*s, kT);
        ASSERT_EQ(expected.size(), 700u);
    }
    EXPECT_FALSE(fs::exists(jpath()));

    auto s2 = reopen();
    s2->createIndex(kT, "ix_id", 0, IndexKind::Hash);
    s2->createIndex(kT, "ix_name", 1, IndexKind::BTree);
    s2->createIndex(kT, "ix_k", 2, IndexKind::BTree);
    EXPECT_EQ(s2->rowCount(kT), 700u);
    EXPECT_TRUE(drain(*s2, kT) == expected);
    expectAllIndexesMatch(*s2);
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(PersistentStorageTest, CommittedUpdatesAndDeletesSurviveReopen) {
    auto s = populated(300, 256);
    stmt(*s, [&] { mutateHeavily(*s); });
    expectAllIndexesMatch(*s);
    const auto expected = drain(*s, kT);
    const std::size_t count = s->rowCount(kT);
    s.reset();

    auto s2 = reopen();
    s2->createIndex(kT, "ix_id", 0, IndexKind::Hash);
    s2->createIndex(kT, "ix_name", 1, IndexKind::BTree);
    s2->createIndex(kT, "ix_k", 2, IndexKind::BTree);
    EXPECT_EQ(s2->rowCount(kT), count);
    EXPECT_TRUE(drain(*s2, kT) == expected);
    expectAllIndexesMatch(*s2);
}

TEST_F(PersistentStorageTest, ReadOnlyStatementLeavesNoJournalAndNoChange) {
    auto s = populated(50, 256);
    const auto before = fs::file_size(tbl());
    s->beginStatement();
    drain(*s, kT);
    s->commitStatement();
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_EQ(fs::file_size(tbl()), before);
}

TEST_F(PersistentStorageTest, JournalExistsDuringStatementAndIsGoneAfterCommit) {
    auto s = populated(50, 256);
    s->beginStatement();
    EXPECT_FALSE(fs::exists(jpath())); // lijeno: journal tek s prvom izmjenom
    s->insert(kT, mkRow(9000));
    EXPECT_TRUE(fs::exists(jpath()));
    s->commitStatement();
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(PersistentStorageTest, CommitAndRollbackWithoutBeginAreHarmless) {
    auto s = populated(10, 256);
    EXPECT_NO_THROW(s->commitStatement());
    EXPECT_NO_THROW(s->rollbackStatement());
    EXPECT_EQ(s->rowCount(kT), 10u);
    EXPECT_FALSE(s->poisoned());
}

TEST_F(PersistentStorageTest, BeginRollsBackUnclosedPreviousStatement) {
    auto s = populated(50, 256);
    const auto base = drain(*s, kT);
    s->beginStatement();
    s->insert(kT, mkRow(9001));
    s->remove(kT, base[0].first);
    s->beginStatement(); // prethodna nije zatvorena: vraća se
    EXPECT_EQ(s->rowCount(kT), 50u);
    EXPECT_TRUE(drain(*s, kT) == base);
    s->commitStatement();
    EXPECT_FALSE(fs::exists(jpath()));
}

// =====================================================================================
// Rollback
// =====================================================================================

class PersistentStoragePoolTest : public PersistentStorageTest,
                                  public ::testing::WithParamInterface<std::size_t> {};

TEST_P(PersistentStoragePoolTest, RollbackRestoresRowsFileSizeAndIndexes) {
    const std::size_t cap = GetParam();
    auto s = populated(400, cap);
    const auto base = drain(*s, kT);
    const std::size_t baseCount = s->rowCount(kT);
    const auto baseSize = fs::file_size(tbl());
    expectAllIndexesMatch(*s);

    s->beginStatement();
    mutateHeavily(*s);
    ASSERT_NE(s->rowCount(kT), baseCount);
    s->rollbackStatement();

    EXPECT_FALSE(s->poisoned());
    EXPECT_EQ(s->rowCount(kT), baseCount);
    EXPECT_TRUE(drain(*s, kT) == base);
    EXPECT_EQ(fs::file_size(tbl()), baseSize);
    EXPECT_FALSE(fs::exists(jpath()));
    expectAllIndexesMatch(*s); // indeksi su ponovno izgrađeni iz vraćenih stranica
    EXPECT_LE(s->poolStats()->maxResident, cap);

    // Nakon rollbacka storage normalno radi i commit je trajan.
    stmt(*s, [&] { s->insert(kT, mkRow(777777)); });
    EXPECT_EQ(s->rowCount(kT), baseCount + 1);
    expectAllIndexesMatch(*s);
    s.reset();

    // Disk drži točno bazu + zadnji insert.
    auto s2 = reopen(cap);
    EXPECT_EQ(s2->rowCount(kT), baseCount + 1);
    auto rows = drain(*s2, kT);
    ASSERT_EQ(rows.size(), baseCount + 1);
    for (std::size_t i = 0; i < base.size(); ++i)
        EXPECT_TRUE(rows[i] == base[i]);
}

TEST_P(PersistentStoragePoolTest, CommitOfHeavyStatementKeepsIndexesInSync) {
    const std::size_t cap = GetParam();
    auto s = populated(400, cap);
    stmt(*s, [&] { mutateHeavily(*s); });
    expectAllIndexesMatch(*s);
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_LE(s->poolStats()->maxResident, cap);
}

TEST_P(PersistentStoragePoolTest, RollbackOfInsertsIntoEmptyTableRemovesAllRows) {
    const std::size_t cap = GetParam();
    auto s = open(cap);
    s->createTable(kT, kTypes);
    s->createIndex(kT, "ix_id", 0, IndexKind::Hash);
    s->createIndex(kT, "ix_name", 1, IndexKind::BTree);
    s->createIndex(kT, "ix_k", 2, IndexKind::BTree);
    s->beginStatement();
    for (int i = 0; i < 500; ++i)
        s->insert(kT, mkRow(i, 100));
    s->rollbackStatement();
    EXPECT_EQ(s->rowCount(kT), 0u);
    EXPECT_TRUE(drain(*s, kT).empty());
    EXPECT_FALSE(fs::exists(tbl())); // datoteka nije postojala na početku naredbe
    EXPECT_FALSE(fs::exists(jpath()));
    expectAllIndexesMatch(*s);
    // I tablica se ponovno može puniti.
    stmt(*s, [&] { s->insert(kT, mkRow(1)); });
    EXPECT_EQ(s->rowCount(kT), 1u);
}

INSTANTIATE_TEST_SUITE_P(Capacities, PersistentStoragePoolTest, ::testing::Values(8, 16, 256));

TEST_F(PersistentStorageTest, RollbackRestoresAlsoRowsRemovedFromMiddle) {
    auto s = populated(100, 256, true, 10);
    const auto base = drain(*s, kT);
    s->beginStatement();
    for (std::size_t i = 10; i < 60; ++i)
        s->remove(kT, base[i].first);
    EXPECT_EQ(s->rowCount(kT), 50u);
    s->rollbackStatement();
    EXPECT_EQ(s->rowCount(kT), 100u);
    EXPECT_TRUE(drain(*s, kT) == base);
    for (const auto& [rid, row] : base)
        EXPECT_EQ(s->get(kT, rid), row);
    expectAllIndexesMatch(*s);
}

TEST_F(PersistentStorageTest, RollbackAfterFailedCommitRestoresState) {
    if (::geteuid() == 0)
        GTEST_SKIP() << "root zaobilazi prava direktorija";
    auto s = populated(100, 256);
    const auto base = drain(*s, kT);
    const auto baseSize = fs::file_size(tbl());

    s->beginStatement();
    mutateHeavily(*s);
    {
        // Direktorij bez prava pisanja: flush i fsync prolaze (otvoreni deskriptori), ali brisanje
        // journala u commitu ne uspijeva, pa je to neuspjeh NAKON što su stranice zapisane.
        DirReadOnly lock(dir_);
        EXPECT_THROW(s->commitStatement(), InternalError);
    }
    EXPECT_TRUE(fs::exists(jpath())); // commit točka nije dosegnuta

    s->rollbackStatement(); // sada prava postoje
    EXPECT_FALSE(s->poisoned());
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_EQ(s->rowCount(kT), 100u);
    EXPECT_TRUE(drain(*s, kT) == base);
    EXPECT_EQ(fs::file_size(tbl()), baseSize);
    expectAllIndexesMatch(*s);
    s.reset();

    auto s2 = reopen();
    EXPECT_TRUE(drain(*s2, kT) == base);
}

TEST_F(PersistentStorageTest, FailedJournalCreationLeavesNoChange) {
    if (::geteuid() == 0)
        GTEST_SKIP() << "root zaobilazi prava direktorija";
    auto s = populated(50, 256);
    const auto base = drain(*s, kT);
    s->beginStatement();
    {
        DirReadOnly lock(dir_); // journal se ne može stvoriti
        EXPECT_THROW(s->insert(kT, mkRow(9100)), InternalError);
        EXPECT_THROW(s->remove(kT, base[0].first), InternalError);
    }
    s->rollbackStatement();
    EXPECT_FALSE(s->poisoned());
    EXPECT_EQ(s->rowCount(kT), 50u);
    EXPECT_TRUE(drain(*s, kT) == base);
    expectAllIndexesMatch(*s);
}

TEST_F(PersistentStorageTest, RolledBackNewTableFileIsRemoved) {
    auto s = open(8);
    s->createTable(kT, kTypes);
    s->beginStatement();
    for (int i = 0; i < 400; ++i)
        s->insert(kT, mkRow(i, 100));
    ASSERT_TRUE(fs::exists(jpath()));
    ASSERT_TRUE(fs::exists(tbl())); // mali pool je izbacivanjem već zapisao stranice na disk
    s->rollbackStatement();
    EXPECT_FALSE(fs::exists(tbl()));
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(PersistentStorageTest, RollbackOfCreateTableInStatementAlsoRemovesFile) {
    auto s = populated(10, 8, false);
    s->beginStatement();
    s->createTable(2, {Type::Integer});
    for (int i = 0; i < 8000; ++i)
        s->insert(2, Row{makeInt(i)});
    ASSERT_TRUE(fs::exists(tbl(2)));
    s->rollbackStatement();
    EXPECT_FALSE(fs::exists(tbl(2)));
    EXPECT_EQ(s->rowCount(kT), 10u); // druga tablica nije dirnuta
}

// =====================================================================================
// Odgođeni unlink
// =====================================================================================

TEST_F(PersistentStorageTest, DropTableRolledBackKeepsFileAndTableWorks) {
    auto s = populated(200, 256);
    const auto base = drain(*s, kT);
    s->beginStatement();
    s->dropTable(kT);
    EXPECT_TRUE(fs::exists(tbl())); // unlink odgođen do commita
    EXPECT_THROW(s->rowCount(kT), InternalError);
    EXPECT_THROW(s->scan(kT), InternalError);
    s->rollbackStatement();

    EXPECT_TRUE(fs::exists(tbl()));
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_EQ(s->rowCount(kT), 200u);
    EXPECT_TRUE(drain(*s, kT) == base);
    expectAllIndexesMatch(*s); // indeksi su vraćeni zajedno s tablicom
    stmt(*s, [&] { s->insert(kT, mkRow(4242)); });
    EXPECT_EQ(s->rowCount(kT), 201u);
    expectAllIndexesMatch(*s);
}

TEST_F(PersistentStorageTest, DropTableCommittedDeletesFile) {
    auto s = populated(200, 256);
    s->beginStatement();
    s->dropTable(kT);
    EXPECT_TRUE(fs::exists(tbl()));
    s->commitStatement();
    EXPECT_FALSE(fs::exists(tbl()));
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_THROW(s->rowCount(kT), InternalError);
}

TEST_F(PersistentStorageTest, TableModifiedThenDroppedInSameStatementRollsBackToOriginal) {
    auto s = populated(100, 256);
    const auto base = drain(*s, kT);
    const auto baseSize = fs::file_size(tbl());
    s->beginStatement();
    for (int i = 0; i < 200; ++i)
        s->insert(kT, mkRow(9000 + i, 100));
    s->remove(kT, base[0].first);
    s->dropTable(kT);
    s->rollbackStatement();
    EXPECT_FALSE(s->poisoned());
    EXPECT_EQ(fs::file_size(tbl()), baseSize);
    EXPECT_EQ(s->rowCount(kT), 100u);
    EXPECT_TRUE(drain(*s, kT) == base);
    expectAllIndexesMatch(*s);
}

TEST_F(PersistentStorageTest, TableModifiedThenDroppedInSameStatementCommitDeletesFile) {
    auto s = populated(100, 256);
    s->beginStatement();
    s->insert(kT, mkRow(9000));
    s->dropTable(kT);
    s->commitStatement();
    EXPECT_FALSE(fs::exists(tbl()));
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(PersistentStorageTest, OpenIteratorAcrossDropFailsWithDefinedError) {
    auto s = populated(50, 256, false);
    auto it = s->scan(kT);
    ASSERT_TRUE(it->next().has_value());
    s->dropTable(kT);
    try {
        it->next();
        FAIL() << "očekivan InternalError";
    } catch (const InternalError& e) {
        EXPECT_EQ(std::string(e.what()), "internal error: storage: table 1 dropped during scan");
    }
}

// =====================================================================================
// ADD COLUMN
// =====================================================================================

TEST_F(PersistentStorageTest, AddColumnKeepsShortRowsAndDoesNotRewriteFile) {
    auto s = open();
    s->createTable(kT, {Type::Integer});
    std::vector<RID> rids;
    stmt(*s, [&] {
        for (int i = 0; i < 100; ++i)
            rids.push_back(s->insert(kT, Row{makeInt(i)}));
    });
    std::vector<std::uint8_t> before;
    {
        std::ifstream f(tbl(), std::ios::binary);
        before.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    stmt(*s, [&] { s->addColumn(kT, Type::Text); });
    std::vector<std::uint8_t> after;
    {
        std::ifstream f(tbl(), std::ios::binary);
        after.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    EXPECT_EQ(before, after); // kratki zapisi se ne prepisuju

    const Row r = s->get(kT, rids[5]);
    ASSERT_EQ(r.size(), 2u);
    EXPECT_EQ(r[0], makeInt(5));
    EXPECT_TRUE(isNull(r[1]));
    for (const auto& [rid, row] : drain(*s, kT)) {
        ASSERT_EQ(row.size(), 2u);
        EXPECT_TRUE(isNull(row[1]));
    }
}

TEST_F(PersistentStorageTest, AddColumnThenRollbackKeepsIndexScanEqualToFullScan) {
    auto s = open();
    s->createTable(kT, {Type::Integer});
    std::vector<RID> rids;
    stmt(*s, [&] {
        for (int i = 0; i < 100; ++i)
            rids.push_back(s->insert(kT, Row{makeInt(i)}));
    });
    stmt(*s, [&] { s->addColumn(kT, Type::Text); });
    s->createIndex(kT, "ix_c", 1, IndexKind::BTree);
    s->createIndex(kT, "ix_i", 0, IndexKind::Hash);
    const auto base = drain(*s, kT);
    const auto baseSize = fs::file_size(tbl());
    EXPECT_EQ(s->index(kT, "ix_c").entryCount(), 0u);

    s->beginStatement();
    for (int i = 0; i < 30; ++i)
        s->update(kT, rids[static_cast<std::size_t>(i)],
                  Row{makeInt(i), makeText("v" + std::to_string(i))});
    for (int i = 100; i < 150; ++i)
        s->insert(kT, Row{makeInt(i), makeText("w" + std::to_string(i))});
    EXPECT_EQ(s->index(kT, "ix_c").entryCount(), 80u);
    s->rollbackStatement();

    EXPECT_EQ(s->rowCount(kT), 100u);
    EXPECT_TRUE(drain(*s, kT) == base);
    EXPECT_EQ(fs::file_size(tbl()), baseSize);
    EXPECT_EQ(s->index(kT, "ix_c").entryCount(), 0u);
    expectIndexMatchesScan(*s, kT, "ix_c", 1);
    expectIndexMatchesScan(*s, kT, "ix_i", 0);

    // Commit istih izmjena: indeks = scan.
    stmt(*s, [&] {
        for (int i = 0; i < 30; ++i)
            s->update(kT, rids[static_cast<std::size_t>(i)],
                      Row{makeInt(i), makeText("v" + std::to_string(i))});
    });
    EXPECT_EQ(s->index(kT, "ix_c").entryCount(), 30u);
    expectIndexMatchesScan(*s, kT, "ix_c", 1);
}

TEST_F(PersistentStorageTest, ReopenWithWiderSchemaPadsShortStoredRows) {
    {
        auto s = open();
        s->createTable(kT, {Type::Integer});
        stmt(*s, [&] {
            for (int i = 0; i < 20; ++i)
                s->insert(kT, Row{makeInt(i)});
        });
    }
    auto s = open();
    s->attachTable(kT, {Type::Integer, Type::Text});
    const auto rows = drain(*s, kT);
    ASSERT_EQ(rows.size(), 20u);
    for (const auto& [rid, row] : rows) {
        ASSERT_EQ(row.size(), 2u);
        EXPECT_TRUE(isNull(row[1]));
    }
}

// =====================================================================================
// Prevelik red
// =====================================================================================

TEST_F(PersistentStorageTest, TooLargeRowLeavesNoJournalAndNoChange) {
    auto s = populated(20, 256);
    const auto base = drain(*s, kT);
    const auto baseSize = fs::file_size(tbl());
    s->beginStatement();
    try {
        s->insert(kT, Row{makeInt(1), makeText(std::string(5000, 'z')), makeInt(2)});
        FAIL() << "očekivan UnsupportedError";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Unsupported);
        EXPECT_NE(std::string(e.what()).find("row too large"), std::string::npos) << e.what();
    }
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_THROW(
        s->update(kT, base[0].first, Row{makeInt(1), makeText(std::string(5000, 'z')), makeInt(2)}),
        LusqlError);
    EXPECT_FALSE(fs::exists(jpath()));
    s->commitStatement();
    EXPECT_EQ(fs::file_size(tbl()), baseSize);
    EXPECT_TRUE(drain(*s, kT) == base);
    expectAllIndexesMatch(*s);
}

TEST_F(PersistentStorageTest, TooLargeRowAfterEarlierChangesRollsBackEverything) {
    auto s = populated(30, 256);
    const auto base = drain(*s, kT);
    s->beginStatement();
    s->insert(kT, mkRow(8000));
    s->remove(kT, base[2].first);
    EXPECT_THROW(s->insert(kT, Row{makeInt(1), makeText(std::string(5000, 'z')), makeInt(2)}),
                 LusqlError);
    s->rollbackStatement();
    EXPECT_TRUE(drain(*s, kT) == base);
    expectAllIndexesMatch(*s);
}

// =====================================================================================
// Pool
// =====================================================================================

TEST_F(PersistentStorageTest, ScanOfManyPagesWithMinimalPoolStaysWithinCapacity) {
    constexpr std::size_t kCap = 8;
    auto s = open(kCap);
    s->createTable(kT, {Type::Integer, Type::Text});
    constexpr int kRows = 900; // ~2 retka po stranici => ~450 stranica, ~56x veće od poola
    stmt(*s, [&] {
        for (int i = 0; i < kRows; ++i)
            s->insert(
                kT, Row{makeInt(i), makeText(std::string(1500, static_cast<char>('a' + i % 26)))});
    });
    ASSERT_GE(fs::file_size(tbl()) / page::kPageSize, 10 * kCap);
    EXPECT_LE(s->poolStats()->maxResident, kCap);

    auto it = s->scan(kT);
    int n = 0;
    while (auto item = it->next()) {
        EXPECT_EQ(item->second[0], makeInt(n));
        EXPECT_LE(s->poolStats()->resident, kCap);
        ++n;
    }
    EXPECT_EQ(n, kRows);
    EXPECT_EQ(s->poolStats()->capacity, kCap);
    EXPECT_LE(s->poolStats()->maxResident, kCap);
    EXPECT_GT(s->poolStats()->evictions, 0u);
}

TEST_F(PersistentStorageTest, RollbackOfStatementMuchLargerThanPoolRestoresEverything) {
    constexpr std::size_t kCap = 8;
    auto s = populated(100, kCap, true, 300);
    const auto base = drain(*s, kT);
    const auto baseSize = fs::file_size(tbl());
    s->beginStatement();
    for (int i = 0; i < 800; ++i)
        s->insert(kT, mkRow(20000 + i, 600)); // desetke puta više stranica od poola
    EXPECT_LE(s->poolStats()->maxResident, kCap);
    s->rollbackStatement();
    EXPECT_FALSE(s->poisoned());
    EXPECT_EQ(fs::file_size(tbl()), baseSize);
    EXPECT_TRUE(drain(*s, kT) == base);
    expectAllIndexesMatch(*s);
    EXPECT_LE(s->poolStats()->maxResident, kCap);
}

// =====================================================================================
// Otrovano stanje
// =====================================================================================

void expectPoisoned(PersistentStorage& s) {
    const std::string msg =
        "internal error: storage: database needs recovery after failed rollback; reopen it";
    auto expectMsg = [&](const char* what, const std::function<void()>& f) {
        try {
            f();
            ADD_FAILURE() << what << " nije bacio";
        } catch (const InternalError& e) {
            EXPECT_EQ(std::string(e.what()), msg) << what;
        } catch (...) {
            ADD_FAILURE() << what << " bacio krivu iznimku";
        }
    };
    expectMsg("createTable", [&] { s.createTable(5, {Type::Integer}); });
    expectMsg("dropTable", [&] { s.dropTable(kT); });
    expectMsg("addColumn", [&] { s.addColumn(kT, Type::Text); });
    expectMsg("insert", [&] { s.insert(kT, mkRow(1)); });
    expectMsg("get", [&] { s.get(kT, RID{1, 0}); });
    expectMsg("update", [&] { s.update(kT, RID{1, 0}, mkRow(1)); });
    expectMsg("remove", [&] { s.remove(kT, RID{1, 0}); });
    expectMsg("scan", [&] { s.scan(kT); });
    expectMsg("rowCount", [&] { s.rowCount(kT); });
    expectMsg("createIndex", [&] { s.createIndex(kT, "zz", 0, IndexKind::Hash); });
    expectMsg("dropIndex", [&] { s.dropIndex(kT, "ix_id"); });
    expectMsg("index", [&] { s.index(kT, "ix_id"); });
    expectMsg("beginStatement", [&] { s.beginStatement(); });
    expectMsg("commitStatement", [&] { s.commitStatement(); });
    expectMsg("recoverFromJournal", [&] { s.recoverFromJournal(); });
    expectMsg("attachTable", [&] { s.attachTable(6, {Type::Integer}); });
    EXPECT_NO_THROW(s.rollbackStatement()); // noexcept i bez učinka
    EXPECT_TRUE(s.poisoned());
}

TEST_F(PersistentStorageTest, FailedRollbackPoisonsStorageAndNextOpenRecovers) {
    if (::geteuid() == 0)
        GTEST_SKIP() << "root zaobilazi prava direktorija";
    std::vector<ScanItem> base;
    {
        auto s = populated(100, 256);
        base = drain(*s, kT);
        s->beginStatement();
        mutateHeavily(*s);
        ASSERT_TRUE(fs::exists(jpath()));
        {
            // Replay vrati stranice, ali ne može obrisati journal => rollback ne uspijeva.
            DirReadOnly lock(dir_);
            s->rollbackStatement();
        }
        EXPECT_TRUE(s->poisoned());
        expectPoisoned(*s);
        EXPECT_TRUE(fs::exists(jpath())); // ostaje na disku za oporavak
    }
    ASSERT_TRUE(fs::exists(jpath())); // destruktor ga ne briše

    auto s2 = reopen();
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_FALSE(s2->poisoned());
    EXPECT_EQ(s2->rowCount(kT), 100u);
    EXPECT_TRUE(drain(*s2, kT) == base);
}

TEST_F(PersistentStorageTest, CorruptJournalDuringRollbackPoisonsAndKeepsJournal) {
    auto s = populated(50, 256);
    s->beginStatement();
    s->insert(kT, mkRow(9500));
    ASSERT_TRUE(fs::exists(jpath()));
    {
        // Oštećen journal: verzija 2.
        std::ofstream f(jpath(), std::ios::binary | std::ios::trunc);
        const unsigned char h[16] = {'L', 'U', 'S', 'Q',  'L', 'J', 'N', 'L',
                                     2,   0,   0,   0x10, 0,   0,   0,   0};
        f.write(reinterpret_cast<const char*>(h), sizeof h);
    }
    s->rollbackStatement();
    EXPECT_TRUE(s->poisoned());
    expectPoisoned(*s);
    EXPECT_TRUE(fs::exists(jpath()));

    // Korumpiran journal se ne može oporaviti: novo otvaranje javlja corrupt, journal ostaje.
    PersistentStorage s2(dir_);
    try {
        s2.recoverFromJournal();
        FAIL() << "očekivan CorruptError";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Corrupt);
        EXPECT_NE(std::string(e.what()).find("journal: unsupported version"), std::string::npos);
    }
    EXPECT_TRUE(fs::exists(jpath()));
}

// =====================================================================================
// attachTable / recoverFromJournal
// =====================================================================================

TEST_F(PersistentStorageTest, AttachTableValidation) {
    auto s = open();
    EXPECT_THROW(s->attachTable(0, kTypes), InternalError);
    EXPECT_THROW(s->attachTable(kT, {}), InternalError);
    s->attachTable(kT, kTypes);
    try {
        s->attachTable(kT, kTypes);
        FAIL() << "očekivan InternalError";
    } catch (const InternalError& e) {
        EXPECT_EQ(std::string(e.what()), "internal error: storage: table id 1 already exists");
    }
    EXPECT_EQ(s->rowCount(kT), 0u); // bez datoteke: prazna tablica
    EXPECT_FALSE(fs::exists(tbl()));
}

TEST_F(PersistentStorageTest, RecoverFromJournalWithoutJournalIsNoOp) {
    auto s = populated(10, 256);
    const auto base = drain(*s, kT);
    EXPECT_NO_THROW(s->recoverFromJournal());
    EXPECT_TRUE(drain(*s, kT) == base);
}

// =====================================================================================
// DDL u rollbacku (nalaz F1, korak 11c.3): do persistCatalog() rollback poništava DDL, nakon
// njega ga više ne dira. Redoslijed poništavanja je obrnut.
// =====================================================================================

// Postavlja varijablu okoline za fault injection samo dok objekt živi.
class EnvGuard {
  public:
    EnvGuard(const char* name, const char* value) : name_(name) { ::setenv(name, value, 1); }
    ~EnvGuard() {
        ::unsetenv(name_);
        // Poziv s nepostavljenom varijablom resetira brojač pogodaka (ugovor fault.h); bez toga
        // sljedeći test s istom vrijednošću nasljeđuje potrošen brojač i točka ne okida.
        fault::crashPoint("reset");
        try {
            fault::failPoint("reset");
        } catch (...) {
        }
    }
    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;

  private:
    const char* name_;
};

std::vector<std::uint8_t> bytesOf(const std::string& s) {
    return std::vector<std::uint8_t>(s.begin(), s.end());
}

TEST_F(PersistentStorageTest, RolledBackCreateTableLeavesNoTable) {
    auto s = open();
    s->beginStatement();
    s->createTable(7, {Type::Integer});
    s->rollbackStatement();
    EXPECT_FALSE(fs::exists(tbl(7)));
    EXPECT_THROW(s->rowCount(7), InternalError); // tablice nema
    EXPECT_NO_THROW(s->createTable(7, {Type::Integer}));
}

TEST_F(PersistentStorageTest, RolledBackAddColumnRestoresSchemaWidth) {
    auto s = open();
    s->createTable(kT, {Type::Integer});
    s->beginStatement(); // createTable bez granica: implicitno potvrđen
    s->addColumn(kT, Type::Text);
    s->rollbackStatement();
    EXPECT_NO_THROW(s->insert(kT, Row{makeInt(1)}));
    EXPECT_THROW(s->insert(kT, Row{makeInt(2), makeText("x")}), LusqlError);
    EXPECT_EQ(s->rowCount(kT), 1u);
}

TEST_F(PersistentStorageTest, RolledBackCreateIndexRemovesIndex) {
    auto s = populated(60, 256);
    s->beginStatement();
    s->createIndex(kT, "ix_extra", 0, IndexKind::BTree);
    EXPECT_NO_THROW(s->index(kT, "ix_extra"));
    s->rollbackStatement();
    EXPECT_THROW(s->index(kT, "ix_extra"), InternalError);
    expectAllIndexesMatch(*s); // ostali indeksi i dalje odgovaraju scanu
    EXPECT_NO_THROW(s->createIndex(kT, "ix_extra", 0, IndexKind::BTree)); // ime je opet slobodno
}

TEST_F(PersistentStorageTest, PersistCatalogWritesAtomicallyAndLeavesNoTmp) {
    auto s = open();
    s->beginStatement();
    s->createTable(kT, kTypes);
    const auto first = bytesOf("catalog-v1");
    s->persistCatalog(first);
    const auto onDisk = dbdir::readFile(dir_ / dbdir::kCatalogFile);
    ASSERT_TRUE(onDisk.has_value());
    EXPECT_EQ(*onDisk, first);
    EXPECT_FALSE(fs::exists(dir_ / dbdir::kCatalogTmpFile));
    s->commitStatement();

    // Druga naredba zamjenjuje sadržaj cijelom novom verzijom.
    s->beginStatement();
    s->addColumn(kT, Type::Text);
    const auto second = bytesOf("catalog-v2-longer-content");
    s->persistCatalog(second);
    s->commitStatement();
    EXPECT_EQ(*dbdir::readFile(dir_ / dbdir::kCatalogFile), second);
    EXPECT_FALSE(fs::exists(dir_ / dbdir::kCatalogTmpFile));
}

TEST_F(PersistentStorageTest, RollbackAfterPersistCatalogDoesNotUndoDdl) {
    auto s = open();
    s->beginStatement();
    s->createTable(7, {Type::Integer});
    s->persistCatalog(bytesOf("c1"));
    s->rollbackStatement();
    EXPECT_NO_THROW(s->insert(7, Row{makeInt(1)})); // tablica je ostala
    EXPECT_THROW(s->createTable(7, {Type::Integer}), InternalError);

    // addColumn + createIndex nakon persista također ostaju.
    s->beginStatement();
    s->addColumn(7, Type::Text);
    s->createIndex(7, "ix", 0, IndexKind::Hash);
    s->persistCatalog(bytesOf("c2"));
    s->rollbackStatement();
    EXPECT_NO_THROW(s->index(7, "ix"));
    EXPECT_NO_THROW(s->insert(7, Row{makeInt(2), makeText("a")})); // nova širina
    EXPECT_EQ(s->index(7, "ix").lookup(makeInt(2)).size(), 1u);
}

TEST_F(PersistentStorageTest, DropThenPersistCatalogThenRollbackKeepsTableGoneAndRemovesFile) {
    auto s = populated(20, 256, false);
    ASSERT_TRUE(fs::exists(tbl()));
    s->beginStatement();
    s->dropTable(kT);
    s->persistCatalog(bytesOf("no-tables"));
    s->rollbackStatement();
    EXPECT_FALSE(s->poisoned());
    EXPECT_THROW(s->rowCount(kT), InternalError);
    EXPECT_FALSE(fs::exists(tbl()));
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(PersistentStorageTest, FailedUnlinkAfterPersistCatalogIsSwallowedAndLeavesOrphan) {
    auto s = populated(20, 256, false);
    s->beginStatement();
    s->dropTable(kT);
    s->persistCatalog(bytesOf("no-tables"));
    {
        EnvGuard fail("LUSQL_FAIL_AT", "drop_unlink");
        EXPECT_NO_THROW(s->commitStatement());
    }
    EXPECT_FALSE(s->poisoned());
    EXPECT_THROW(s->rowCount(kT), InternalError); // tablice nema u memoriji
    EXPECT_TRUE(fs::exists(tbl()));               // datoteka je siroče
    EXPECT_FALSE(fs::exists(jpath()));

    const auto removed = dbdir::removeOrphanTableFiles(dir_, {});
    EXPECT_EQ(removed, std::vector<TableId>{kT});
    EXPECT_FALSE(fs::exists(tbl()));
}

TEST_F(PersistentStorageTest, FailedUnlinkBeforePersistCatalogStillThrowsFromCommit) {
    // Kontrola: bez persistCatalog (npr. DML naredba s dropom u istoj naredbi) unlink greška
    // nije progutana, jer Catalog još nije potvrdio DDL.
    auto s = populated(5, 256, false);
    s->beginStatement();
    s->dropTable(kT);
    {
        EnvGuard fail("LUSQL_FAIL_AT", "drop_unlink");
        EXPECT_THROW(s->commitStatement(), InternalError);
    }
    s->rollbackStatement();
    EXPECT_EQ(s->rowCount(kT), 5u); // tablica vraćena
}

TEST_F(PersistentStorageTest, CatalogWriteFailureKeepsOldBytesAndRollbackRemovesTable) {
    auto s = open();
    s->beginStatement();
    s->createTable(1, {Type::Integer});
    const auto oldBytes = bytesOf("catalog-old");
    s->persistCatalog(oldBytes);
    s->commitStatement();

    s->beginStatement();
    s->createTable(2, {Type::Integer});
    {
        EnvGuard fail("LUSQL_FAIL_AT", "catalog_write");
        EXPECT_THROW(s->persistCatalog(bytesOf("catalog-new")), InternalError);
    }
    EXPECT_EQ(*dbdir::readFile(dir_ / dbdir::kCatalogFile), oldBytes);
    EXPECT_FALSE(fs::exists(dir_ / dbdir::kCatalogTmpFile));
    s->rollbackStatement();
    EXPECT_THROW(s->rowCount(2), InternalError);
    EXPECT_NO_THROW(s->rowCount(1));
    EXPECT_NO_THROW(s->createTable(2, {Type::Integer})); // nema "sablasne" tablice
}

TEST_F(PersistentStorageTest, PersistCatalogWithUncommittedRowChangesIsRejected) {
    auto s = populated(5, 256, false);
    s->beginStatement();
    s->insert(kT, mkRow(900));
    const std::string msg = outcome([&] { s->persistCatalog(bytesOf("x")); });
    EXPECT_EQ(msg, "internal error: storage: catalog persisted with uncommitted row changes");
    EXPECT_FALSE(dbdir::readFile(dir_ / dbdir::kCatalogFile).has_value()); // ništa nije zapisano
    s->rollbackStatement();
    EXPECT_EQ(s->rowCount(kT), 5u);
}

// createIndex + addColumn + dropTable nad postojećom tablicom u jednoj naredbi: poništavanje
// obrnutim redom vraća tablicu (retke, staru širinu) bez novog indeksa.
TEST_F(PersistentStorageTest, RollbackUndoesCreateIndexAddColumnDropInReverseOrder) {
    auto s = populated(60, 256);
    const auto base = drain(*s, kT);
    s->beginStatement();
    s->createIndex(kT, "ix_new", 0, IndexKind::Hash);
    s->addColumn(kT, Type::Text);
    s->dropTable(kT);
    s->rollbackStatement();
    EXPECT_FALSE(s->poisoned());
    EXPECT_TRUE(fs::exists(tbl())); // datoteka nikad nije obrisana
    EXPECT_THROW(s->index(kT, "ix_new"), InternalError);
    EXPECT_TRUE(drain(*s, kT) == base);
    expectAllIndexesMatch(*s);
    EXPECT_THROW(s->insert(kT, Row{makeInt(1), makeText("x"), makeInt(1), makeText("y")}),
                 LusqlError); // stara širina
    EXPECT_NO_THROW(s->insert(kT, mkRow(70000)));
}

// BUG (nalaz za storage-agenta, vidi izvještaj): createTable + dropTable istog id-a u jednoj
// naredbi pa rollback. Poništavanje DroppedTable premjesti Table iz pendingDrops_ natrag
// (d.second postaje null), CreatedTable ga zatim obriše, a petlja "vrati dropane tablice" u
// rollbackStatement emplace-a null unique_ptr pod id 7; reloadTable(7) tada dereferencira null
// (persistent_storage.cpp, grana !ddlCommitted_ u rollbackStatement). Engine ne može doći do ovog
// slučaja (jedan DDL po naredbi), ali ugovor u storage_engine.h to dopušta. Isključeno dok se ne
// popravi; makni DISABLED_ nakon popravka.
TEST_F(PersistentStorageTest, RollbackOfCreateTableThenDropTableLeavesNoTable) {
    auto s = open();
    s->beginStatement();
    s->createTable(7, {Type::Integer});
    s->dropTable(7);
    s->rollbackStatement();
    EXPECT_FALSE(s->poisoned());
    EXPECT_THROW(s->rowCount(7), InternalError);
    EXPECT_FALSE(fs::exists(tbl(7)));
    EXPECT_NO_THROW(s->createTable(7, {Type::Integer})); // id je slobodan
    EXPECT_NO_THROW(s->insert(7, Row{makeInt(1)}));
}

// Hvata grešku ako bi se rebuild indeksa izveo prije uklanjanja stupca/indeksa: u istoj naredbi
// ima i izmjena redaka, pa rollback doista obnavlja indekse.
TEST_F(PersistentStorageTest, RollbackRemovesAddedColumnAndIndexBeforeRebuildingOthers) {
    auto s = populated(100, 256);
    const auto base = drain(*s, kT);
    s->beginStatement();
    mutateHeavily(*s); // dira retke => rollback radi reloadTable
    s->addColumn(kT, Type::Text);
    s->createIndex(kT, "ix_new", 3, IndexKind::BTree);
    s->rollbackStatement();
    EXPECT_FALSE(s->poisoned());
    EXPECT_THROW(s->index(kT, "ix_new"), InternalError);
    EXPECT_TRUE(drain(*s, kT) == base);
    expectAllIndexesMatch(*s);
    // Širina je stara: red od 3 stupca prolazi, od 4 ne.
    EXPECT_NO_THROW(s->insert(kT, mkRow(70000)));
    EXPECT_THROW(s->insert(kT, Row{makeInt(1), makeText("x"), makeInt(1), makeText("y")}),
                 LusqlError);
    expectAllIndexesMatch(*s);
}

// Isto, bez izmjena redaka (nema reloadTable): stanje i dalje mora biti staro.
TEST_F(PersistentStorageTest, RollbackOfAddColumnAndIndexWithoutRowChanges) {
    auto s = populated(60, 256);
    const auto base = drain(*s, kT);
    s->beginStatement();
    s->addColumn(kT, Type::Text);
    s->createIndex(kT, "ix_new", 3, IndexKind::Hash);
    s->rollbackStatement();
    EXPECT_THROW(s->index(kT, "ix_new"), InternalError);
    EXPECT_TRUE(drain(*s, kT) == base);
    expectAllIndexesMatch(*s);
    EXPECT_THROW(s->insert(kT, Row{makeInt(1), makeText("x"), makeInt(1), makeText("y")}),
                 LusqlError);
}

// =====================================================================================
// Korak 11c.4: write-through na kraju naredbe. Invarijantu "dirty == 0 nakon commita" brani
// assert u commitStatement, koji u Releaseu ne postoji, pa je ovdje brani eksplicitan test.
// =====================================================================================

std::vector<std::uint8_t> readFileBytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in),
                                     std::istreambuf_iterator<char>());
}

TEST_F(PersistentStorageTest, NoDirtyPagesAfterEveryStatementOfMixedSequence) {
    auto s = open(8);
    auto dirty = [&] { return s->poolStats()->dirty; };
    stmt(*s, [&] { s->createTable(kT, kTypes); });
    EXPECT_EQ(dirty(), 0u) << "CREATE TABLE";
    stmt(*s, [&] { drain(*s, kT); });
    EXPECT_EQ(dirty(), 0u) << "scan prazne tablice";
    for (int i = 0; i < 40; ++i) {
        stmt(*s, [&] { s->insert(kT, mkRow(i, 200)); });
        EXPECT_EQ(dirty(), 0u) << "INSERT " << i;
    }
    stmt(*s, [&] { s->createIndex(kT, "ix_id", 0, IndexKind::Hash); });
    EXPECT_EQ(dirty(), 0u) << "CREATE INDEX";
    const auto rows = drain(*s, kT);
    stmt(*s, [&] { s->update(kT, rows[3].first, mkRow(3, 3000)); }); // forward pointer
    EXPECT_EQ(dirty(), 0u) << "UPDATE";
    stmt(*s, [&] { s->remove(kT, rows[10].first); });
    EXPECT_EQ(dirty(), 0u) << "DELETE";
    stmt(*s, [&] { s->addColumn(kT, Type::Text); });
    EXPECT_EQ(dirty(), 0u) << "ADD COLUMN";
    stmt(*s, [&] { s->dropIndex(kT, "ix_id"); });
    EXPECT_EQ(dirty(), 0u) << "DROP INDEX";
    stmt(*s, [&] { drain(*s, kT); });
    EXPECT_EQ(dirty(), 0u) << "scan";
    stmt(*s, [&] { s->dropTable(kT); });
    EXPECT_EQ(dirty(), 0u) << "DROP TABLE";
    EXPECT_FALSE(fs::exists(tbl()));
}

TEST_F(PersistentStorageTest, DdlOnlyStatementWithNoTouchedTablesLeavesNoDirtyPages) {
    auto s = open(8);
    stmt(*s, [&] { s->createTable(kT, kTypes); });
    stmt(*s, [&] { s->createTable(2, {Type::Integer}); });
    EXPECT_EQ(s->poolStats()->dirty, 0u);
    stmt(*s, [&] { s->createIndex(kT, "ix", 0, IndexKind::BTree); });
    EXPECT_EQ(s->poolStats()->dirty, 0u);
    stmt(*s, [&] { s->addColumn(2, Type::Text); });
    EXPECT_EQ(s->poolStats()->dirty, 0u);
}

TEST_F(PersistentStorageTest, NoDirtyPagesAfterStatementMuchLargerThanTinyPool) {
    constexpr std::size_t kCap = 8;
    auto s = open(kCap);
    s->createTable(kT, kTypes);
    s->beginStatement();
    for (int i = 0; i < 600; ++i)
        s->insert(kT, mkRow(i, 1500)); // ~600 stranica prema 8 frameova
    // Usred naredbe pool smije imati prljave stranice, ali nikad iznad kapaciteta.
    EXPECT_LE(s->poolStats()->dirty, kCap);
    s->commitStatement();
    EXPECT_EQ(s->poolStats()->dirty, 0u);
    EXPECT_GT(s->poolStats()->evictions, 0u) << "pool je morao izbacivati stranice";
    EXPECT_GE(fs::file_size(tbl()) / page::kPageSize, 10 * kCap);
    EXPECT_LE(s->poolStats()->maxResident, kCap);

    // Teška izmjena (brisanja, relokacije, novi retci) također završava čisto.
    s->beginStatement();
    mutateHeavily(*s);
    s->commitStatement();
    EXPECT_EQ(s->poolStats()->dirty, 0u);
    EXPECT_LE(s->poolStats()->maxResident, kCap);
}

TEST_F(PersistentStorageTest, NoDirtyPagesAfterRollbackSmallAndLargerThanPool) {
    constexpr std::size_t kCap = 8;
    auto s = populated(50, kCap, true, 300);
    s->beginStatement();
    s->insert(kT, mkRow(9000));
    s->rollbackStatement();
    EXPECT_EQ(s->poolStats()->dirty, 0u) << "mali rollback";

    s->beginStatement();
    for (int i = 0; i < 500; ++i)
        s->insert(kT, mkRow(20000 + i, 1500));
    s->rollbackStatement();
    EXPECT_FALSE(s->poisoned());
    EXPECT_EQ(s->poolStats()->dirty, 0u) << "veliki rollback";

    s->beginStatement();
    s->dropTable(kT);
    s->rollbackStatement();
    EXPECT_EQ(s->poolStats()->dirty, 0u) << "rollback DROP-a";
    EXPECT_EQ(drain(*s, kT).size(), 50u);
}

TEST_F(PersistentStorageTest, CommittedDataIsOnDiskWhileStorageIsStillAlive) {
    auto s = open(8);
    s->createTable(kT, kTypes);
    constexpr int kRows = 120;
    stmt(*s, [&] {
        for (int i = 0; i < kRows; ++i)
            s->insert(kT, mkRow(i, 300));
    });
    // Destruktor NIJE pozvan: sve mora već biti u datoteci.
    ASSERT_FALSE(fs::exists(jpath()));
    const auto bytes = readFileBytes(tbl());
    ASSERT_GT(bytes.size(), page::kPageSize);
    ASSERT_EQ(bytes.size() % page::kPageSize, 0u);

    // Neovisni Pager nad istim direktorijem (prvi storage i dalje živ).
    Pager other(dir_);
    const std::uint32_t pages = other.pageCount(kT);
    EXPECT_EQ(static_cast<std::size_t>(pages) * page::kPageSize, bytes.size());
    page::PageBuffer meta;
    other.read(kT, 0, meta);
    EXPECT_TRUE(page::metaValid(meta, kT));
    EXPECT_EQ(page::metaLiveRows(meta), static_cast<std::uint64_t>(kRows));
    // Sirovi sadržaj: svaki redak je doslovno u datoteci.
    const std::string raw(bytes.begin(), bytes.end());
    for (int i : {0, 57, kRows - 1})
        EXPECT_NE(raw.find("n" + std::to_string(i) + std::string(300, 'x')), std::string::npos)
            << i;

    // Update i delete također su odmah na disku.
    const auto rows = drain(*s, kT);
    stmt(*s, [&] {
        s->update(kT, rows[5].first, mkRow(5, 7)); // kraći red, ista stranica
        s->remove(kT, rows[6].first);
    });
    const auto bytes2 = readFileBytes(tbl());
    const std::string raw2(bytes2.begin(), bytes2.end());
    EXPECT_NE(raw2, raw);
    Pager other2(dir_);
    page::PageBuffer meta2;
    other2.read(kT, 0, meta2);
    EXPECT_EQ(page::metaLiveRows(meta2), static_cast<std::uint64_t>(kRows - 1));
}

TEST_F(PersistentStorageTest, SecondStorageOverSameDirectorySeesCommittedRowsWhileFirstIsAlive) {
    auto s = open(8);
    s->createTable(kT, kTypes);
    stmt(*s, [&] {
        for (int i = 0; i < 60; ++i)
            s->insert(kT, mkRow(i, 200));
    });
    const auto expected = drain(*s, kT);
    // Prvi storage nije uništen; drugi ga ne smije trebati.
    auto second = reopen(8);
    EXPECT_TRUE(drain(*second, kT) == expected);
    EXPECT_EQ(second->rowCount(kT), 60u);
}

TEST_F(PersistentStorageTest, DestructorWritesNothingToTableFilesOrJournal) {
    auto s = open(8);
    s->createTable(kT, kTypes);
    stmt(*s, [&] {
        for (int i = 0; i < 80; ++i)
            s->insert(kT, mkRow(i, 250));
    });
    const auto rows = drain(*s, kT);
    stmt(*s, [&] { s->remove(kT, rows[4].first); });
    ASSERT_EQ(s->poolStats()->dirty, 0u);
    const auto before = readFileBytes(tbl());
    const auto mtime = fs::last_write_time(tbl());
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(dir_))
        names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());

    s.reset(); // destruktor

    EXPECT_TRUE(readFileBytes(tbl()) == before);
    EXPECT_EQ(fs::last_write_time(tbl()), mtime);
    std::vector<std::string> after;
    for (const auto& e : fs::directory_iterator(dir_))
        after.push_back(e.path().filename().string());
    std::sort(after.begin(), after.end());
    EXPECT_EQ(after, names);
    EXPECT_FALSE(fs::exists(jpath()));
}

} // namespace
} // namespace lusql

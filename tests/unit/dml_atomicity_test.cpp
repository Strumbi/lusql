// Atomarnost DML-a i DDL-a (faza 9, korak 9c):
//  - D2: neuspjela naredba ne pročita nijedan red i ne promijeni nijedan redak (CountingStorage),
//        uz pozitivnu kontrolu i dnevnik događaja (validate-then-apply);
//  - D3: kompenzacija uz FailingStorage;
//  - samotest dvojnika (bez njega bi "nula poziva" vrijedilo i za dvojnik koji ništa ne broji).

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "pipeline_test_util.h"
#include "storage_doubles.h"
#include "storage_factory.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

using Rows = std::vector<std::string>;

// ---------------------------------------------------------------------------
// Samotest dvojnika
// ---------------------------------------------------------------------------

TEST(StorageDoubles, CountingStorageCountsAllTwelveMethodsAndIteratorNext) {
    CountingStorage s;
    s.createTable(1, {Type::Integer});
    s.addColumn(1, Type::Integer);
    const RID r = s.insert(1, {makeInt(1), makeInt(2)});
    s.get(1, r);
    s.update(1, r, {makeInt(3), makeInt(4)});
    s.createIndex(1, "i", 0, IndexKind::Hash);
    s.index(1, "i");
    s.rowCount(1);
    {
        auto it = s.scan(1);
        while (it->next()) {
        }
    }
    s.dropIndex(1, "i");
    s.remove(1, r);
    s.dropTable(1);

    EXPECT_EQ(s.count(Op::CreateTable), 1u);
    EXPECT_EQ(s.count(Op::AddColumn), 1u);
    EXPECT_EQ(s.count(Op::Insert), 1u);
    EXPECT_EQ(s.count(Op::Get), 1u);
    EXPECT_EQ(s.count(Op::Update), 1u);
    EXPECT_EQ(s.count(Op::CreateIndex), 1u);
    EXPECT_EQ(s.count(Op::Index), 1u);
    EXPECT_EQ(s.count(Op::RowCount), 1u);
    EXPECT_EQ(s.count(Op::Scan), 1u);
    EXPECT_EQ(s.count(Op::Next), 2u); // jedan red + kraj
    EXPECT_EQ(s.count(Op::DropIndex), 1u);
    EXPECT_EQ(s.count(Op::Remove), 1u);
    EXPECT_EQ(s.count(Op::DropTable), 1u);
    EXPECT_EQ(s.count(Op::IteratorDestroyed), 1u);
    EXPECT_EQ(s.log().size(), 15u);
    EXPECT_EQ(s.reads(), 7u); // get, index, rowCount, scan, next x2, iterator destroyed
    EXPECT_EQ(s.writes(), 8u);
}

TEST(StorageDoubles, ResetClearsCountersAndLog) {
    CountingStorage s;
    s.createTable(1, {Type::Integer});
    s.resetCounters();
    EXPECT_EQ(s.total(), 0u);
    EXPECT_TRUE(s.log().empty());
}

TEST(StorageDoubles, FailingStorageFiresOnlyOnNthCallAndOnlyOnce) {
    FailingStorage s;
    s.createTable(1, {Type::Integer});
    s.arm(Op::Insert, 2);
    EXPECT_NO_THROW(s.insert(1, {makeInt(1)}));
    EXPECT_THROW(s.insert(1, {makeInt(2)}), LusqlError);
    EXPECT_TRUE(s.fired());
    EXPECT_NO_THROW(s.insert(1, {makeInt(3)}));
    EXPECT_NO_THROW(s.insert(1, {makeInt(4)}));
    EXPECT_EQ(s.inner().rowCount(1), 3u); // pozivi 1, 3, 4; injektirani nije delegiran
}

// ---------------------------------------------------------------------------
// D2: nula čitanja, nula promjena
// ---------------------------------------------------------------------------

// Korak 11c.6: Atomicity i Compensation idu nad InMemoryStorage i PersistentStorage (pool 16).
// Dekoratori (CountingStorage/FailingStorage) omataju odabrani storage; TempDir je prvi član.
class Atomicity : public ::testing::TestWithParam<StorageKind> {
  protected:
    void SetUp() override {
        loadFixture14(cat, st);
        runSql(cat, st, "CREATE INDEX idx_users_id ON users(id) USING HASH");
        st.resetCounters();
    }

    Rows rows(std::string_view sql) { return rowsOf(cat, st, sql); }

    // Pokreće naredbu koja MORA pasti; provjerava vrstu i nula poziva storagea.
    void expectRejectedWithNoStorageCalls(std::string_view sql, ErrorKind kind) {
        st.resetCounters();
        ErrorKind got = ErrorKind::Internal;
        const std::string msg = errorOf(cat, st, sql, &got);
        EXPECT_FALSE(msg.empty()) << "naredba je prošla: " << sql;
        EXPECT_EQ(got, kind) << sql << " -> " << msg;
        EXPECT_EQ(st.total(), 0u) << sql;
        EXPECT_EQ(st.reads(), 0u) << sql;
        EXPECT_EQ(st.writes(), 0u) << sql;
    }

    TempDir dir_;
    Catalog cat;
    CountingStorage st{makeStorage(GetParam(), dir_)};
};
INSTANTIATE_TEST_SUITE_P(Storages, Atomicity,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

TEST_P(Atomicity, FailedUpdateTypeErrorTouchesNothing) {
    const Rows before = rows("SELECT * FROM users");
    expectRejectedWithNoStorageCalls("UPDATE users SET age = 'x' WHERE id = 1",
                                     ErrorKind::TypeMismatch);
    EXPECT_EQ(rows("SELECT * FROM users"), before);
}

TEST_P(Atomicity, FailedInsertsTouchNothing) {
    const std::size_t n = st.storage().rowCount(cat.getTable("users").id);
    expectRejectedWithNoStorageCalls("INSERT INTO users VALUES (10, 'a', 1, 1), (11, 'b', 2, 1), "
                                     "(12, 'c', 'x', 1), (13, 'd', 4, 1), (14, 'e', 5, 1)",
                                     ErrorKind::TypeMismatch);
    expectRejectedWithNoStorageCalls("INSERT INTO users VALUES (10, 'a', 1, 1), (11, 'b')",
                                     ErrorKind::ValueCount);
    EXPECT_EQ(st.storage().rowCount(cat.getTable("users").id), n);
}

TEST_P(Atomicity, FailedDeleteAndUpdateBindErrorsTouchNothing) {
    expectRejectedWithNoStorageCalls("DELETE FROM users WHERE nope = 1", ErrorKind::UnknownColumn);
    expectRejectedWithNoStorageCalls("UPDATE users SET age = 1 WHERE name > 5",
                                     ErrorKind::TypeMismatch);
}

TEST_P(Atomicity, FailedDdlTouchesNeitherStorageNorCatalog) {
    const Catalog before = cat;
    const auto bytes = cat.serialize();
    expectRejectedWithNoStorageCalls("CREATE TABLE users (a INTEGER)", ErrorKind::TableExists);
    expectRejectedWithNoStorageCalls("CREATE TABLE t (a FOO)", ErrorKind::UnknownType);
    expectRejectedWithNoStorageCalls("ALTER TABLE users ADD COLUMN age INTEGER",
                                     ErrorKind::DuplicateColumn);
    expectRejectedWithNoStorageCalls("CREATE INDEX idx_users_id ON cities(id) USING HASH",
                                     ErrorKind::IndexExists);
    EXPECT_TRUE(cat == before);
    EXPECT_EQ(cat.serialize(), bytes); // uključuje nextTableId
}

// POZITIVNA KONTROLA: bez nje bi i dvojnik koji ništa ne broji prošao sve gornje testove.
TEST_P(Atomicity, PositiveControlSuccessfulUpdateIsCounted) {
    st.resetCounters();
    const std::size_t n = countOf(runSql(cat, st, "UPDATE users SET age = 31 WHERE age = 30"));
    EXPECT_EQ(n, 2u);
    EXPECT_GT(st.reads(), 0u);
    EXPECT_GT(st.count(Op::Scan), 0u);
    EXPECT_GT(st.count(Op::Next), 0u);
    EXPECT_EQ(st.count(Op::Update), n);
    EXPECT_EQ(st.writes(), n);
}

TEST_P(Atomicity, PositiveControlSuccessfulDeleteAndInsertAreCounted) {
    st.resetCounters();
    const std::size_t d = countOf(runSql(cat, st, "DELETE FROM users WHERE age = 30"));
    EXPECT_EQ(d, 2u);
    EXPECT_GT(st.reads(), 0u);
    EXPECT_EQ(st.count(Op::Remove), d);
    EXPECT_EQ(st.writes(), d);

    st.resetCounters();
    const std::size_t i =
        countOf(runSql(cat, st, "INSERT INTO users VALUES (7, 'a', 1, 1), (8, 'b', 2, 1)"));
    EXPECT_EQ(i, 2u);
    EXPECT_EQ(st.count(Op::Insert), i);
    EXPECT_EQ(st.reads(), 0u); // BUILD ne čita storage
}

TEST_P(Atomicity, PositiveControlSuccessfulDdlIsCounted) {
    st.resetCounters();
    runSql(cat, st, "CREATE TABLE z (a INTEGER)");
    EXPECT_EQ(st.count(Op::CreateTable), 1u);
    runSql(cat, st, "ALTER TABLE z ADD COLUMN b TEXT");
    EXPECT_EQ(st.count(Op::AddColumn), 1u);
    runSql(cat, st, "CREATE INDEX iz ON z(a) USING BTREE");
    EXPECT_EQ(st.count(Op::CreateIndex), 1u);
    runSql(cat, st, "DROP TABLE z");
    EXPECT_EQ(st.count(Op::DropTable), 1u);
}

TEST_P(Atomicity, EventLogAllReadsPrecedeFirstWriteForUpdateAndDelete) {
    for (const char* sql :
         {"UPDATE users SET age = age", "UPDATE users SET age = 1 WHERE id = 1",
          "DELETE FROM users WHERE id = 3", "UPDATE users SET age = 2 WHERE age >= 1",
          "DELETE FROM users WHERE id = 1", "DELETE FROM users"}) {
        st.resetCounters();
        const std::size_t n = countOf(runSql(cat, st, sql));
        EXPECT_GT(n, 0u) << sql; // inače dokaz nije netrivijalan
        EXPECT_GT(st.writes(), 0u) << sql;
        EXPECT_GT(st.reads(), 0u) << sql;
        EXPECT_TRUE(st.allReadsPrecedeWrites()) << sql;

        // Eksplicitno: indeks zadnjeg čitanja < indeks prvog pisanja.
        std::size_t lastRead = 0, firstWrite = st.log().size();
        for (std::size_t k = 0; k < st.log().size(); ++k) {
            if (isRead(st.log()[k].op)) {
                lastRead = k;
            } else if (firstWrite == st.log().size()) {
                firstWrite = k;
            }
        }
        EXPECT_LT(lastRead, firstWrite) << sql;
    }
}

// Provjera da je sama provjera redoslijeda sposobna pasti.
TEST_P(Atomicity, EventLogCheckerDetectsInterleaving) {
    CountingStorage s;
    s.createTable(1, {Type::Integer});
    const RID r = s.insert(1, {makeInt(1)});
    s.get(1, r);
    EXPECT_FALSE(s.allReadsPrecedeWrites());
}

// Ugovor RowIteratora (storage_engine.h, točka 1): tablica se ne mijenja dok iterator nije
// potrošen. Dokaz: destruktor omotanog iteratora (SeqScan::close() resetira unique_ptr) prethodi
// prvom pisanju.
static std::size_t indexOfFirstWrite(const CountingStorage& s) {
    for (std::size_t k = 0; k < s.log().size(); ++k) {
        if (!isRead(s.log()[k].op)) {
            return k;
        }
    }
    return s.log().size();
}

TEST_P(Atomicity, IteratorIsDestroyedBeforeFirstWriteForSeqScanUpdateAndDelete) {
    // Bez filtra po indeksiranom stupcu: koristi se SeqScan (idx_users_id postoji samo na id).
    for (const char* sql : {"UPDATE users SET age = 2 WHERE age >= 1", "UPDATE users SET age = age",
                            "DELETE FROM users WHERE age >= 1", "DELETE FROM users"}) {
        st.resetCounters();
        const std::size_t n = countOf(runSql(cat, st, sql));
        EXPECT_GT(n, 0u) << sql;
        EXPECT_GT(st.writes(), 0u) << sql;
        ASSERT_GT(st.count(Op::Scan), 0u) << sql << " (nije SeqScan)";
        EXPECT_EQ(st.count(Op::IteratorDestroyed), st.count(Op::Scan)) << sql;

        const std::size_t firstWrite = indexOfFirstWrite(st);
        ASSERT_LT(firstWrite, st.log().size()) << sql;
        std::size_t firstDestroyed = st.log().size();
        for (std::size_t k = 0; k < st.log().size(); ++k) {
            if (st.log()[k].op == Op::IteratorDestroyed) {
                firstDestroyed = k;
                break;
            }
        }
        EXPECT_LT(firstDestroyed, firstWrite) << sql;
        EXPECT_TRUE(st.iteratorsDestroyedBeforeFirstWrite()) << sql;
    }
}

TEST_P(Atomicity, IndexScanUpdateAndDeleteReadBeforeWritesAndOpenNoStorageIterator) {
    // IndexScan nema RowIterator: rids_ se kopiraju iz indeksa, retci se čitaju s get().
    // Zato nema Scan/IteratorDestroyed događaja; dokaz je da sva čitanja prethode pisanju.
    for (const char* sql :
         {"UPDATE users SET age = 99 WHERE id = 1", "DELETE FROM users WHERE id = 2"}) {
        st.resetCounters();
        const std::size_t n = countOf(runSql(cat, st, sql));
        EXPECT_GT(n, 0u) << sql;
        EXPECT_GT(st.writes(), 0u) << sql;
        EXPECT_GT(st.count(Op::Index), 0u) << sql << " (nije IndexScan)";
        EXPECT_GT(st.count(Op::Get), 0u) << sql;
        EXPECT_EQ(st.count(Op::Scan), 0u) << sql;
        EXPECT_EQ(st.count(Op::IteratorDestroyed), 0u) << sql;
        EXPECT_TRUE(st.allReadsPrecedeWrites()) << sql;
        EXPECT_TRUE(st.iteratorsDestroyedBeforeFirstWrite()) << sql;
    }
}

// NEGATIVNA KONTROLA: provjera zatvaranja iteratora mora moći pasti.
TEST_P(Atomicity, IteratorDestroyedCheckerDetectsWriteWhileIteratorAlive) {
    CountingStorage s;
    s.createTable(1, {Type::Integer});
    const RID r = s.insert(1, {makeInt(1)});
    s.resetCounters(); // pripremna pisanja ne ulaze u dnevnik
    {
        auto it = s.scan(1);
        s.update(1, r, {makeInt(2)}); // pisanje dok iterator živi
        while (it->next()) {
        }
    }
    EXPECT_EQ(s.count(Op::IteratorDestroyed), 1u);
    EXPECT_FALSE(s.iteratorsDestroyedBeforeFirstWrite());

    // Pozitivna strana istog dvojnika: iterator zatvoren prije pisanja -> true.
    CountingStorage ok;
    ok.createTable(1, {Type::Integer});
    const RID r2 = ok.insert(1, {makeInt(1)});
    ok.resetCounters();
    {
        auto it = ok.scan(1);
        while (it->next()) {
        }
    }
    ok.update(1, r2, {makeInt(2)});
    EXPECT_TRUE(ok.iteratorsDestroyedBeforeFirstWrite());
}

// ---------------------------------------------------------------------------
// D3: kompenzacija
// ---------------------------------------------------------------------------

class Compensation : public ::testing::TestWithParam<StorageKind> {
  protected:
    void SetUp() override {
        runSql(cat, st, "CREATE TABLE t (a INTEGER, b INTEGER)");
        runSql(cat, st, "INSERT INTO t VALUES (1, 10), (2, 20), (3, 30), (4, 40)");
        runSql(cat, st, "CREATE INDEX ia ON t(a) USING BTREE");
        runSql(cat, st, "CREATE INDEX ib ON t(b) USING HASH");
        tid = cat.getTable("t").id;
        st.resetCounters();
    }

    void expectInjected(std::string_view sql) {
        ErrorKind k = ErrorKind::Parse;
        const std::string msg = errorOf(cat, st, sql, &k);
        EXPECT_EQ(k, ErrorKind::Internal) << sql;
        EXPECT_NE(msg.find("injected"), std::string::npos) << msg;
        EXPECT_TRUE(st.fired());
    }

    void expectIndexesConsistent() {
        expectIndexMatchesScan(st, tid, 0, "ia");
        expectIndexMatchesScan(st, tid, 1, "ib");
    }

    TempDir dir_;
    Catalog cat;
    FailingStorage st{makeStorage(GetParam(), dir_)};
    TableId tid = kInvalidTableId;
};
INSTANTIATE_TEST_SUITE_P(Storages, Compensation,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

TEST_P(Compensation, InsertFailureOnThirdOfFourRollsBackEverything) {
    const auto before = allRows(st, tid);
    st.arm(Op::Insert, 3);
    expectInjected("INSERT INTO t VALUES (5, 50), (6, 60), (7, 70), (8, 80)");
    st.disarm();
    EXPECT_EQ(st.storage().rowCount(tid), before.size());
    EXPECT_EQ(allRows(st, tid), before);
    EXPECT_EQ(rowsOf(cat, st, "SELECT * FROM t WHERE a >= 5").size(), 0u);
    expectIndexesConsistent();
}

TEST_P(Compensation, UpdateFailureOnKthRestoresAllOldRows) {
    const auto before = allRows(st, tid);
    for (std::size_t k = 1; k <= 4; ++k) {
        st.arm(Op::Update, k);
        expectInjected("UPDATE t SET a = b, b = a");
        st.disarm();
        EXPECT_EQ(allRows(st, tid), before) << "k=" << k;
        expectIndexesConsistent();
    }
}

TEST_P(Compensation, UpdateFailureCallsCompensationsInReverseOrder) {
    st.arm(Op::Update, 3);
    expectInjected("UPDATE t SET b = 99");
    st.disarm();
    std::vector<RID> updated;
    for (const Event& e : st.log()) {
        if (e.op == Op::Update) {
            updated.push_back(*e.rid);
        }
    }
    // 3 pokušaja (r0, r1, r2; treći pao) + kompenzacije r1, r0
    ASSERT_EQ(updated.size(), 5u);
    EXPECT_EQ(updated[3], updated[1]);
    EXPECT_EQ(updated[4], updated[0]);
}

TEST_P(Compensation, ScanFailureInCollectPhaseCausesZeroWrites) {
    const auto before = allRows(st, tid);
    st.resetCounters();
    st.arm(Op::Scan, 1);
    expectInjected("UPDATE t SET b = 1");
    EXPECT_EQ(st.writes(), 0u);
    st.arm(Op::Scan, 1);
    expectInjected("DELETE FROM t WHERE b > 0");
    EXPECT_EQ(st.writes(), 0u);
    st.disarm();
    EXPECT_EQ(allRows(st, tid), before);
}

TEST_P(Compensation, IteratorNextFailureInCollectPhaseCausesZeroWrites) {
    const auto before = allRows(st, tid);
    for (std::size_t n : {1u, 2u, 4u}) {
        st.resetCounters();
        st.arm(Op::Next, n);
        expectInjected("UPDATE t SET b = 1");
        EXPECT_EQ(st.writes(), 0u) << "next n=" << n;
        st.arm(Op::Next, n);
        expectInjected("DELETE FROM t");
        EXPECT_EQ(st.writes(), 0u) << "next n=" << n;
    }
    st.disarm();
    EXPECT_EQ(allRows(st, tid), before);
    expectIndexesConsistent();
}

// NIJE poželjno ponašanje, nego dokumentirano ograničenje: DELETE se ne kompenzira jer
// StorageEngine nema operaciju koja vraća obrisani RID u život. Zatvara ga statement journal u
// fazi 11; kad se to dogodi, ovaj test se MORA preokrenuti (retci vraćeni), a ne obrisati.
TEST_P(Compensation,
       DeleteFailureOnKthRemoveLeavesFirstKMinusOneDeletedIsADocumentedLimitationUntilPhase11) {
    ASSERT_EQ(st.storage().rowCount(tid), 4u);
    st.arm(Op::Remove, 3);
    expectInjected("DELETE FROM t");
    st.disarm();
    // Korak 11c.6: ovo je JEDINA namjerna razlika storagea u ovom testu (engine.h: "to ograničenje
    // postoji samo u memoriji"). Memory: prvih k-1 = 2 ostaje obrisano (nema journala). Persistent:
    // runSql zove rollbackStatement() pri iznimci, pa journal vraća sva 4 retka.
    if (GetParam() == StorageKind::Memory) {
        EXPECT_EQ(st.storage().rowCount(tid), 2u);
    } else {
        EXPECT_EQ(st.storage().rowCount(tid), 4u);
        EXPECT_EQ(allRows(st, tid).size(), 4u);
    }
    expectIndexesConsistent(); // makar, indeksi i scan ostaju međusobno konzistentni
}

} // namespace

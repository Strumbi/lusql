// Ugovor StorageEngine-a (korak 11c.6): isti testovi nad InMemoryStorage i PersistentStorage
// (pool 16). Preuzeti i preformulirani iz in_memory_storage_test.cpp i storage_index_test.cpp.
//
// Pravila parametrizacije:
// - Nijedan RID nije hardkodiran. InMemoryStorage počinje od (0,0), PersistentStorage od (1,0).
//   Provjerava se redoslijed (RID-ovi rastu uz redoslijed umetanja) i jednakost, a poruke
//   grešaka se grade iz stvarnih RID-ova, ali su inače doslovne (identične u oba storagea).
// - Svojstva samo jedne izvedbe (RID prelazi granicu stranice od 65536 slotova, iterator čita
//   žive slotove, persistCatalog no-op) ostaju u in_memory_storage_test.cpp.
#include "index/index.h"
#include "lusql/error.h"
#include "storage/storage_engine.h"
#include "storage_factory.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace lusql {
namespace {

using testutil::StorageKind;
using testutil::StorageKindName;
using Rids = std::vector<RID>;

constexpr TableId kT = 1;
constexpr TableId kU = 2;

const std::vector<Type> kAllTypes = {Type::Integer, Type::Text, Type::Boolean, Type::Double};

Row allRow(std::int64_t i) {
    return Row{makeInt(i), makeText("t" + std::to_string(i)), makeBool(i % 2 == 0),
               makeDouble(static_cast<double>(i) + 0.5)};
}

Row intRow(std::int64_t i) {
    return Row{makeInt(i)};
}

// Vlastiti ispis RID-a (ne iz produkcijskog koda), da test nije kružan.
std::string ridStr(RID r) {
    return "(" + std::to_string(r.page) + "," + std::to_string(r.slot) + ")";
}

// Doslovna poruka (what()) bačene greške, ili "<no exception>".
std::string errText(const std::function<void()>& f) {
    try {
        f();
    } catch (const InternalError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
        return e.what();
    } catch (...) {
        return "<wrong exception type>";
    }
    return "<no exception>";
}

// Cijela poruka mora biti točno "internal error: storage: <rest>".
void expectMsg(const std::function<void()>& f, const std::string& rest) {
    EXPECT_EQ(errText(f), "internal error: storage: " + rest);
}

std::vector<ScanItem> drain(StorageEngine& s, TableId id) {
    std::vector<ScanItem> out;
    auto it = s.scan(id);
    while (auto item = it->next())
        out.push_back(*item);
    return out;
}

std::string deletedMsg(RID r, TableId t = kT) {
    return "rid " + ridStr(r) + " is deleted in table " + std::to_string(t);
}
std::string rangeMsg(RID r, TableId t = kT) {
    return "rid " + ridStr(r) + " out of range in table " + std::to_string(t);
}

class StorageContract : public ::testing::TestWithParam<StorageKind> {
  protected:
    // TempDir je član PRIJE storagea: uništava se zadnji.
    testutil::TempDir dir_;
    std::unique_ptr<StorageEngine> owned_ = testutil::makeStorage(GetParam(), dir_);
    StorageEngine& s = *owned_;

    // hasTable nije dio StorageEngine sučelja; postojanje se provjerava preko rowCount.
    bool has(TableId id) {
        try {
            (void)s.rowCount(id);
            return true;
        } catch (const InternalError&) {
            return false;
        }
    }

    // Mjesto uz kraj naredbe (no-op za Memory; za Persistent write-through + journal).
    void endStatement() {
        s.commitStatement();
        s.beginStatement();
    }

    Rids insertN(TableId t, int n, std::int64_t from = 0) {
        Rids r;
        for (int i = 0; i < n; ++i)
            r.push_back(s.insert(t, intRow(from + i)));
        return r;
    }

    // RID koji je sigurno iza zadnjeg umetnutog (isti page, slot + 1) i na sljedećoj stranici.
    static RID pastSlot(RID last) {
        return RID{last.page, static_cast<std::uint16_t>(last.slot + 1)};
    }
    static RID pastPage(RID last) { return RID{last.page + 1, 0}; }
};

INSTANTIATE_TEST_SUITE_P(Storages, StorageContract,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

// ---------------- DDL, insert / get / update ----------------

TEST_P(StorageContract, InsertGetRoundTrip) {
    s.createTable(kT, kAllTypes);
    RID a = s.insert(kT, allRow(7));
    RID b = s.insert(kT, Row{kNull, kNull, kNull, kNull});
    EXPECT_NE(a, b);
    EXPECT_EQ(s.get(kT, a), allRow(7));
    EXPECT_EQ(s.get(kT, b), (Row{kNull, kNull, kNull, kNull}));
}

TEST_P(StorageContract, InsertReturnsStrictlyIncreasingRidsInInsertOrder) {
    s.createTable(kT, {Type::Integer});
    Rids r = insertN(kT, 50);
    for (std::size_t i = 1; i < r.size(); ++i)
        EXPECT_LT(r[i - 1], r[i]) << i;
    // redoslijed RID-a == redoslijed umetanja == redoslijed scana
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 50u);
    for (std::size_t i = 0; i < items.size(); ++i) {
        EXPECT_EQ(items[i].first, r[i]);
        EXPECT_EQ(items[i].second, intRow(static_cast<std::int64_t>(i)));
    }
}

TEST_P(StorageContract, GetReturnsIndependentCopy) {
    s.createTable(kT, kAllTypes);
    RID r = s.insert(kT, allRow(1));
    Row copy = s.get(kT, r);
    copy[0] = makeInt(999);
    copy[1] = makeText("izmijenjeno");
    EXPECT_EQ(s.get(kT, r), allRow(1));
}

TEST_P(StorageContract, UpdateReplacesRowKeepsRid) {
    s.createTable(kT, kAllTypes);
    RID first = s.insert(kT, allRow(1));
    RID r = s.insert(kT, allRow(2));
    s.update(kT, r, allRow(20));
    EXPECT_EQ(s.get(kT, r), allRow(20));
    EXPECT_EQ(s.get(kT, first), allRow(1));
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[1].first, r);
}

TEST_P(StorageContract, UpdateGrowingRowKeepsRidAndOrder) {
    s.createTable(kT, {Type::Integer, Type::Text});
    Rids r;
    for (int i = 0; i < 40; ++i)
        r.push_back(s.insert(kT, Row{makeInt(i), makeText("x")}));
    const std::string big(3000, 'g');
    s.update(kT, r[5], Row{makeInt(5), makeText(big)});
    s.update(kT, r[20], Row{makeInt(20), makeText(big)});
    EXPECT_EQ(s.get(kT, r[5]), (Row{makeInt(5), makeText(big)}));
    EXPECT_EQ(s.get(kT, r[20]), (Row{makeInt(20), makeText(big)}));
    EXPECT_EQ(s.get(kT, r[6]), (Row{makeInt(6), makeText("x")}));
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 40u);
    for (std::size_t i = 0; i < items.size(); ++i)
        EXPECT_EQ(items[i].first, r[i]) << i;
    EXPECT_EQ(s.rowCount(kT), 40u);
    // smanjenje natrag
    s.update(kT, r[5], Row{makeInt(5), makeText("")});
    EXPECT_EQ(s.get(kT, r[5]), (Row{makeInt(5), makeText("")}));
    EXPECT_EQ(s.rowCount(kT), 40u);
}

TEST_P(StorageContract, TablesAreIndependent) {
    s.createTable(kT, {Type::Integer});
    s.createTable(kU, {Type::Text});
    RID a = s.insert(kT, intRow(1));
    RID b = s.insert(kU, Row{makeText("x")});
    EXPECT_EQ(s.get(kT, a), intRow(1));
    EXPECT_EQ(s.get(kU, b), Row{makeText("x")});
    s.remove(kT, a);
    EXPECT_EQ(s.get(kU, b), Row{makeText("x")});
    EXPECT_TRUE(drain(s, kT).empty());
    EXPECT_EQ(drain(s, kU).size(), 1u);
    EXPECT_EQ(s.rowCount(kT), 0u);
    EXPECT_EQ(s.rowCount(kU), 1u);
}

TEST_P(StorageContract, DropTableRemovesData) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    EXPECT_TRUE(has(kT));
    s.dropTable(kT);
    EXPECT_FALSE(has(kT));
    expectMsg([&] { s.get(kT, r); }, "unknown table id 1");
    expectMsg([&] { s.scan(kT); }, "unknown table id 1");
    s.createTable(kT, {Type::Integer}); // ponovno stvorena tablica je prazna
    EXPECT_TRUE(drain(s, kT).empty());
    EXPECT_EQ(s.rowCount(kT), 0u);
}

TEST_P(StorageContract, DropTableOtherTableUntouched) {
    s.createTable(kT, {Type::Integer});
    s.createTable(kU, {Type::Integer});
    insertN(kT, 3);
    Rids u = insertN(kU, 3, 100);
    s.dropTable(kT);
    EXPECT_TRUE(has(kU));
    EXPECT_EQ(s.get(kU, u[1]), intRow(101));
    EXPECT_EQ(drain(s, kU).size(), 3u);
}

TEST_P(StorageContract, TableExistenceFollowsCreateAndDrop) {
    EXPECT_FALSE(has(kT));
    s.createTable(kT, {Type::Integer});
    EXPECT_TRUE(has(kT));
    EXPECT_FALSE(has(kU));
}

// ---------------- remove, tombstonei, stabilnost RID-ova ----------------

TEST_P(StorageContract, RemoveThenGetThrows) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.remove(kT, r);
    expectMsg([&] { s.get(kT, r); }, deletedMsg(r));
}

TEST_P(StorageContract, RemoveTwiceThrows) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.remove(kT, r);
    expectMsg([&] { s.remove(kT, r); }, deletedMsg(r));
}

TEST_P(StorageContract, UpdateDeletedThrows) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.remove(kT, r);
    expectMsg([&] { s.update(kT, r, intRow(2)); }, deletedMsg(r));
    EXPECT_TRUE(drain(s, kT).empty());
}

TEST_P(StorageContract, RidStableAfterMiddleDelete) {
    s.createTable(kT, {Type::Integer});
    Rids rids = insertN(kT, 5);
    s.remove(kT, rids[2]);
    for (int i : {0, 1, 3, 4})
        EXPECT_EQ(s.get(kT, rids[static_cast<std::size_t>(i)]), intRow(i));
    expectMsg([&] { s.get(kT, rids[2]); }, deletedMsg(rids[2]));
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 4u);
    std::size_t k = 0;
    for (int i : {0, 1, 3, 4}) {
        EXPECT_EQ(items[k].first, rids[static_cast<std::size_t>(i)]);
        EXPECT_EQ(items[k].second, intRow(i));
        ++k;
    }
}

TEST_P(StorageContract, NoSlotReuseAfterDelete) {
    s.createTable(kT, {Type::Integer});
    RID a = s.insert(kT, intRow(0));
    RID b = s.insert(kT, intRow(1));
    s.remove(kT, a);
    s.remove(kT, b);
    RID c = s.insert(kT, intRow(2));
    EXPECT_NE(c, a);
    EXPECT_NE(c, b);
    EXPECT_GT(c, b); // redoslijed RID-a == redoslijed umetanja, i nakon brisanja
    expectMsg([&] { s.get(kT, a); }, deletedMsg(a));
    expectMsg([&] { s.get(kT, b); }, deletedMsg(b));
    EXPECT_EQ(s.get(kT, c), intRow(2));
}

TEST_P(StorageContract, ScanSkipsTombstones) {
    s.createTable(kT, {Type::Integer});
    Rids r = insertN(kT, 5);
    s.remove(kT, r[0]);
    s.remove(kT, r[2]);
    s.remove(kT, r[4]);
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0].first, r[1]);
    EXPECT_EQ(items[1].first, r[3]);
}

TEST_P(StorageContract, ScanAllDeletedIsEmpty) {
    s.createTable(kT, {Type::Integer});
    Rids r = insertN(kT, 3);
    for (RID x : r)
        s.remove(kT, x);
    EXPECT_TRUE(drain(s, kT).empty());
    EXPECT_EQ(s.rowCount(kT), 0u);
}

// ---------------- addColumn ----------------

TEST_P(StorageContract, AddColumnOldRowsReadAsNull) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.addColumn(kT, Type::Text);
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), kNull}));
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0].second, (Row{makeInt(1), kNull}));
}

TEST_P(StorageContract, AddColumnTwicePadsTwoNulls) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.addColumn(kT, Type::Text);
    s.addColumn(kT, Type::Boolean);
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), kNull, kNull}));
    EXPECT_EQ(drain(s, kT)[0].second, (Row{makeInt(1), kNull, kNull}));
}

TEST_P(StorageContract, InsertAfterAddColumnRequiresFullWidth) {
    s.createTable(kT, {Type::Integer});
    s.addColumn(kT, Type::Text);
    expectMsg([&] { s.insert(kT, intRow(1)); }, "row has 1 values, table 1 has 2 columns");
    EXPECT_TRUE(drain(s, kT).empty());
}

TEST_P(StorageContract, UpdateShortRowRequiresFullWidth) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.addColumn(kT, Type::Text);
    expectMsg([&] { s.update(kT, r, intRow(2)); }, "row has 1 values, table 1 has 2 columns");
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), kNull}));
    s.update(kT, r, Row{makeInt(2), makeText("a")});
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(2), makeText("a")}));
}

TEST_P(StorageContract, NewRowsAfterAddColumnRoundTrip) {
    s.createTable(kT, {Type::Integer});
    RID old = s.insert(kT, intRow(1));
    s.addColumn(kT, Type::Text);
    RID fresh = s.insert(kT, Row{makeInt(2), makeText("n")});
    EXPECT_EQ(s.get(kT, fresh), (Row{makeInt(2), makeText("n")}));
    EXPECT_EQ(s.get(kT, old), (Row{makeInt(1), kNull}));
    EXPECT_LT(old, fresh);
}

TEST_P(StorageContract, AddColumnTypeIsEnforcedOnNewColumn) {
    s.createTable(kT, {Type::Integer});
    s.addColumn(kT, Type::Boolean);
    expectMsg([&] { s.insert(kT, Row{makeInt(1), makeInt(1)}); }, "type mismatch at column 1");
    EXPECT_NO_THROW(s.insert(kT, Row{makeInt(1), makeBool(true)}));
}

// ---------------- scan ----------------

TEST_P(StorageContract, ScanEmptyTableReturnsNullopt) {
    s.createTable(kT, {Type::Integer});
    auto it = s.scan(kT);
    EXPECT_FALSE(it->next().has_value());
}

TEST_P(StorageContract, ScanInInsertOrder) {
    s.createTable(kT, {Type::Integer});
    Rids r;
    for (int i = 0; i < 10; ++i)
        r.push_back(s.insert(kT, intRow(i * 3)));
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 10u);
    for (std::size_t i = 0; i < 10; ++i) {
        EXPECT_EQ(items[i].first, r[i]);
        EXPECT_EQ(items[i].second, intRow(static_cast<std::int64_t>(i) * 3));
    }
}

TEST_P(StorageContract, ScanAfterEndStaysNullopt) {
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    auto it = s.scan(kT);
    EXPECT_TRUE(it->next().has_value());
    EXPECT_FALSE(it->next().has_value());
    EXPECT_FALSE(it->next().has_value());
    // ugovor 4: nakon kraja uvijek nullopt, i nakon inserta i nakon dropa
    s.insert(kT, intRow(2));
    EXPECT_FALSE(it->next().has_value());
    s.dropTable(kT);
    EXPECT_FALSE(it->next().has_value());
}

TEST_P(StorageContract, DropDuringScanThrows) {
    s.createTable(kT, {Type::Integer});
    insertN(kT, 2);
    auto it = s.scan(kT);
    ASSERT_TRUE(it->next().has_value());
    s.dropTable(kT);
    expectMsg([&] { it->next(); }, "table 1 dropped during scan");
}

TEST_P(StorageContract, DropAndRecreateDuringScanThrows) {
    s.createTable(kT, {Type::Integer});
    insertN(kT, 2);
    auto it = s.scan(kT);
    ASSERT_TRUE(it->next().has_value());
    s.dropTable(kT);
    s.createTable(kT, {Type::Integer});
    insertN(kT, 2, 10);
    expectMsg([&] { it->next(); }, "table 1 dropped during scan");
}

TEST_P(StorageContract, TwoConcurrentScansIndependent) {
    s.createTable(kT, {Type::Integer});
    insertN(kT, 4);
    auto a = s.scan(kT);
    auto b = s.scan(kT);
    EXPECT_EQ(a->next()->second, intRow(0));
    EXPECT_EQ(a->next()->second, intRow(1));
    EXPECT_EQ(b->next()->second, intRow(0));
    EXPECT_EQ(a->next()->second, intRow(2));
    EXPECT_EQ(b->next()->second, intRow(1));
}

TEST_P(StorageContract, ReopenedScanStartsFromBeginning) {
    s.createTable(kT, {Type::Integer});
    insertN(kT, 3);
    auto it = s.scan(kT);
    it->next();
    it.reset();
    EXPECT_EQ(drain(s, kT).size(), 3u);
}

// ---------------- greške ----------------

TEST_P(StorageContract, UnknownTableThrowsForEveryOp) {
    const std::string m = "unknown table id 9";
    expectMsg([&] { s.dropTable(9); }, m);
    expectMsg([&] { s.addColumn(9, Type::Integer); }, m);
    expectMsg([&] { s.insert(9, intRow(1)); }, m);
    expectMsg([&] { s.get(9, RID{1, 0}); }, m);
    expectMsg([&] { s.update(9, RID{1, 0}, intRow(1)); }, m);
    expectMsg([&] { s.remove(9, RID{1, 0}); }, m);
    expectMsg([&] { s.scan(9); }, m);
    expectMsg([&] { s.rowCount(9); }, m);
    expectMsg([&] { s.createIndex(9, "ix", 0, IndexKind::Hash); }, m);
    expectMsg([&] { s.dropIndex(9, "ix"); }, m);
    expectMsg([&] { (void)s.index(9, "ix"); }, m);
}

TEST_P(StorageContract, CreateTableDuplicateIdThrows) {
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    expectMsg([&] { s.createTable(kT, {Type::Text}); }, "table id 1 already exists");
    EXPECT_EQ(drain(s, kT).size(), 1u); // postojeća tablica netaknuta
    expectMsg([&] { s.insert(kT, Row{makeText("x")}); }, "type mismatch at column 0");
}

TEST_P(StorageContract, CreateTableInvalidIdThrows) {
    expectMsg([&] { s.createTable(kInvalidTableId, {Type::Integer}); }, "invalid table id 0");
    EXPECT_FALSE(has(kInvalidTableId));
}

TEST_P(StorageContract, CreateTableNoColumnsThrows) {
    expectMsg([&] { s.createTable(kT, {}); }, "table 1 has no columns");
    EXPECT_FALSE(has(kT));
}

TEST_P(StorageContract, RidOutOfRangeThrows) {
    s.createTable(kT, {Type::Integer});
    RID last = s.insert(kT, intRow(1));
    const RID pastSlotRid = pastSlot(last);
    const RID pastPageRid = pastPage(last);
    const RID huge{0xFFFFFFFFu, 0xFFFF};
    expectMsg([&] { s.get(kT, pastSlotRid); }, rangeMsg(pastSlotRid));
    expectMsg([&] { s.get(kT, pastPageRid); }, rangeMsg(pastPageRid));
    expectMsg([&] { s.update(kT, pastSlotRid, intRow(1)); }, rangeMsg(pastSlotRid));
    expectMsg([&] { s.remove(kT, pastPageRid); }, rangeMsg(pastPageRid));
    expectMsg([&] { s.get(kT, huge); }, rangeMsg(huge));
    expectMsg([&] { s.update(kT, huge, intRow(1)); }, rangeMsg(huge));
    expectMsg([&] { s.remove(kT, huge); }, rangeMsg(huge));
    EXPECT_EQ(s.get(kT, last), intRow(1));
    EXPECT_EQ(s.rowCount(kT), 1u);
}

TEST_P(StorageContract, InsertWrongWidthThrows) {
    s.createTable(kT, {Type::Integer, Type::Text});
    expectMsg([&] { s.insert(kT, intRow(1)); }, "row has 1 values, table 1 has 2 columns");
    expectMsg([&] { s.insert(kT, Row{makeInt(1), makeText("a"), makeInt(3)}); },
              "row has 3 values, table 1 has 2 columns");
    expectMsg([&] { s.insert(kT, Row{}); }, "row has 0 values, table 1 has 2 columns");
}

TEST_P(StorageContract, InsertTypeMismatchThrows) {
    s.createTable(kT, kAllTypes);
    expectMsg(
        [&] { s.insert(kT, Row{makeText("a"), makeText("b"), makeBool(true), makeDouble(1)}); },
        "type mismatch at column 0");
    expectMsg([&] { s.insert(kT, Row{makeInt(1), makeText("b"), makeInt(1), makeDouble(1)}); },
              "type mismatch at column 2");
    // INTEGER u DOUBLE stupcu je mismatch
    expectMsg([&] { s.insert(kT, Row{makeInt(1), makeText("b"), makeBool(true), makeInt(1)}); },
              "type mismatch at column 3");
}

TEST_P(StorageContract, UpdateErrorsAreExact) {
    s.createTable(kT, {Type::Integer, Type::Text});
    RID r = s.insert(kT, Row{makeInt(1), makeText("a")});
    expectMsg([&] { s.update(kT, r, Row{makeInt(2), makeInt(3)}); }, "type mismatch at column 1");
    expectMsg([&] { s.update(kT, r, intRow(2)); }, "row has 1 values, table 1 has 2 columns");
    expectMsg([&] { s.update(kT, r, Row{makeInt(1), makeText("a"), kNull}); },
              "row has 3 values, table 1 has 2 columns");
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), makeText("a")}));
}

TEST_P(StorageContract, NullAllowedInAnyColumn) {
    s.createTable(kT, kAllTypes);
    for (std::size_t c = 0; c < 4; ++c) {
        Row r = allRow(1);
        r[c] = kNull;
        RID rid = s.insert(kT, r);
        EXPECT_EQ(s.get(kT, rid), r);
        s.update(kT, rid, allRow(2));
        s.update(kT, rid, r);
        EXPECT_EQ(s.get(kT, rid), r);
    }
}

TEST_P(StorageContract, FailedInsertLeavesTableUnchangedAndDoesNotConsumeRid) {
    s.createTable(kT, {Type::Integer});
    RID first = s.insert(kT, intRow(1));
    expectMsg([&] { s.insert(kT, Row{makeText("x")}); }, "type mismatch at column 0");
    expectMsg([&] { s.insert(kT, Row{}); }, "row has 0 values, table 1 has 1 columns");
    EXPECT_EQ(drain(s, kT).size(), 1u);
    RID second = s.insert(kT, intRow(2));
    EXPECT_LT(first, second);
    // nijedan RID nije potrošen: drugi je neposredni sljedbenik prvog (isti page, slot + 1)
    EXPECT_EQ(second, pastSlot(first));
}

TEST_P(StorageContract, FailedUpdateLeavesRowUnchanged) {
    s.createTable(kT, {Type::Integer, Type::Text});
    RID r = s.insert(kT, Row{makeInt(1), makeText("a")});
    EXPECT_THROW(s.update(kT, r, Row{makeInt(2), makeInt(3)}), InternalError);
    EXPECT_THROW(s.update(kT, r, intRow(2)), InternalError);
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), makeText("a")}));
}

// ---------------- skala (preko granice stranice kod Persistent; pool 16) ----------------

TEST_P(StorageContract, ManyRowsWithDeletes) {
    s.createTable(kT, {Type::Integer});
    Rids rids;
    for (std::int64_t i = 0; i < 20000; ++i)
        rids.push_back(s.insert(kT, intRow(i)));
    for (std::size_t i = 0; i < rids.size(); i += 3)
        s.remove(kT, rids[i]);
    auto items = drain(s, kT);
    std::size_t expected = 0;
    for (std::size_t i = 0; i < rids.size(); ++i) {
        if (i % 3 == 0) {
            if (i % 997 == 0) { // uzorak: get svakog bi bio spor, a scan već pokriva sve
                expectMsg([&] { s.get(kT, rids[i]); }, deletedMsg(rids[i]));
            }
            continue;
        }
        ASSERT_LT(expected, items.size());
        EXPECT_EQ(items[expected].first, rids[i]);
        EXPECT_EQ(items[expected].second, intRow(static_cast<std::int64_t>(i)));
        ++expected;
    }
    EXPECT_EQ(items.size(), expected);
    EXPECT_EQ(s.rowCount(kT), expected);
}

TEST_P(StorageContract, RidsStrictlyIncreaseAcrossManyPages) {
    s.createTable(kT, {Type::Integer, Type::Text});
    Rids rids;
    for (std::int64_t i = 0; i < 3000; ++i)
        rids.push_back(s.insert(kT, Row{makeInt(i), makeText(std::string(100, 'p'))}));
    for (std::size_t i = 1; i < rids.size(); ++i)
        ASSERT_LT(rids[i - 1], rids[i]) << i;
    if (GetParam() == StorageKind::Persistent) {
        // Memory ima 65536 slotova po stranici, pa se tamo stranica ne mijenja.
        EXPECT_NE(rids.front().page, rids.back().page);
    }
}

// ---------------- rowCount ----------------

TEST_P(StorageContract, RowCountEmptyThenInserts) {
    s.createTable(kT, {Type::Integer});
    EXPECT_EQ(s.rowCount(kT), 0u);
    for (std::int64_t i = 0; i < 5; ++i) {
        s.insert(kT, intRow(i));
        EXPECT_EQ(s.rowCount(kT), static_cast<std::size_t>(i + 1));
    }
}

TEST_P(StorageContract, RowCountRemoveDecrementsAndDoubleRemoveKeepsCount) {
    s.createTable(kT, {Type::Integer});
    RID a = s.insert(kT, intRow(1));
    s.insert(kT, intRow(2));
    s.insert(kT, intRow(3));
    s.remove(kT, a);
    EXPECT_EQ(s.rowCount(kT), 2u);
    EXPECT_ANY_THROW(s.remove(kT, a));
    EXPECT_EQ(s.rowCount(kT), 2u);
}

TEST_P(StorageContract, RowCountUnchangedByUpdateEvenWhenRowGrows) {
    s.createTable(kT, {Type::Integer, Type::Text});
    RID a = s.insert(kT, Row{makeInt(1), makeText("x")});
    s.insert(kT, Row{makeInt(2), makeText("y")});
    // 3500 B: ispod granice zapisa PersistentStorage-a (4074 B), vidi
    // LargeRowIsTheOnlyKnownDivergence.
    s.update(kT, a, Row{makeInt(1), makeText(std::string(3500, 'z'))});
    EXPECT_EQ(s.rowCount(kT), 2u);
    EXPECT_EQ(s.get(kT, a)[1], makeText(std::string(3500, 'z')));
    s.update(kT, a, Row{makeInt(1), makeText("")});
    EXPECT_EQ(s.rowCount(kT), 2u);
    EXPECT_EQ(drain(s, kT).size(), 2u);
}

// NALAZ 11c.6 (dokumentirano ograničenje, ARHITEKTURA.md: nema overflow stranica): jedina poznata
// razlika u ponašanju dvaju storagea. Zapis veći od 4074 B InMemoryStorage prima, a
// PersistentStorage odbija s ErrorKind::Unsupported. Odbijeni insert/update ne mijenja ništa.
TEST_P(StorageContract, LargeRowIsTheOnlyKnownDivergence) {
    s.createTable(kT, {Type::Integer, Type::Text});
    RID a = s.insert(kT, Row{makeInt(1), makeText("x")});
    const std::string big(5000, 'z');
    if (GetParam() == StorageKind::Memory) {
        s.update(kT, a, Row{makeInt(1), makeText(big)});
        EXPECT_EQ(s.get(kT, a)[1], makeText(big));
        EXPECT_NO_THROW(s.insert(kT, Row{makeInt(2), makeText(big)}));
        EXPECT_EQ(s.rowCount(kT), 2u);
    } else {
        try {
            s.update(kT, a, Row{makeInt(1), makeText(big)});
            FAIL() << "ocekivan Unsupported";
        } catch (const LusqlError& e) {
            EXPECT_EQ(e.kind(), ErrorKind::Unsupported);
            EXPECT_EQ(std::string(e.what()),
                      "unsupported: row too large: 5015 bytes, page limit is 4074 bytes");
        }
        EXPECT_THROW(s.insert(kT, Row{makeInt(2), makeText(big)}), LusqlError);
        EXPECT_EQ(s.get(kT, a), (Row{makeInt(1), makeText("x")}));
        EXPECT_EQ(s.rowCount(kT), 1u);
    }
}

TEST_P(StorageContract, RowCountUnchangedByAddColumnAndShortRows) {
    s.createTable(kT, {Type::Integer});
    insertN(kT, 2);
    s.addColumn(kT, Type::Text);
    EXPECT_EQ(s.rowCount(kT), 2u);
    s.insert(kT, Row{makeInt(3), makeText("a")});
    EXPECT_EQ(s.rowCount(kT), 3u);
    EXPECT_EQ(drain(s, kT).size(), 3u);
}

TEST_P(StorageContract, RowCountUnknownIdsThrowExactMessage) {
    s.createTable(kT, {Type::Integer});
    auto expectIt = [&](TableId id) {
        EXPECT_EQ(errText([&] { s.rowCount(id); }),
                  "internal error: storage: unknown table id " + std::to_string(id));
    };
    expectIt(99);
    expectIt(0); // kInvalidTableId
    s.dropTable(kT);
    expectIt(kT);
}

TEST_P(StorageContract, RowCountFailedInsertDoesNotChangeCount) {
    s.createTable(kT, {Type::Integer, Type::Text});
    s.insert(kT, Row{makeInt(1), makeText("a")});
    EXPECT_ANY_THROW(s.insert(kT, Row{makeInt(2)}));
    EXPECT_ANY_THROW(s.insert(kT, Row{makeText("x"), makeText("y")}));
    EXPECT_ANY_THROW(s.insert(kT, Row{makeInt(1), makeText("a"), kNull}));
    EXPECT_EQ(s.rowCount(kT), 1u);
    EXPECT_EQ(drain(s, kT).size(), 1u);
}

TEST_P(StorageContract, RowCountCreateIndexOverDeletedRowsKeepsCount) {
    s.createTable(kT, {Type::Integer});
    Rids rids = insertN(kT, 6);
    s.remove(kT, rids[1]);
    s.remove(kT, rids[4]);
    ASSERT_EQ(s.rowCount(kT), 4u);
    s.createIndex(kT, "i1", 0, IndexKind::Hash);
    EXPECT_EQ(s.rowCount(kT), 4u);
    s.createIndex(kT, "i2", 0, IndexKind::BTree);
    EXPECT_EQ(s.rowCount(kT), 4u);
    EXPECT_EQ(drain(s, kT).size(), 4u);
}

TEST_P(StorageContract, RowCountEqualsScanSizeOnDeterministicRandomWorkload) {
    s.createTable(kT, {Type::Integer, Type::Text});
    s.createIndex(kT, "i1", 0, IndexKind::Hash);
    std::mt19937 rng{42};
    Rids live;
    for (int step = 0; step < 600; ++step) {
        const unsigned op = rng() % 3;
        const auto k = static_cast<std::int64_t>(rng() % 20);
        if (op == 0 || live.empty()) {
            live.push_back(s.insert(kT, Row{makeInt(k), makeText(std::string(rng() % 300, 'q'))}));
        } else if (op == 1) {
            const std::size_t j = rng() % live.size();
            s.update(kT, live[j], Row{makeInt(k), makeText(std::string(rng() % 3000, 'u'))});
        } else {
            const std::size_t j = rng() % live.size();
            s.remove(kT, live[j]);
            live.erase(live.begin() + static_cast<std::ptrdiff_t>(j));
        }
        if (step % 25 == 0)
            endStatement();
        ASSERT_EQ(s.rowCount(kT), live.size()) << "korak " << step;
        ASSERT_EQ(drain(s, kT).size(), s.rowCount(kT)) << "korak " << step;
    }
}

// ---------------- indeksi (storage_index_test.cpp) ----------------

class StorageIndexContract : public StorageContract {
  protected:
    void mk(std::vector<Type> t = {Type::Integer, Type::Text}) { s.createTable(kT, std::move(t)); }
    RID ins(Value a, Value b = kNull) { return s.insert(kT, Row{std::move(a), std::move(b)}); }
    Rids look(const std::string& n, const Value& k) { return s.index(kT, n).lookup(k); }
    std::size_t cnt(const std::string& n) { return s.index(kT, n).entryCount(); }
};

INSTANTIATE_TEST_SUITE_P(Storages, StorageIndexContract,
                         ::testing::Values(StorageKind::Memory, StorageKind::Persistent),
                         StorageKindName{});

TEST_P(StorageIndexContract, CreateOnEmptyThenInsertVisible) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    EXPECT_EQ(cnt("ix"), 0u);
    const RID r = ins(makeInt(5));
    EXPECT_EQ(look("ix", makeInt(5)), Rids{r});
}

TEST_P(StorageIndexContract, CreateOnPopulatedSkipsTombstones) {
    mk();
    const RID a = ins(makeInt(1));
    const RID b = ins(makeInt(1));
    const RID c = ins(makeInt(2));
    ins(kNull);
    s.remove(kT, b);
    s.createIndex(kT, "ix", 0, IndexKind::BTree);
    EXPECT_EQ(look("ix", makeInt(1)), Rids{a});
    EXPECT_EQ(look("ix", makeInt(2)), Rids{c});
    EXPECT_EQ(cnt("ix"), 2u);
}

TEST_P(StorageIndexContract, CreateOnAddedColumnShortRowsNotIndexed) {
    mk({Type::Integer});
    const RID r0 = s.insert(kT, Row{makeInt(1)});
    s.addColumn(kT, Type::Integer);
    const RID r1 = s.insert(kT, Row{makeInt(2), makeInt(7)});
    s.createIndex(kT, "ix", 1, IndexKind::Hash);
    EXPECT_EQ(cnt("ix"), 1u);
    EXPECT_EQ(look("ix", makeInt(7)), Rids{r1});
    s.update(kT, r0, Row{makeInt(1), makeInt(7)});
    EXPECT_EQ(cnt("ix"), 2u);
    EXPECT_EQ(look("ix", makeInt(7)), (Rids{r0, r1}));
}

TEST_P(StorageIndexContract, UpdateKeyChangeKeepsRid) {
    mk();
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 0, IndexKind::BTree);
    const RID r = ins(makeInt(1));
    s.update(kT, r, Row{makeInt(2), kNull});
    for (const char* n : {"h", "b"}) {
        EXPECT_TRUE(look(n, makeInt(1)).empty()) << n;
        EXPECT_EQ(look(n, makeInt(2)), Rids{r}) << n;
        EXPECT_EQ(cnt(n), 1u) << n;
    }
    EXPECT_EQ(s.get(kT, r)[0], makeInt(2));
}

TEST_P(StorageIndexContract, UpdateSameKeyEntryCountUnchanged) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    const RID r = ins(makeInt(1), makeText("a"));
    s.update(kT, r, Row{makeInt(1), makeText("b")});
    EXPECT_EQ(cnt("ix"), 1u);
    EXPECT_EQ(look("ix", makeInt(1)), Rids{r});
}

TEST_P(StorageIndexContract, UpdateNegativeZeroIsSameKey) {
    mk({Type::Double});
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 0, IndexKind::BTree);
    const RID r = s.insert(kT, Row{makeDouble(0.0)});
    s.update(kT, r, Row{makeDouble(-0.0)});
    for (const char* n : {"h", "b"}) {
        EXPECT_EQ(cnt(n), 1u) << n;
        EXPECT_EQ(look(n, makeDouble(0.0)), Rids{r}) << n;
        EXPECT_EQ(look(n, makeDouble(-0.0)), Rids{r}) << n;
    }
}

TEST_P(StorageIndexContract, UpdateToNullAndFromNull) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::BTree);
    const RID r = ins(makeInt(3));
    s.update(kT, r, Row{kNull, kNull});
    EXPECT_EQ(cnt("ix"), 0u);
    EXPECT_TRUE(look("ix", makeInt(3)).empty());
    s.update(kT, r, Row{makeInt(4), kNull});
    EXPECT_EQ(cnt("ix"), 1u);
    EXPECT_EQ(look("ix", makeInt(4)), Rids{r});
}

TEST_P(StorageIndexContract, UpdateToNaNRemovesFromIndex) {
    mk({Type::Double});
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    const RID r = s.insert(kT, Row{makeDouble(1.0)});
    s.update(kT, r, Row{makeDouble(std::numeric_limits<double>::quiet_NaN())});
    EXPECT_EQ(cnt("ix"), 0u);
    s.update(kT, r, Row{makeDouble(2.0)});
    EXPECT_EQ(look("ix", makeDouble(2.0)), Rids{r});
}

TEST_P(StorageIndexContract, RemoveRemovesFromAllIndexes) {
    mk();
    s.createIndex(kT, "i0h", 0, IndexKind::Hash);
    s.createIndex(kT, "i0b", 0, IndexKind::BTree);
    s.createIndex(kT, "i1", 1, IndexKind::Hash);
    const RID a = ins(makeInt(1), makeText("x"));
    const RID b = ins(makeInt(1), makeText("x"));
    s.remove(kT, a);
    EXPECT_EQ(look("i0h", makeInt(1)), Rids{b});
    EXPECT_EQ(look("i0b", makeInt(1)), Rids{b});
    EXPECT_EQ(look("i1", makeText("x")), Rids{b});
    s.remove(kT, b);
    EXPECT_EQ(cnt("i0h"), 0u);
    EXPECT_EQ(cnt("i0b"), 0u);
    EXPECT_EQ(cnt("i1"), 0u);
}

TEST_P(StorageIndexContract, FailedOperationsDoNotMoveIndexes) {
    mk();
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 1, IndexKind::BTree);
    const RID r = ins(makeInt(1), makeText("a"));
    const RID dead = ins(makeInt(2), makeText("b"));
    s.remove(kT, dead);
    auto check = [&] {
        EXPECT_EQ(cnt("h"), 1u);
        EXPECT_EQ(cnt("b"), 1u);
        EXPECT_EQ(look("h", makeInt(1)), Rids{r});
        EXPECT_TRUE(look("h", makeInt(2)).empty());
        EXPECT_EQ(look("b", makeText("a")), Rids{r});
        EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), makeText("a")}));
    };
    EXPECT_THROW(s.insert(kT, Row{makeInt(9)}), InternalError);
    check();
    EXPECT_THROW(s.insert(kT, Row{makeInt(9), makeInt(9)}), InternalError);
    check();
    EXPECT_THROW(s.insert(kT, Row{makeText("q"), makeText("z")}), InternalError);
    check();
    EXPECT_THROW(s.update(kT, r, Row{makeInt(9)}), InternalError);
    check();
    // Prvi stupac ispravan (promijenio bi indeks h), drugi kriv tip.
    EXPECT_THROW(s.update(kT, r, Row{makeInt(9), makeInt(9)}), InternalError);
    check();
    EXPECT_THROW(s.update(kT, dead, Row{makeInt(5), makeText("c")}), InternalError);
    check();
    EXPECT_THROW(s.remove(kT, dead), InternalError);
    check();
    EXPECT_THROW(s.remove(kT, pastPage(dead)), InternalError);
    check();
    // Neuspjeli insert ne smije potrošiti RID-ove ni ostaviti trag u scanu.
    EXPECT_EQ(drain(s, kT).size(), 1u);
}

TEST_P(StorageIndexContract, ErrorMessages) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    EXPECT_EQ(errText([&] { s.createIndex(kT, "ix", 1, IndexKind::BTree); }),
              "internal error: storage: index ix already exists in table 1");
    EXPECT_EQ(errText([&] { s.createIndex(kT, "n", 2, IndexKind::Hash); }),
              "internal error: storage: column 2 out of range in table 1");
    EXPECT_EQ(errText([&] { s.dropIndex(kT, "nope"); }),
              "internal error: storage: unknown index nope in table 1");
    EXPECT_EQ(errText([&] { (void)s.index(kT, "nope"); }),
              "internal error: storage: unknown index nope in table 1");
    EXPECT_EQ(errText([&] { s.createIndex(9, "ix", 0, IndexKind::Hash); }),
              "internal error: storage: unknown table id 9");
    EXPECT_EQ(errText([&] { s.dropIndex(9, "ix"); }),
              "internal error: storage: unknown table id 9");
    EXPECT_EQ(errText([&] { (void)s.index(9, "ix"); }),
              "internal error: storage: unknown table id 9");
    // Neuspjeli createIndex ne ostavlja trag.
    EXPECT_EQ(errText([&] { s.createIndex(kT, "n", 2, IndexKind::Hash); }),
              "internal error: storage: column 2 out of range in table 1");
    EXPECT_THROW((void)s.index(kT, "n"), InternalError);
}

TEST_P(StorageIndexContract, DuplicateNameFailureLeavesOriginalIntact) {
    mk();
    const RID r = ins(makeInt(1));
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    EXPECT_THROW(s.createIndex(kT, "ix", 0, IndexKind::BTree), InternalError);
    EXPECT_FALSE(s.index(kT, "ix").supportsRange());
    EXPECT_EQ(look("ix", makeInt(1)), Rids{r});
}

TEST_P(StorageIndexContract, NamesAreCaseSensitiveByteWise) {
    mk();
    const RID r = ins(makeInt(1));
    s.createIndex(kT, "Ix", 0, IndexKind::Hash);
    s.createIndex(kT, "ix", 0, IndexKind::BTree);
    EXPECT_FALSE(s.index(kT, "Ix").supportsRange());
    EXPECT_TRUE(s.index(kT, "ix").supportsRange());
    s.dropIndex(kT, "Ix");
    EXPECT_EQ(look("ix", makeInt(1)), Rids{r});
    EXPECT_THROW((void)s.index(kT, "Ix"), InternalError);
}

TEST_P(StorageIndexContract, DropThenRecreateSameName) {
    mk();
    const RID r = ins(makeInt(1), makeText("a"));
    s.createIndex(kT, "a", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 1, IndexKind::Hash);
    s.createIndex(kT, "c", 0, IndexKind::BTree);
    s.dropIndex(kT, "b");
    s.createIndex(kT, "b", 1, IndexKind::BTree);
    EXPECT_TRUE(s.index(kT, "b").supportsRange());
    EXPECT_EQ(look("b", makeText("a")), Rids{r});
    const RID r2 = ins(makeInt(1), makeText("a"));
    EXPECT_EQ(look("a", makeInt(1)), (Rids{r, r2}));
    EXPECT_EQ(look("c", makeInt(1)), (Rids{r, r2}));
    EXPECT_EQ(look("b", makeText("a")), (Rids{r, r2}));
    s.dropIndex(kT, "a");
    EXPECT_THROW(s.dropIndex(kT, "a"), InternalError);
    s.remove(kT, r);
    EXPECT_EQ(look("c", makeInt(1)), Rids{r2});
}

TEST_P(StorageIndexContract, DropTableThenRecreateForgetsIndexes) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    s.dropTable(kT);
    mk();
    EXPECT_EQ(errText([&] { (void)s.index(kT, "ix"); }),
              "internal error: storage: unknown index ix in table 1");
    s.createIndex(kT, "ix", 0, IndexKind::Hash); // ime je opet slobodno
}

TEST_P(StorageIndexContract, AddColumnDoesNotTouchIndexes) {
    mk();
    const RID r = ins(makeInt(1), makeText("a"));
    s.createIndex(kT, "ix", 0, IndexKind::BTree);
    s.addColumn(kT, Type::Boolean);
    EXPECT_EQ(cnt("ix"), 1u);
    EXPECT_EQ(look("ix", makeInt(1)), Rids{r});
    const RID r2 = s.insert(kT, Row{makeInt(1), kNull, makeBool(true)});
    EXPECT_EQ(look("ix", makeInt(1)), (Rids{r, r2}));
}

TEST_P(StorageIndexContract, SupportsRangeByKind) {
    mk();
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 0, IndexKind::BTree);
    EXPECT_FALSE(s.index(kT, "h").supportsRange());
    EXPECT_TRUE(s.index(kT, "b").supportsRange());
    EXPECT_EQ(s.index(kT, "h").keyType(), Type::Integer);
}

TEST_P(StorageIndexContract, KeyTypeFollowsColumnType) {
    mk();
    s.createIndex(kT, "t", 1, IndexKind::Hash);
    EXPECT_EQ(s.index(kT, "t").keyType(), Type::Text);
}

// Indeks i puni scan moraju vratiti iste retke nakon SVAKE mutacije (insert, update koji mijenja
// ključ i veličinu, remove, createIndex nad postojećim podacima).
TEST_P(StorageIndexContract, LookupEqualsScanAfterEveryMutation) {
    mk();
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 0, IndexKind::BTree);
    auto expectSame = [&](const char* when) {
        auto items = drain(s, kT);
        for (std::int64_t k = -1; k < 6; ++k) {
            Rids viaScan;
            for (const auto& [rid, row] : items)
                if (!isNull(row[0]) && row[0] == makeInt(k))
                    viaScan.push_back(rid);
            EXPECT_EQ(look("h", makeInt(k)), viaScan) << when << " hash k=" << k;
            EXPECT_EQ(look("b", makeInt(k)), viaScan) << when << " btree k=" << k;
            std::size_t geK = 0;
            for (const auto& [rid, row] : items)
                if (!isNull(row[0]) && std::get<std::int64_t>(row[0]) >= k)
                    ++geK;
            EXPECT_EQ(s.index(kT, "b").range(makeInt(k), std::nullopt, true, false).size(), geK)
                << when << " range k=" << k;
        }
    };
    Rids rids;
    for (std::int64_t i = 0; i < 30; ++i)
        rids.push_back(ins(i % 7 == 0 ? Value{kNull} : makeInt(i % 5), makeText("v")));
    expectSame("insert");
    for (std::size_t i = 0; i < rids.size(); i += 4)
        s.update(kT, rids[i],
                 Row{makeInt(static_cast<std::int64_t>(i) % 4), makeText(std::string(2500, 'g'))});
    expectSame("update-grow");
    for (std::size_t i = 1; i < rids.size(); i += 5)
        s.remove(kT, rids[i]);
    expectSame("remove");
    for (std::size_t i = 2; i < rids.size(); i += 6) {
        // tko je još živ? update samo žive
        try {
            s.update(kT, rids[i], Row{kNull, makeText("n")});
        } catch (const InternalError&) {
        }
    }
    expectSame("update-null");
    s.createIndex(kT, "late", 0, IndexKind::Hash);
    for (std::int64_t k = 0; k < 5; ++k) {
        Rids viaScan;
        for (const auto& [rid, row] : drain(s, kT))
            if (!isNull(row[0]) && row[0] == makeInt(k))
                viaScan.push_back(rid);
        EXPECT_EQ(look("late", makeInt(k)), viaScan) << "late k=" << k;
    }
}

} // namespace
} // namespace lusql

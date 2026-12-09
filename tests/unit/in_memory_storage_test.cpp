// Testovi InMemoryStorage (koraci 4.2-4.5) preko javnog sucelja StorageEngine.
#include "storage/in_memory_storage.h"

#include "lusql/error.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace lusql {
namespace {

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

// Provjera tipa iznimke (InternalError) i poruke.
template <typename F> void expectInternal(F&& f, const std::string& msgPart) {
    try {
        f();
        FAIL() << "ocekivana iznimka: " << msgPart;
    } catch (const InternalError& e) {
        const std::string what = e.what();
        EXPECT_NE(what.find("storage: "), std::string::npos) << what;
        EXPECT_NE(what.find(msgPart), std::string::npos) << what;
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
    } catch (...) {
        FAIL() << "kriv tip iznimke za: " << msgPart;
    }
}

std::vector<ScanItem> drain(StorageEngine& s, TableId id) {
    std::vector<ScanItem> out;
    auto it = s.scan(id);
    while (auto item = it->next())
        out.push_back(*item);
    return out;
}

class InMemoryStorageTest : public ::testing::Test {
  protected:
    InMemoryStorage s;
};

// ---------------- 4.2 ----------------

TEST_F(InMemoryStorageTest, InsertGetRoundTrip) {
    s.createTable(kT, kAllTypes);
    RID a = s.insert(kT, allRow(7));
    RID b = s.insert(kT, Row{kNull, kNull, kNull, kNull});
    EXPECT_EQ(s.get(kT, a), allRow(7));
    EXPECT_EQ(s.get(kT, b), (Row{kNull, kNull, kNull, kNull}));
}

TEST_F(InMemoryStorageTest, InsertReturnsSequentialRids) {
    s.createTable(kT, {Type::Integer});
    for (std::uint16_t i = 0; i < 5; ++i) {
        EXPECT_EQ(s.insert(kT, intRow(i)), (RID{0, i}));
    }
}

TEST_F(InMemoryStorageTest, GetReturnsIndependentCopy) {
    s.createTable(kT, kAllTypes);
    RID r = s.insert(kT, allRow(1));
    Row copy = s.get(kT, r);
    copy[0] = makeInt(999);
    copy[1] = makeText("izmijenjeno");
    EXPECT_EQ(s.get(kT, r), allRow(1));
}

TEST_F(InMemoryStorageTest, UpdateReplacesRowKeepsRid) {
    s.createTable(kT, kAllTypes);
    s.insert(kT, allRow(1));
    RID r = s.insert(kT, allRow(2));
    s.update(kT, r, allRow(20));
    EXPECT_EQ(s.get(kT, r), allRow(20));
    EXPECT_EQ(s.get(kT, RID{0, 0}), allRow(1));
    EXPECT_EQ(drain(s, kT).size(), 2u);
}

TEST_F(InMemoryStorageTest, TablesAreIndependent) {
    s.createTable(kT, {Type::Integer});
    s.createTable(kU, {Type::Text});
    RID a = s.insert(kT, intRow(1));
    RID b = s.insert(kU, Row{makeText("x")});
    EXPECT_EQ(a, b);
    EXPECT_EQ(s.get(kT, a), intRow(1));
    EXPECT_EQ(s.get(kU, b), Row{makeText("x")});
    s.remove(kT, a);
    EXPECT_EQ(s.get(kU, b), Row{makeText("x")});
    EXPECT_TRUE(drain(s, kT).empty());
    EXPECT_EQ(drain(s, kU).size(), 1u);
}

TEST_F(InMemoryStorageTest, WorksThroughBaseInterface) {
    std::unique_ptr<StorageEngine> p = std::make_unique<InMemoryStorage>();
    p->createTable(kT, {Type::Integer});
    RID r = p->insert(kT, intRow(5));
    p->update(kT, r, intRow(6));
    EXPECT_EQ(p->get(kT, r), intRow(6));
    EXPECT_EQ(drain(*p, kT).size(), 1u);
    p->remove(kT, r);
    EXPECT_TRUE(drain(*p, kT).empty());
}

TEST_F(InMemoryStorageTest, DropTableRemovesData) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    EXPECT_TRUE(s.hasTable(kT));
    s.dropTable(kT);
    EXPECT_FALSE(s.hasTable(kT));
    expectInternal([&] { s.get(kT, r); }, "unknown table id 1");
    expectInternal([&] { s.scan(kT); }, "unknown table id 1");
    // ponovno stvorena tablica je prazna
    s.createTable(kT, {Type::Integer});
    EXPECT_TRUE(drain(s, kT).empty());
}

TEST_F(InMemoryStorageTest, HasTable) {
    EXPECT_FALSE(s.hasTable(kT));
    s.createTable(kT, {Type::Integer});
    EXPECT_TRUE(s.hasTable(kT));
    EXPECT_FALSE(s.hasTable(kU));
}

// ---------------- 4.3 ----------------

TEST_F(InMemoryStorageTest, RemoveThenGetThrows) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.remove(kT, r);
    expectInternal([&] { s.get(kT, r); }, "rid (0,0) is deleted in table 1");
}

TEST_F(InMemoryStorageTest, RemoveTwiceThrows) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.remove(kT, r);
    expectInternal([&] { s.remove(kT, r); }, "rid (0,0) is deleted in table 1");
}

TEST_F(InMemoryStorageTest, UpdateDeletedThrows) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.remove(kT, r);
    expectInternal([&] { s.update(kT, r, intRow(2)); }, "rid (0,0) is deleted in table 1");
    EXPECT_TRUE(drain(s, kT).empty());
}

TEST_F(InMemoryStorageTest, RidStableAfterMiddleDelete) {
    s.createTable(kT, {Type::Integer});
    std::vector<RID> rids;
    for (int i = 0; i < 5; ++i)
        rids.push_back(s.insert(kT, intRow(i)));
    s.remove(kT, rids[2]);
    for (int i : {0, 1, 3, 4}) {
        EXPECT_EQ(s.get(kT, rids[i]), intRow(i));
    }
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 4u);
    int k = 0;
    for (int i : {0, 1, 3, 4}) {
        EXPECT_EQ(items[k].first, rids[i]);
        EXPECT_EQ(items[k].second, intRow(i));
        ++k;
    }
}

TEST_F(InMemoryStorageTest, NoSlotReuseAfterDelete) {
    s.createTable(kT, {Type::Integer});
    RID a = s.insert(kT, intRow(0));
    RID b = s.insert(kT, intRow(1));
    s.remove(kT, a);
    s.remove(kT, b);
    RID c = s.insert(kT, intRow(2));
    EXPECT_EQ(c, (RID{0, 2}));
    expectInternal([&] { s.get(kT, a); }, "is deleted");
}

TEST_F(InMemoryStorageTest, ScanSkipsTombstones) {
    s.createTable(kT, {Type::Integer});
    std::vector<RID> r;
    for (int i = 0; i < 5; ++i)
        r.push_back(s.insert(kT, intRow(i)));
    s.remove(kT, r[0]);
    s.remove(kT, r[2]);
    s.remove(kT, r[4]);
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0].first, r[1]);
    EXPECT_EQ(items[1].first, r[3]);
}

TEST_F(InMemoryStorageTest, ScanAllDeletedIsEmpty) {
    s.createTable(kT, {Type::Integer});
    for (int i = 0; i < 3; ++i)
        s.insert(kT, intRow(i));
    for (std::uint16_t i = 0; i < 3; ++i)
        s.remove(kT, RID{0, i});
    EXPECT_TRUE(drain(s, kT).empty());
}

// ---------------- 4.4 ----------------

TEST_F(InMemoryStorageTest, AddColumnOldRowsReadAsNull) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.addColumn(kT, Type::Text);
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), kNull}));
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0].second, (Row{makeInt(1), kNull}));
}

TEST_F(InMemoryStorageTest, AddColumnTwicePadsTwoNulls) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.addColumn(kT, Type::Text);
    s.addColumn(kT, Type::Boolean);
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), kNull, kNull}));
    EXPECT_EQ(drain(s, kT)[0].second, (Row{makeInt(1), kNull, kNull}));
}

TEST_F(InMemoryStorageTest, InsertAfterAddColumnRequiresFullWidth) {
    s.createTable(kT, {Type::Integer});
    s.addColumn(kT, Type::Text);
    expectInternal([&] { s.insert(kT, intRow(1)); }, "row has 1 values, table 1 has 2 columns");
    EXPECT_TRUE(drain(s, kT).empty());
}

TEST_F(InMemoryStorageTest, UpdateShortRowRequiresFullWidth) {
    s.createTable(kT, {Type::Integer});
    RID r = s.insert(kT, intRow(1));
    s.addColumn(kT, Type::Text);
    expectInternal([&] { s.update(kT, r, intRow(2)); }, "row has 1 values, table 1 has 2 columns");
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), kNull}));
    s.update(kT, r, Row{makeInt(2), makeText("a")});
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(2), makeText("a")}));
}

TEST_F(InMemoryStorageTest, NewRowsAfterAddColumnRoundTrip) {
    s.createTable(kT, {Type::Integer});
    RID old = s.insert(kT, intRow(1));
    s.addColumn(kT, Type::Text);
    RID fresh = s.insert(kT, Row{makeInt(2), makeText("n")});
    EXPECT_EQ(s.get(kT, fresh), (Row{makeInt(2), makeText("n")}));
    EXPECT_EQ(s.get(kT, old), (Row{makeInt(1), kNull}));
}

// ---------------- 4.5 ----------------

TEST_F(InMemoryStorageTest, ScanEmptyTableReturnsNullopt) {
    s.createTable(kT, {Type::Integer});
    auto it = s.scan(kT);
    EXPECT_FALSE(it->next().has_value());
}

TEST_F(InMemoryStorageTest, ScanInInsertOrder) {
    s.createTable(kT, {Type::Integer});
    for (int i = 0; i < 10; ++i)
        s.insert(kT, intRow(i * 3));
    auto items = drain(s, kT);
    ASSERT_EQ(items.size(), 10u);
    for (int i = 0; i < 10; ++i) {
        EXPECT_EQ(items[i].first, (RID{0, static_cast<std::uint16_t>(i)}));
        EXPECT_EQ(items[i].second, intRow(i * 3));
    }
}

TEST_F(InMemoryStorageTest, ScanAfterEndStaysNullopt) {
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    auto it = s.scan(kT);
    EXPECT_TRUE(it->next().has_value());
    EXPECT_FALSE(it->next().has_value());
    EXPECT_FALSE(it->next().has_value());
    // cak i nakon inserta (done_ je trajan) i nakon dropa ne baca
    s.insert(kT, intRow(2));
    EXPECT_FALSE(it->next().has_value());
    s.dropTable(kT);
    EXPECT_FALSE(it->next().has_value());
}

// Svojstvo InMemory izvedbe (iterator cita zive slotove), nije normativno za PersistentStorage.
TEST_F(InMemoryStorageTest, ScanReadsLiveSlots) {
    s.createTable(kT, {Type::Integer});
    RID a = s.insert(kT, intRow(1));
    RID b = s.insert(kT, intRow(2));
    s.insert(kT, intRow(3));
    auto it = s.scan(kT);
    ASSERT_TRUE(it->next().has_value());
    s.update(kT, b, intRow(20));
    auto second = it->next();
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->second, intRow(20));
    (void)a;
    s.insert(kT, intRow(4));
    EXPECT_EQ(it->next()->second, intRow(3));
    EXPECT_EQ(it->next()->second, intRow(4));
    EXPECT_FALSE(it->next().has_value());
}

TEST_F(InMemoryStorageTest, InsertDuringScanNoDangling) {
    s.createTable(kT, {Type::Text});
    s.insert(kT, Row{makeText("prvi duzi string koji izlazi iz SSO granice za sigurnost")});
    s.insert(kT, Row{makeText("drugi duzi string koji izlazi iz SSO granice za sigurnost")});
    auto it = s.scan(kT);
    auto first = it->next();
    ASSERT_TRUE(first.has_value());
    for (int i = 0; i < 1000; ++i)
        s.insert(kT, Row{makeText("novi " + std::to_string(i))});
    std::size_t n = 1;
    while (it->next())
        ++n;
    EXPECT_EQ(n, 1002u);
}

TEST_F(InMemoryStorageTest, DropDuringScanThrows) {
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    s.insert(kT, intRow(2));
    auto it = s.scan(kT);
    ASSERT_TRUE(it->next().has_value());
    s.dropTable(kT);
    expectInternal([&] { it->next(); }, "table 1 dropped during scan");
}

TEST_F(InMemoryStorageTest, DropAndRecreateDuringScanThrows) {
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    s.insert(kT, intRow(2));
    auto it = s.scan(kT);
    ASSERT_TRUE(it->next().has_value());
    s.dropTable(kT);
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(10));
    s.insert(kT, intRow(11));
    expectInternal([&] { it->next(); }, "table 1 dropped during scan");
}

TEST_F(InMemoryStorageTest, TwoConcurrentScansIndependent) {
    s.createTable(kT, {Type::Integer});
    for (int i = 0; i < 4; ++i)
        s.insert(kT, intRow(i));
    auto a = s.scan(kT);
    auto b = s.scan(kT);
    EXPECT_EQ(a->next()->second, intRow(0));
    EXPECT_EQ(a->next()->second, intRow(1));
    EXPECT_EQ(b->next()->second, intRow(0));
    EXPECT_EQ(a->next()->second, intRow(2));
    EXPECT_EQ(b->next()->second, intRow(1));
}

// ---------------- greske / jaka garancija ----------------

TEST_F(InMemoryStorageTest, UnknownTableThrowsForEveryOp) {
    const std::string m = "unknown table id 9";
    expectInternal([&] { s.dropTable(9); }, m);
    expectInternal([&] { s.addColumn(9, Type::Integer); }, m);
    expectInternal([&] { s.insert(9, intRow(1)); }, m);
    expectInternal([&] { s.get(9, RID{0, 0}); }, m);
    expectInternal([&] { s.update(9, RID{0, 0}, intRow(1)); }, m);
    expectInternal([&] { s.remove(9, RID{0, 0}); }, m);
    expectInternal([&] { s.scan(9); }, m);
}

TEST_F(InMemoryStorageTest, CreateTableDuplicateIdThrows) {
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    expectInternal([&] { s.createTable(kT, {Type::Text}); }, "table id 1 already exists");
    // postojeca tablica netaknuta
    EXPECT_EQ(drain(s, kT).size(), 1u);
    expectInternal([&] { s.insert(kT, Row{makeText("x")}); }, "type mismatch at column 0");
}

TEST_F(InMemoryStorageTest, CreateTableInvalidIdThrows) {
    expectInternal([&] { s.createTable(kInvalidTableId, {Type::Integer}); }, "invalid table id 0");
    EXPECT_FALSE(s.hasTable(kInvalidTableId));
}

TEST_F(InMemoryStorageTest, CreateTableNoColumnsThrows) {
    expectInternal([&] { s.createTable(kT, {}); }, "table 1 has no columns");
    EXPECT_FALSE(s.hasTable(kT));
}

TEST_F(InMemoryStorageTest, RidOutOfRangeThrows) {
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    expectInternal([&] { s.get(kT, RID{0, 1}); }, "rid (0,1) out of range in table 1");
    expectInternal([&] { s.get(kT, RID{1, 0}); }, "rid (1,0) out of range in table 1");
    expectInternal([&] { s.update(kT, RID{0, 5}, intRow(1)); }, "rid (0,5) out of range");
    expectInternal([&] { s.remove(kT, RID{3, 0}); }, "rid (3,0) out of range");
    expectInternal([&] { s.get(kT, RID{0xFFFFFFFFu, 0xFFFF}); }, "out of range");
    EXPECT_EQ(s.get(kT, RID{0, 0}), intRow(1));
}

TEST_F(InMemoryStorageTest, InsertWrongWidthThrows) {
    s.createTable(kT, {Type::Integer, Type::Text});
    expectInternal([&] { s.insert(kT, intRow(1)); }, "row has 1 values, table 1 has 2 columns");
    expectInternal([&] { s.insert(kT, Row{makeInt(1), makeText("a"), makeInt(3)}); },
                   "row has 3 values, table 1 has 2 columns");
    expectInternal([&] { s.insert(kT, Row{}); }, "row has 0 values, table 1 has 2 columns");
}

TEST_F(InMemoryStorageTest, InsertTypeMismatchThrows) {
    s.createTable(kT, kAllTypes);
    expectInternal(
        [&] { s.insert(kT, Row{makeText("a"), makeText("b"), makeBool(true), makeDouble(1)}); },
        "type mismatch at column 0");
    expectInternal([&] { s.insert(kT, Row{makeInt(1), makeText("b"), makeInt(1), makeDouble(1)}); },
                   "type mismatch at column 2");
    // INTEGER u DOUBLE stupcu je mismatch
    expectInternal(
        [&] { s.insert(kT, Row{makeInt(1), makeText("b"), makeBool(true), makeInt(1)}); },
        "type mismatch at column 3");
}

TEST_F(InMemoryStorageTest, NullAllowedInAnyColumn) {
    s.createTable(kT, kAllTypes);
    for (int c = 0; c < 4; ++c) {
        Row r = allRow(1);
        r[c] = kNull;
        RID rid = s.insert(kT, r);
        EXPECT_EQ(s.get(kT, rid), r);
        s.update(kT, rid, allRow(2));
        s.update(kT, rid, r);
        EXPECT_EQ(s.get(kT, rid), r);
    }
}

TEST_F(InMemoryStorageTest, FailedInsertLeavesTableUnchanged) {
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    expectInternal([&] { s.insert(kT, Row{makeText("x")}); }, "type mismatch");
    expectInternal([&] { s.insert(kT, Row{}); }, "row has 0 values");
    EXPECT_EQ(drain(s, kT).size(), 1u);
    EXPECT_EQ(s.insert(kT, intRow(2)), (RID{0, 1}));
}

TEST_F(InMemoryStorageTest, FailedUpdateLeavesRowUnchanged) {
    s.createTable(kT, {Type::Integer, Type::Text});
    RID r = s.insert(kT, Row{makeInt(1), makeText("a")});
    expectInternal([&] { s.update(kT, r, Row{makeInt(2), makeInt(3)}); },
                   "type mismatch at column 1");
    expectInternal([&] { s.update(kT, r, intRow(2)); }, "row has 1 values");
    EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), makeText("a")}));
}

// ---------------- skala ----------------

TEST_F(InMemoryStorageTest, RidCrossesPageBoundary) {
    s.createTable(kT, {Type::Integer});
    std::vector<RID> rids;
    for (std::int64_t i = 0; i < 65537; ++i)
        rids.push_back(s.insert(kT, intRow(i)));
    EXPECT_EQ(rids[65535], (RID{0, 65535}));
    EXPECT_EQ(rids[65536], (RID{1, 0}));
    EXPECT_EQ(s.get(kT, RID{1, 0}), intRow(65536));
    EXPECT_EQ(s.get(kT, RID{0, 65535}), intRow(65535));
    expectInternal([&] { s.get(kT, RID{1, 1}); }, "out of range");
    auto it = s.scan(kT);
    std::size_t n = 0;
    std::optional<RID> prev;
    while (auto item = it->next()) {
        if (prev) {
            EXPECT_LT(*prev, item->first);
        }
        prev = item->first;
        ++n;
    }
    EXPECT_EQ(n, 65537u);
}

TEST_F(InMemoryStorageTest, ManyRowsWithDeletes) {
    s.createTable(kT, {Type::Integer});
    std::vector<RID> rids;
    for (std::int64_t i = 0; i < 20000; ++i)
        rids.push_back(s.insert(kT, intRow(i)));
    for (std::size_t i = 0; i < rids.size(); i += 3)
        s.remove(kT, rids[i]);
    auto items = drain(s, kT);
    std::size_t expected = 0;
    for (std::size_t i = 0; i < rids.size(); ++i) {
        if (i % 3 == 0) {
            expectInternal([&] { s.get(kT, rids[i]); }, "is deleted");
            continue;
        }
        ASSERT_LT(expected, items.size());
        EXPECT_EQ(items[expected].first, rids[i]);
        EXPECT_EQ(items[expected].second, intRow(static_cast<std::int64_t>(i)));
        ++expected;
    }
    EXPECT_EQ(items.size(), expected);
}

// ---------------- rowCount (preduvjet P0 za fazu 9b) ----------------

TEST_F(InMemoryStorageTest, RowCountEmptyThenInserts) {
    s.createTable(kT, {Type::Integer});
    EXPECT_EQ(s.rowCount(kT), 0u);
    for (std::int64_t i = 0; i < 5; ++i) {
        s.insert(kT, intRow(i));
        EXPECT_EQ(s.rowCount(kT), static_cast<std::size_t>(i + 1));
    }
}

TEST_F(InMemoryStorageTest, RowCountRemoveDecrementsAndDoubleRemoveKeepsCount) {
    s.createTable(kT, {Type::Integer});
    RID a = s.insert(kT, intRow(1));
    s.insert(kT, intRow(2));
    s.insert(kT, intRow(3));
    s.remove(kT, a);
    EXPECT_EQ(s.rowCount(kT), 2u);
    EXPECT_ANY_THROW(s.remove(kT, a));
    EXPECT_EQ(s.rowCount(kT), 2u);
}

TEST_F(InMemoryStorageTest, RowCountUnchangedByUpdateEvenWhenRowGrows) {
    s.createTable(kT, {Type::Integer, Type::Text});
    RID a = s.insert(kT, Row{makeInt(1), makeText("x")});
    s.insert(kT, Row{makeInt(2), makeText("y")});
    s.update(kT, a, Row{makeInt(1), makeText(std::string(5000, 'z'))});
    EXPECT_EQ(s.rowCount(kT), 2u);
    EXPECT_EQ(s.get(kT, a)[1], makeText(std::string(5000, 'z')));
    s.update(kT, a, Row{makeInt(1), makeText("")});
    EXPECT_EQ(s.rowCount(kT), 2u);
    EXPECT_EQ(drain(s, kT).size(), 2u);
}

// DDL commit točka (11c.3): InMemoryStorage nema što trajno spremiti, pa je persistCatalog no-op.
TEST_F(InMemoryStorageTest, PersistCatalogIsNoOpAndNeverThrows) {
    const std::vector<std::uint8_t> bytes{1, 2, 3};
    EXPECT_NO_THROW(s.persistCatalog(bytes));
    EXPECT_NO_THROW(s.persistCatalog({}));
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    EXPECT_NO_THROW(s.persistCatalog(bytes)); // i uz podatke
    EXPECT_EQ(s.rowCount(kT), 1u);
    s.rollbackStatement(); // no-op ne mijenja ni rollback
    EXPECT_EQ(s.rowCount(kT), 1u);
}

TEST_F(InMemoryStorageTest, RowCountUnchangedByAddColumnAndShortRows) {
    s.createTable(kT, {Type::Integer});
    s.insert(kT, intRow(1));
    s.insert(kT, intRow(2));
    s.addColumn(kT, Type::Text);
    EXPECT_EQ(s.rowCount(kT), 2u);
    // Novi red pune novu shemu, stari su kraci od sheme.
    s.insert(kT, Row{makeInt(3), makeText("a")});
    EXPECT_EQ(s.rowCount(kT), 3u);
    EXPECT_EQ(drain(s, kT).size(), 3u);
}

TEST_F(InMemoryStorageTest, RowCountUnknownIdsThrowExactMessage) {
    s.createTable(kT, {Type::Integer});
    auto expectMsg = [&](TableId id) {
        try {
            s.rowCount(id);
            FAIL() << "ocekivana iznimka za id " << id;
        } catch (const InternalError& e) {
            EXPECT_EQ(std::string(e.what()),
                      "internal error: storage: unknown table id " + std::to_string(id));
        }
    };
    expectMsg(99);
    expectMsg(0); // kInvalidTableId
    s.dropTable(kT);
    expectMsg(kT);
}

TEST_F(InMemoryStorageTest, RowCountFailedInsertDoesNotChangeCount) {
    s.createTable(kT, {Type::Integer, Type::Text});
    s.insert(kT, Row{makeInt(1), makeText("a")});
    EXPECT_ANY_THROW(s.insert(kT, Row{makeInt(2)}));                       // kriva širina
    EXPECT_ANY_THROW(s.insert(kT, Row{makeText("x"), makeText("y")}));     // kriv tip
    EXPECT_ANY_THROW(s.insert(kT, Row{makeInt(1), makeText("a"), kNull})); // preširok
    EXPECT_EQ(s.rowCount(kT), 1u);
    EXPECT_EQ(drain(s, kT).size(), 1u);
}

TEST_F(InMemoryStorageTest, RowCountCreateIndexOverDeletedRowsKeepsCount) {
    s.createTable(kT, {Type::Integer});
    std::vector<RID> rids;
    for (std::int64_t i = 0; i < 6; ++i)
        rids.push_back(s.insert(kT, intRow(i)));
    s.remove(kT, rids[1]);
    s.remove(kT, rids[4]);
    ASSERT_EQ(s.rowCount(kT), 4u);
    s.createIndex(kT, "i1", 0, IndexKind::Hash);
    EXPECT_EQ(s.rowCount(kT), 4u);
    s.createIndex(kT, "i2", 0, IndexKind::BTree);
    EXPECT_EQ(s.rowCount(kT), 4u);
    EXPECT_EQ(drain(s, kT).size(), 4u);
}

TEST_F(InMemoryStorageTest, RowCountEqualsScanSizeOnDeterministicRandomWorkload) {
    s.createTable(kT, {Type::Integer, Type::Text});
    s.createIndex(kT, "i1", 0, IndexKind::Hash);
    std::mt19937 rng{42};
    std::vector<RID> live;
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
        ASSERT_EQ(s.rowCount(kT), live.size()) << "korak " << step;
        ASSERT_EQ(drain(s, kT).size(), s.rowCount(kT)) << "korak " << step;
    }
}

} // namespace
} // namespace lusql

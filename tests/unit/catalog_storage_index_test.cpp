// Faza 5: veza Catalog (IndexDef) <-> Storage (stvarni indeks) te RID stabilnost uz indekse.
// Bez parsera: Catalog i InMemoryStorage koriste se izravno, kako bi to radio Engine.
#include "catalog/catalog.h"
#include "index/index.h"
#include "lusql/error.h"
#include "storage/in_memory_storage.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace lusql {
namespace {

using Rids = std::vector<RID>;

std::vector<ColumnDef> cols() {
    return {{"id", Type::Integer}, {"name", Type::Text}};
}

std::vector<Type> typesOf(const TableSchema& t) {
    std::vector<Type> v;
    for (const ColumnDef& c : t.columns)
        v.push_back(c.type);
    return v;
}

// Primjenjuje IndexDef iz Cataloga na storage (ono što će raditi Engine).
void applyDef(StorageEngine& s, const TableSchema& t, const IndexDef& d) {
    const auto pos = t.columnIndex(d.column);
    ASSERT_TRUE(pos.has_value());
    s.createIndex(t.id, d.name, *pos, d.kind);
}

std::vector<std::pair<RID, Row>> drain(StorageEngine& s, TableId id) {
    std::vector<std::pair<RID, Row>> out;
    auto it = s.scan(id);
    while (auto x = it->next())
        out.push_back(std::move(*x));
    return out;
}

TEST(CatalogStorageIndex, IndexDefDrivesStorageIndexOnPopulatedTable) {
    Catalog c;
    InMemoryStorage s;
    const TableId id = c.createTable("t", cols());
    s.createTable(id, typesOf(c.getTable("t")));
    const RID a = s.insert(id, Row{makeInt(1), makeText("x")});
    const RID b = s.insert(id, Row{makeInt(2), makeText("x")});
    s.insert(id, Row{kNull, makeText("y")});

    const IndexDef h = c.createIndex("by_name", "T", "NAME", IndexKind::Hash);
    const IndexDef bt = c.createIndex("by_id", "t", "id", IndexKind::BTree);
    ASSERT_EQ(c.getTable("t").indexes, (std::vector<IndexDef>{h, bt}));
    applyDef(s, c.getTable("t"), h);
    applyDef(s, c.getTable("t"), bt);

    EXPECT_EQ(s.index(id, "by_name").lookup(makeText("x")), (Rids{a, b}));
    EXPECT_FALSE(s.index(id, "by_name").supportsRange());
    EXPECT_TRUE(s.index(id, "by_id").supportsRange());
    EXPECT_EQ(s.index(id, "by_id").entryCount(), 2u); // NULL ne ulazi
    EXPECT_EQ(s.index(id, "by_id").range(makeInt(2), std::nullopt, true, false), Rids{b});
}

TEST(CatalogStorageIndex, EveryCatalogDefHasStorageIndexAndKindMatches) {
    Catalog c;
    InMemoryStorage s;
    const TableId id = c.createTable("t", cols());
    s.createTable(id, typesOf(c.getTable("t")));
    c.createIndex("i1", "t", "id", IndexKind::Hash);
    c.createIndex("i2", "t", "id", IndexKind::BTree);
    c.createIndex("i3", "t", "name", IndexKind::Hash);
    const TableSchema& t = c.getTable("t");
    for (const IndexDef& d : t.indexes)
        applyDef(s, t, d);
    for (const IndexDef& d : t.indexes) {
        const Index& ix = s.index(id, d.name);
        EXPECT_EQ(ix.supportsRange(), d.kind == IndexKind::BTree) << d.name;
        EXPECT_EQ(ix.keyType(), t.columns[*t.columnIndex(d.column)].type) << d.name;
    }
}

TEST(CatalogStorageIndex, DropTableRemovesIndexesInCatalogAndStorage) {
    Catalog c;
    InMemoryStorage s;
    const TableId id = c.createTable("t", cols());
    s.createTable(id, typesOf(c.getTable("t")));
    const IndexDef d = c.createIndex("ix", "t", "id", IndexKind::Hash);
    applyDef(s, c.getTable("t"), d);
    s.insert(id, Row{makeInt(1), kNull});

    const TableSchema dropped = c.dropTable("t");
    s.dropTable(id);
    EXPECT_EQ(dropped.indexes, std::vector<IndexDef>{d});
    EXPECT_FALSE(c.hasTable("t"));
    EXPECT_FALSE(s.hasTable(id));
    EXPECT_THROW((void)s.index(id, "ix"), InternalError);

    // Ime indeksa je opet slobodno u Catalogu, a nova tablica nema stare indekse.
    const TableId id2 = c.createTable("t", cols());
    EXPECT_NE(id2, id);
    EXPECT_TRUE(c.getTable("t").indexes.empty());
    s.createTable(id2, typesOf(c.getTable("t")));
    EXPECT_THROW((void)s.index(id2, "ix"), InternalError);
    EXPECT_NO_THROW(c.createIndex("ix", "t", "id", IndexKind::Hash));
}

TEST(CatalogStorageIndex, DropIndexesOfThenDropStorageIndexes) {
    Catalog c;
    InMemoryStorage s;
    const TableId id = c.createTable("t", cols());
    s.createTable(id, typesOf(c.getTable("t")));
    applyDef(s, c.getTable("t"), c.createIndex("a", "t", "id", IndexKind::Hash));
    applyDef(s, c.getTable("t"), c.createIndex("b", "t", "name", IndexKind::BTree));
    for (const IndexDef& d : c.dropIndexesOf("t"))
        s.dropIndex(id, d.name);
    EXPECT_TRUE(c.getTable("t").indexes.empty());
    EXPECT_THROW((void)s.index(id, "a"), InternalError);
    EXPECT_THROW((void)s.index(id, "b"), InternalError);
}

// --- §7: RID stabilnost i brisanje uz indekse ---

TEST(IndexRidStability, MiddleDeleteKeepsRidsAndIndexesAgreeWithScan) {
    InMemoryStorage s;
    constexpr TableId kT = 1;
    s.createTable(kT, {Type::Integer, Type::Text});
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 0, IndexKind::BTree);
    s.createIndex(kT, "t", 1, IndexKind::Hash);

    std::vector<RID> rid;
    // ključevi 0,1,0,1,0 -> duplikati preko srednjeg reda
    for (int i = 0; i < 5; ++i)
        rid.push_back(s.insert(kT, Row{makeInt(i % 2), makeText("n" + std::to_string(i))}));

    s.remove(kT, rid[2]); // iz sredine, ključ 0 ima duplikate

    // RID-ovi preostalih redova nepromijenjeni i čitljivi.
    for (int i : {0, 1, 3, 4})
        EXPECT_EQ(s.get(kT, rid[i]), (Row{makeInt(i % 2), makeText("n" + std::to_string(i))}));
    EXPECT_THROW(s.get(kT, rid[2]), InternalError);

    // Obrisani red ne vraća se ni preko scana ni preko indeksa.
    for (const auto& [r, row] : drain(s, kT))
        EXPECT_NE(r, rid[2]);
    for (const char* n : {"h", "b"}) {
        EXPECT_EQ(s.index(kT, n).lookup(makeInt(0)), (Rids{rid[0], rid[4]})) << n;
        EXPECT_EQ(s.index(kT, n).lookup(makeInt(1)), (Rids{rid[1], rid[3]})) << n;
    }
    EXPECT_TRUE(s.index(kT, "t").lookup(makeText("n2")).empty());
    EXPECT_EQ(s.index(kT, "b").range(makeInt(0), makeInt(1), true, true),
              (Rids{rid[0], rid[1], rid[3], rid[4]}));

    // Novi red ne reciklira slot obrisanog (RID se ne ponovno koristi) i ulazi u sve indekse.
    const RID fresh = s.insert(kT, Row{makeInt(0), makeText("n2")});
    EXPECT_NE(fresh, rid[2]);
    for (const char* n : {"h", "b"})
        EXPECT_EQ(s.index(kT, n).lookup(makeInt(0)), (Rids{rid[0], rid[4], fresh})) << n;
    EXPECT_EQ(s.index(kT, "t").lookup(makeText("n2")), Rids{fresh});
}

TEST(IndexRidStability, InsertUpdateDeleteTouchEveryIndex) {
    InMemoryStorage s;
    constexpr TableId kT = 1;
    s.createTable(kT, {Type::Integer, Type::Integer});
    s.createIndex(kT, "a_h", 0, IndexKind::Hash);
    s.createIndex(kT, "a_b", 0, IndexKind::BTree);
    s.createIndex(kT, "b_h", 1, IndexKind::Hash);
    s.createIndex(kT, "b_b", 1, IndexKind::BTree);

    const RID r = s.insert(kT, Row{makeInt(1), makeInt(10)});
    for (const char* n : {"a_h", "a_b"})
        EXPECT_EQ(s.index(kT, n).lookup(makeInt(1)), Rids{r}) << "insert " << n;
    for (const char* n : {"b_h", "b_b"})
        EXPECT_EQ(s.index(kT, n).lookup(makeInt(10)), Rids{r}) << "insert " << n;

    s.update(kT, r, Row{makeInt(2), makeInt(20)});
    for (const char* n : {"a_h", "a_b"}) {
        EXPECT_TRUE(s.index(kT, n).lookup(makeInt(1)).empty()) << "update " << n;
        EXPECT_EQ(s.index(kT, n).lookup(makeInt(2)), Rids{r}) << "update " << n;
    }
    for (const char* n : {"b_h", "b_b"}) {
        EXPECT_TRUE(s.index(kT, n).lookup(makeInt(10)).empty()) << "update " << n;
        EXPECT_EQ(s.index(kT, n).lookup(makeInt(20)), Rids{r}) << "update " << n;
    }

    s.remove(kT, r);
    for (const char* n : {"a_h", "a_b", "b_h", "b_b"})
        EXPECT_EQ(s.index(kT, n).entryCount(), 0u) << "delete " << n;
}

TEST(IndexRidStability, UpdateOfOneRowAmongDuplicatesLeavesOthers) {
    InMemoryStorage s;
    constexpr TableId kT = 1;
    s.createTable(kT, {Type::Integer});
    s.createIndex(kT, "b", 0, IndexKind::BTree);
    const RID a = s.insert(kT, Row{makeInt(7)});
    const RID b = s.insert(kT, Row{makeInt(7)});
    const RID c = s.insert(kT, Row{makeInt(7)});
    s.update(kT, b, Row{makeInt(8)});
    EXPECT_EQ(s.index(kT, "b").lookup(makeInt(7)), (Rids{a, c}));
    EXPECT_EQ(s.index(kT, "b").lookup(makeInt(8)), Rids{b});
}

} // namespace
} // namespace lusql

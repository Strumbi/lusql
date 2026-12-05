#include "catalog/catalog.h"

#include "catalog/codec.h"
#include "lusql/error.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace lusql {
namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t kHeaderSize = 10; // magic + version

// --- pomoćne funkcije --------------------------------------------------------

// Očekuje CorruptError s kind() == Corrupt i prefiksom poruke; svaki drugi tip je greška.
void expectCorrupt(const Bytes& bytes) {
    try {
        Catalog c = Catalog::deserialize(bytes);
        (void)c;
        ADD_FAILURE() << "deserialize did not throw";
    } catch (const CorruptError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Corrupt);
        EXPECT_EQ(std::string(e.what()).rfind("database corrupt: catalog: ", 0), 0u) << e.what();
    } catch (const std::exception& e) {
        ADD_FAILURE() << "wrong exception type: " << e.what();
    } catch (...) {
        ADD_FAILURE() << "non-std exception";
    }
}

// Zamijeni checksum na kraju ispravnim za trenutni sadržaj.
Bytes reseal(Bytes b) {
    b.resize(b.size() - 8);
    codec::Writer w;
    w.bytes(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
    w.u64(codec::fnv1a64(w.data()));
    return w.take();
}

Bytes seal(codec::Writer w) {
    w.u64(codec::fnv1a64(w.data()));
    return w.take();
}

codec::Writer header(std::uint32_t nextId, std::uint32_t tableCount) {
    codec::Writer w;
    w.bytes("LUSQLCAT");
    w.u16(1);
    w.u32(nextId);
    w.u32(tableCount);
    return w;
}

using Col = std::pair<std::string, std::uint8_t>;
using Idx = std::tuple<std::string, std::string, std::uint8_t>;

void table(codec::Writer& w, std::uint32_t id, const std::string& name, const std::vector<Col>& cols,
           const std::vector<Idx>& idx = {}) {
    w.u32(id);
    w.str(name);
    w.u32(static_cast<std::uint32_t>(cols.size()));
    for (const auto& [n, t] : cols) {
        w.str(n);
        w.u8(t);
    }
    w.u32(static_cast<std::uint32_t>(idx.size()));
    for (const auto& [n, c, k] : idx) {
        w.str(n);
        w.str(c);
        w.u8(k);
    }
}

Bytes oneTable(std::uint32_t nextId, std::uint32_t id, const std::string& name,
               const std::vector<Col>& cols, const std::vector<Idx>& idx = {}) {
    codec::Writer w = header(nextId, 1);
    table(w, id, name, cols, idx);
    return seal(std::move(w));
}

Catalog fixture() {
    Catalog c;
    c.createTable("users", {{"id", Type::Integer},
                            {"name", Type::Text},
                            {"age", Type::Integer},
                            {"city_id", Type::Integer}});
    c.createTable("cities", {{"id", Type::Integer}, {"name", Type::Text}});
    c.createTable("orders",
                  {{"id", Type::Integer}, {"user_id", Type::Integer}, {"total", Type::Integer}});
    c.createIndex("idx_users_id", "users", "id", IndexKind::Hash);
    c.createIndex("idx_users_age", "users", "age", IndexKind::BTree);
    return c;
}

// --- uspješni slučajevi ------------------------------------------------------

TEST(CatalogSerialize, EmptyRoundTrip) {
    Catalog c;
    Catalog d = Catalog::deserialize(c.serialize());
    EXPECT_EQ(c, d);
    EXPECT_TRUE(d.listTables().empty());
}

TEST(CatalogSerialize, FixtureRoundTrip) {
    Catalog c = fixture();
    Catalog d = Catalog::deserialize(c.serialize());
    EXPECT_EQ(c, d);
    ASSERT_EQ(d.getTable("users").indexes.size(), 2u);
    EXPECT_EQ(d.getTable("users").indexes[0].kind, IndexKind::Hash);
    EXPECT_EQ(d.getTable("users").indexes[1].kind, IndexKind::BTree);
    EXPECT_EQ(d.getTable("users").indexes[1].table, "users");
    EXPECT_EQ(d.getTable("users").indexes[1].column, "age");
}

TEST(CatalogSerialize, BytesAreDeterministic) {
    EXPECT_EQ(fixture().serialize(), fixture().serialize());
    Catalog c = fixture();
    EXPECT_EQ(c.serialize(), c.serialize());
}

TEST(CatalogSerialize, ReserializeIsIdentical) {
    Bytes a = fixture().serialize();
    Bytes b = Catalog::deserialize(a).serialize();
    EXPECT_EQ(a, b);
}

TEST(CatalogSerialize, PreservesNextTableId) {
    Catalog c;
    c.createTable("a", {{"x", Type::Integer}});
    c.createTable("b", {{"x", Type::Integer}});
    c.dropTable("b"); // nextTableId je 3, a najveći id 1
    Catalog d = Catalog::deserialize(c.serialize());
    EXPECT_EQ(c, d);
    EXPECT_EQ(d.createTable("c", {{"x", Type::Integer}}), 3u);
}

TEST(CatalogSerialize, PreservesNextTableIdWithNoTables) {
    Catalog c;
    c.createTable("a", {{"x", Type::Integer}});
    c.dropTable("a");
    Catalog d = Catalog::deserialize(c.serialize());
    EXPECT_EQ(d.createTable("b", {{"x", Type::Integer}}), 2u);
}

TEST(CatalogSerialize, PreservesOriginalSpelling) {
    Catalog c;
    c.createTable("MixedCase", {{"IdCol", Type::Integer}, {"NaMe", Type::Text}});
    c.createIndex("Idx_Mixed", "mixedcase", "IDCOL", IndexKind::BTree);
    Catalog d = Catalog::deserialize(c.serialize());
    const TableSchema& t = d.getTable("MIXEDCASE");
    EXPECT_EQ(t.name, "MixedCase");
    EXPECT_EQ(t.columns[0].name, "IdCol");
    EXPECT_EQ(t.columns[1].name, "NaMe");
    ASSERT_EQ(t.indexes.size(), 1u);
    EXPECT_EQ(t.indexes[0].name, "Idx_Mixed");
    EXPECT_EQ(t.indexes[0].table, "MixedCase");
    EXPECT_EQ(t.indexes[0].column, "IdCol");
    EXPECT_EQ(c, d);
}

TEST(CatalogSerialize, PreservesColumnOrderAfterAddColumn) {
    Catalog c;
    c.createTable("t", {{"b", Type::Text}, {"a", Type::Integer}});
    c.addColumn("t", {"z", Type::Boolean});
    c.addColumn("t", {"c", Type::Double});
    Catalog d = Catalog::deserialize(c.serialize());
    const auto& cols = d.getTable("t").columns;
    ASSERT_EQ(cols.size(), 4u);
    EXPECT_EQ(cols[0].name, "b");
    EXPECT_EQ(cols[1].name, "a");
    EXPECT_EQ(cols[2].name, "z");
    EXPECT_EQ(cols[3].name, "c");
    EXPECT_EQ(c, d);
}

TEST(CatalogSerialize, PreservesIndexOrder) {
    Catalog c;
    c.createTable("t", {{"a", Type::Integer}, {"b", Type::Integer}, {"c", Type::Integer}});
    c.createIndex("zz", "t", "c", IndexKind::Hash);
    c.createIndex("aa", "t", "a", IndexKind::BTree);
    c.createIndex("mm", "t", "b", IndexKind::Hash);
    Catalog d = Catalog::deserialize(c.serialize());
    const auto& ix = d.getTable("t").indexes;
    ASSERT_EQ(ix.size(), 3u);
    EXPECT_EQ(ix[0].name, "zz");
    EXPECT_EQ(ix[1].name, "aa");
    EXPECT_EQ(ix[2].name, "mm");
    EXPECT_EQ(c, d);
}

TEST(CatalogSerialize, NamesWithSpecialBytes) {
    const std::string nul("a\0b", 3);
    const std::vector<std::string> names = {"with space", "it's", "say \"hi\"", "line\nbreak", nul,
                                            "\xC4\x8D\xC4\x87 \xE2\x82\xAC"};
    Catalog c;
    std::vector<ColumnDef> cols;
    for (const auto& n : names) {
        cols.push_back({n, Type::Text});
    }
    c.createTable(nul + "table\n'\"", cols);
    c.createIndex("idx \"1\"\n", nul + "table\n'\"", nul, IndexKind::Hash);
    Catalog d = Catalog::deserialize(c.serialize());
    EXPECT_EQ(c, d);
    EXPECT_EQ(d.getTable(nul + "table\n'\"").columns[4].name, nul);
    EXPECT_EQ(d.getTable(nul + "table\n'\"").columns[5].name, names[5]);
}

TEST(CatalogSerialize, AllTypesAndKinds) {
    Catalog c;
    c.createTable("t", {{"i", Type::Integer},
                        {"s", Type::Text},
                        {"b", Type::Boolean},
                        {"d", Type::Double}});
    c.createIndex("h", "t", "i", IndexKind::Hash);
    c.createIndex("bt", "t", "d", IndexKind::BTree);
    Catalog d = Catalog::deserialize(c.serialize());
    const auto& t = d.getTable("t");
    EXPECT_EQ(t.columns[0].type, Type::Integer);
    EXPECT_EQ(t.columns[1].type, Type::Text);
    EXPECT_EQ(t.columns[2].type, Type::Boolean);
    EXPECT_EQ(t.columns[3].type, Type::Double);
    EXPECT_EQ(t.indexes[0].kind, IndexKind::Hash);
    EXPECT_EQ(t.indexes[1].kind, IndexKind::BTree);
    EXPECT_EQ(c, d);
}

// --- strukturno oštećenje ----------------------------------------------------

TEST(CatalogSerialize, EmptyInputIsCorrupt) {
    expectCorrupt({});
}

TEST(CatalogSerialize, BadMagicIsCorrupt) {
    Bytes b = fixture().serialize();
    b[0] = 'X';
    expectCorrupt(reseal(b)); // i s ispravnim checksumom
    expectCorrupt(b);
}

TEST(CatalogSerialize, UnsupportedVersionIsCorrupt) {
    Bytes b = fixture().serialize();
    b[8] = 2;
    b[9] = 0;
    expectCorrupt(reseal(b));
}

TEST(CatalogSerialize, EveryTruncationIsCorrupt) {
    Bytes b = fixture().serialize();
    for (std::size_t n = 0; n < b.size(); ++n) {
        SCOPED_TRACE("prefix length " + std::to_string(n));
        expectCorrupt(Bytes(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(n)));
    }
}

TEST(CatalogSerialize, EveryTruncationWithValidChecksumIsCorrupt) {
    Bytes b = fixture().serialize();
    for (std::size_t n = kHeaderSize; n + 8 < b.size(); ++n) {
        SCOPED_TRACE("body length " + std::to_string(n));
        Bytes p(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(n));
        p.resize(n + 8); // rezervira mjesto za checksum
        expectCorrupt(reseal(p));
    }
}

TEST(CatalogSerialize, FlippedByteIsCorrupt) {
    Bytes b = fixture().serialize();
    for (std::size_t i = 0; i < b.size(); ++i) {
        SCOPED_TRACE("byte " + std::to_string(i));
        Bytes m = b;
        m[i] ^= 0x01;
        expectCorrupt(m);
    }
}

TEST(CatalogSerialize, TrailingBytesAreCorrupt) {
    Bytes b = fixture().serialize();
    b.resize(b.size() - 8);
    b.push_back(0);
    b.push_back(0);
    b.resize(b.size() + 8);
    expectCorrupt(reseal(b));
}

TEST(CatalogSerialize, HugeCountIsCorruptNotBadAlloc) {
    // tableCount
    expectCorrupt(seal(header(2, 0xFFFFFFFFu)));
    // colCount
    {
        codec::Writer w = header(2, 1);
        w.u32(1);
        w.str("t");
        w.u32(0xFFFFFFFFu);
        expectCorrupt(seal(std::move(w)));
    }
    // idxCount
    {
        codec::Writer w = header(2, 1);
        w.u32(1);
        w.str("t");
        w.u32(1);
        w.str("a");
        w.u8(0);
        w.u32(0xFFFFFFFFu);
        expectCorrupt(seal(std::move(w)));
    }
    // duljina stringa
    {
        codec::Writer w = header(2, 1);
        w.u32(1);
        w.u32(0xFFFFFFFFu);
        expectCorrupt(seal(std::move(w)));
    }
    // duljina stringa u nazivu stupca
    {
        codec::Writer w = header(2, 1);
        w.u32(1);
        w.str("t");
        w.u32(1);
        w.u32(0xFFFFFFFFu);
        expectCorrupt(seal(std::move(w)));
    }
}

TEST(CatalogSerialize, UnknownTypeTagIsCorrupt) {
    expectCorrupt(oneTable(2, 1, "t", {{"a", 4}}));
    expectCorrupt(oneTable(2, 1, "t", {{"a", 255}}));
}

TEST(CatalogSerialize, UnknownKindTagIsCorrupt) {
    expectCorrupt(oneTable(2, 1, "t", {{"a", 0}}, {{"i", "a", 2}}));
    expectCorrupt(oneTable(2, 1, "t", {{"a", 0}}, {{"i", "a", 255}}));
}

// --- semantičko oštećenje (ispravan checksum) --------------------------------

TEST(CatalogSerialize, ValidHandBuiltBufferLoads) {
    // kontrola da pomoćne funkcije grade ispravan format
    Bytes b = oneTable(5, 3, "T", {{"a", 0}, {"B", 1}}, {{"i", "A", 1}});
    Catalog c = Catalog::deserialize(b);
    EXPECT_EQ(c.getTable("t").id, 3u);
    EXPECT_EQ(c.getTable("t").indexes[0].column, "a"); // kanonsko ime stupca
    EXPECT_EQ(c.getTable("t").indexes[0].table, "T");
    EXPECT_EQ(c.createTable("n", {{"x", Type::Integer}}), 5u);
}

TEST(CatalogSerialize, DuplicateTableIsCorrupt) {
    codec::Writer w = header(3, 2);
    table(w, 1, "Users", {{"a", 0}});
    table(w, 2, "uSERS", {{"a", 0}});
    expectCorrupt(seal(std::move(w)));
}

TEST(CatalogSerialize, DuplicateColumnIsCorrupt) {
    expectCorrupt(oneTable(2, 1, "t", {{"a", 0}, {"A", 1}}));
}

TEST(CatalogSerialize, EmptyColumnNameIsCorrupt) {
    expectCorrupt(oneTable(2, 1, "t", {{"", 0}}));
}

TEST(CatalogSerialize, EmptyTableNameIsCorrupt) {
    expectCorrupt(oneTable(2, 1, "", {{"a", 0}}));
}

TEST(CatalogSerialize, EmptyTableIsCorrupt) {
    expectCorrupt(oneTable(2, 1, "t", {}));
}

TEST(CatalogSerialize, EmptyIndexNameIsCorrupt) {
    expectCorrupt(oneTable(2, 1, "t", {{"a", 0}}, {{"", "a", 0}}));
}

TEST(CatalogSerialize, IndexOnMissingColumnIsCorrupt) {
    expectCorrupt(oneTable(2, 1, "t", {{"a", 0}}, {{"i", "nope", 0}}));
}

TEST(CatalogSerialize, DuplicateIndexNameIsCorrupt) {
    codec::Writer w = header(3, 2);
    table(w, 1, "t1", {{"a", 0}}, {{"ix", "a", 0}});
    table(w, 2, "t2", {{"a", 0}}, {{"IX", "a", 1}});
    expectCorrupt(seal(std::move(w)));
    // i unutar jedne tablice
    expectCorrupt(oneTable(2, 1, "t", {{"a", 0}}, {{"ix", "a", 0}, {"ix", "a", 1}}));
}

TEST(CatalogSerialize, NextTableIdZeroIsCorrupt) {
    expectCorrupt(seal(header(0, 0)));
}

TEST(CatalogSerialize, TableIdZeroIsCorrupt) {
    expectCorrupt(oneTable(2, 0, "t", {{"a", 0}}));
}

TEST(CatalogSerialize, TableIdNotBelowNextIdIsCorrupt) {
    expectCorrupt(oneTable(2, 2, "t", {{"a", 0}}));
    expectCorrupt(oneTable(2, 3, "t", {{"a", 0}}));
    expectCorrupt(oneTable(2, 0xFFFFFFFFu, "t", {{"a", 0}}));
}

TEST(CatalogSerialize, DuplicateTableIdIsCorrupt) {
    codec::Writer w = header(3, 2);
    table(w, 1, "a", {{"x", 0}});
    table(w, 1, "b", {{"x", 0}});
    expectCorrupt(seal(std::move(w)));
}

TEST(CatalogSerialize, AnyApiBuiltCatalogRoundTrips) {
    const Type types[] = {Type::Integer, Type::Text, Type::Boolean, Type::Double};
    const char* tnames[] = {"t0", "T1", "t2", "t3"};
    const char* cnames[] = {"a", "B", "c", "d", "e", "", "a"};
    std::uint32_t state = 12345;
    auto next = [&](std::uint32_t n) {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) % n;
    };
    Catalog c;
    int ok = 0;
    int failed = 0;
    for (int step = 0; step < 400; ++step) {
        try {
            switch (next(5)) {
            case 0: {
                std::vector<ColumnDef> cs;
                for (std::uint32_t i = 0, n = 1 + next(3); i < n; ++i) {
                    cs.push_back({cnames[next(7)], types[next(4)]});
                }
                c.createTable(tnames[next(4)], std::move(cs));
                break;
            }
            case 1:
                c.addColumn(tnames[next(4)], {cnames[next(7)], types[next(4)]});
                break;
            case 2:
                c.createIndex("ix" + std::to_string(next(6)), tnames[next(4)], cnames[next(7)],
                              next(2) ? IndexKind::Hash : IndexKind::BTree);
                break;
            case 3:
                if (next(3) == 0) {
                    c.dropTable(tnames[next(4)]);
                }
                break;
            default:
                if (next(3) == 0) {
                    c.dropIndexesOf(tnames[next(4)]);
                }
                break;
            }
            ++ok;
        } catch (const LusqlError&) {
            ++failed;
        }
        Catalog back = Catalog::deserialize(c.serialize());
        ASSERT_EQ(back, c) << "step " << step;
        ASSERT_EQ(back.serialize(), c.serialize());
    }
    EXPECT_GT(ok, 0);
    EXPECT_GT(failed, 0);
}

} // namespace
} // namespace lusql
